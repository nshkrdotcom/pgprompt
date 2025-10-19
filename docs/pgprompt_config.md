# pgprompt Configuration Matrix

| Scope | Key | Type | Default | Source | Purpose / Notes |
|-------|-----|------|---------|--------|-----------------|
| GUC (USERSET) | `pgprompt.service_url` | text | `http://localhost:4000/api/llm` | `postgresql.conf`, `ALTER SYSTEM`, or session | Base URL for the Elixir HTTP endpoint. Must be reachable by background workers. |
| GUC (USERSET) | `pgprompt.http_timeout_ms` | integer | `30000` | same as above | Upper bound for HTTP call duration; backends use it as absolute wait limit on results. |
| GUC (USERSET) | `pgprompt.queue_poll_interval_ms` | integer | `250` | same as above | Delay between backend polling attempts while awaiting worker results. |
| GUC (USERSET) | `pgprompt.wait_timeout_ms` | integer | `30000` | same as above | Maximum time `pgprompt.llm` blocks waiting for worker completion before raising a timeout error. |
| GUC (SUSET) | `pgprompt.worker_count` | integer | `0` | requires superuser | Number of dynamic background workers to start for asynchronous processing. |
| GUC (USERSET) | `pgprompt.inline_processing` | boolean | `true` | same as above | When `off`, the backend waits for background workers instead of issuing HTTP calls inline. |
| GUC (SUSET) | `pgprompt.worker_count` | integer | `2` | requires superuser | Number of background workers spawned at `_PG_init`. |
| GUC (SUSET) | `pgprompt.max_context_rows` | integer | `5000` | requires superuser | Cap on schema metadata rows included in context payload. Helps control payload size. |
| GUC (SUSET) | `pgprompt.enable_execution` | boolean | `on` | requires superuser | If `off`, `\llm` only returns generated SQL without executing it. Useful for dry runs. |
| Env | `PGPROMPT_SERVICE_URL` | string | n/a | background worker env | Overrides `pgprompt.service_url` for containerized deployments. |
| Env | `GEMINI_API_KEY` | string | n/a | Elixir runtime | Required by `gemini_ex`. Stored in `.env` files ignored by Git. |
| Env | `PGPROMPT_SERVICE_PORT` | integer | `4000` | Elixir runtime | Port the Phoenix server listens on; defaults to 4000 for local dev. |
| Config (`service/config/runtime.exs`) | `:pgprompt_service, :timeout_ms` | integer | `25000` | `System.get_env("PGPROMPT_SERVICE_TIMEOUT_MS")` | Controls how long the Elixir service waits for Gemini responses before returning timeout errors. |
| Config (`service/config/config.exs`) | `:pgprompt_service, PgpromptService.LlmClient` | module | adapter | Injects the Gemini client implementation (real vs. mock). |
| Config (`service/config/config.exs`) | `:pgprompt_service, :allowed_origins` | list | `["*"]` (dev) | environment | CORS safety; tighten in production. |
| Config (`service/config/config.exs`) | `:pgprompt_service, :log_level` | atom | `:info` | environment | Runtime logging verbosity for HTTP and Gemini interactions. |

## Notes
- Background workers inherit the postmaster environment; document required env vars in `docs/setup.md`.
- GUC defaults are conservative to avoid long-lived locks; administrators can tune per database or per role.
- Validation logic will reject `pgprompt.service_url` values lacking `http` or `https` schemes to prevent misconfiguration.
