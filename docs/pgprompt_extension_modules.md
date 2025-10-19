# pgprompt Extension Module Outline

## Core Entry Points (`extension/pgprompt.c`)
- **`_PG_init`** – Register background worker(s), define custom GUCs (`pgprompt.service_url`, `pgprompt.http_timeout_ms`, `pgprompt.max_context_rows`, `pgprompt.worker_count`), and install hooks for command initialization.
- **`pgprompt_exec_metacommand`** – Attach to the psql `\llm` metacommand, parse subcommand tokens (`prompt`, optional JSON options), and delegate to `pgprompt_enqueue_request`. Emits human-readable errors when usage is invalid.
- **`pgprompt_enqueue_request`** – Marshal prompt, request metadata, and schema snapshot into a shared queue row, returning a request identifier; the backend then blocks on `pgprompt_wait_for_completion`.
- **`pgprompt_wait_for_completion`** – Poll shared storage with a bounded wait loop (timeout driven by GUC) to obtain the worker response payload; surfaces status back to the caller and dispatches to execution or error path.
- **`pgprompt_execute_sql`** – Execute validated SQL under the caller’s transaction, optionally wrapping in an implicit `EXPLAIN`/confirmation flow for potentially destructive queries.
- **`pgprompt_emit_notice`** – Utility for consistent NOTICE/LOG messages (instrumentation hooks for regression tests and observability).

## Shared Queue & Coordination (`extension/pgprompt_queue.c/.h`)
- **`pgprompt_queue_init`** – Create or verify the existence of an unlogged catalog table (`pgprompt.request_queue`) plus associated `pgprompt.request_results`.
- **`pgprompt_queue_push`** – Write prompt, context JSON, and options into the queue using SPI within the caller’s backend; returns a request ID (`uuid_generate_v4` or sequence).
- **`pgprompt_queue_pop`** – Background worker helper that atomically claims the oldest pending request using `FOR UPDATE SKIP LOCKED`.
- **`pgprompt_queue_complete`** – Persist worker results (status, SQL text, error message, latency metrics) for retrieval by waiting backends.
- **`pgprompt_queue_abort`** – Mark a request as failed if the backend disconnects or times out to prevent zombie rows.

## Background Workers (`extension/pgprompt_worker.c/.h`)
- **`pgprompt_worker_main`** – Entry point registered in `_PG_init`; sets up libpq SPI connection, enters worker loop honoring `pgprompt.worker_poll_interval_ms`.
- **`pgprompt_process_request`** – Build HTTP payload (prompt + context), call the HTTP client, and hand off results to the SQL validator.
- **`pgprompt_validate_sql`** – Run lightweight static checks (disallow `DROP`, `ALTER`, enforce single statement) and optionally consult future sanitizer modules.
- **`pgprompt_record_metrics`** – Emit `pgstat` counters and optional telemetry events.

## HTTP Client Abstraction (`extension/pgprompt_http.c/.h`)
- **`pgprompt_http_call`** – Thin wrapper over `libcurl` (or substitute) that posts JSON to the configured service URL with per-request timeout, capturing HTTP status, body, and error diagnostics.
- **`pgprompt_http_init`** – Initialize curl handles, connection pools, and TLS configuration at worker start-up.
- **`pgprompt_http_shutdown`** – Release curl resources cleanly during worker exit.

## Context Gathering (`extension/pgprompt_context.c/.h`)
- **`pgprompt_build_context`** – Collect schema metadata limited by GUC thresholds; filters to current search path and excludes system schemas.
- **`pgprompt_fetch_examples`** – Load optional prompt exemplars from `assets/` fixtures to help the LLM (future-friendly hook).
- **`pgprompt_context_to_json`** – Serialize gathered metadata into compact JSON using PostgreSQL’s JSONB functions before enqueueing.

## Error Handling & Utilities (`extension/pgprompt_utils.c/.h`)
- **`pgprompt_check_gucs`** – Validate configuration at runtime, providing actionable error messages during startup and before network calls.
- **`pgprompt_format_error`** – Normalize error payloads from workers/HTTP responses into user-facing text.
- **`pgprompt_timeout_expired`** – Shared logic to decide when to abort waiting backends versus retry.
- **`pgprompt_uuid_generate`** – Thin abstraction over `pg_uuid_generate_v4()` or `uuid-ossp` fallback to avoid module dependency leakage.

## Testing Hooks (`extension/pgprompt_test.c`)
- Functions compiled only in `USE_ASSERT_CHECKING` or test builds that let regression tests stub the HTTP client and validate queue operations deterministically.
