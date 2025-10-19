# pgprompt Service Architecture

## Supervision Tree (`service/lib/pgprompt_service/application.ex`)
- `PgpromptService.Application` starts:
  - `PgpromptService.Telemetry` (telemetry supervisor, events for HTTP + Gemini latency).
  - `Phoenix.PubSub` (optional future use for streaming updates).
  - `PgpromptService.Cache` (ETS-backed prompt cache, optional).
  - `PgpromptService.LlmClient` adapter configuration (no process, but registered for dependency injection).
  - `PgpromptService.Endpoint` (Phoenix endpoint exposing HTTP routes).

## HTTP Pipeline
- `PgpromptService.Endpoint` configures Cowboy server, JSON parser (`Jason`), and plugs for request logging and auth token (via `Plug.Parsers`, `Plug.RequestId`, `PgpromptService.Plugs.AuthToken`).
- `PgpromptService.Router` routes `POST /api/llm` to `PgpromptService.Controllers.LlmController`.
- `LlmController` actions:
  1. Validate required params (`prompt`, `context`, optional `options`) using `PgpromptService.RequestValidator`.
  2. Build enriched prompt context via `PgpromptService.ContextBuilder` (merges schema data, fixtures from `assets/`).
  3. Call `PgpromptService.Orchestrator.generate_sql/2` with prompt + context.
  4. Shape response into `{status, sql, error, diagnostics}` JSON.

## Internal Modules
- `PgpromptService.RequestValidator` – Performs schema/shape validation and returns descriptive error tuples; relies on `Ecto.Changeset` for ergonomics without DB connection.
- `PgpromptService.ContextBuilder` – Normalizes schema/fact data; ensures deterministic ordering for easier caching/testing.
- `PgpromptService.Orchestrator` – Coordinates between context builder, Gemini client, and SQL validator; implements retry logic and timeout budgets.
- `PgpromptService.GeminiClient` behaviour – Defines `generate(prompt, options)` contract; production implementation wraps `GeminiEx`, test implementation uses `Mox`.
- `PgpromptService.SqlValidator` – Runs static analysis (calls out to `sql_parser` library) to reject unsafe queries before responding.
- `PgpromptService.Telemetry` – Emits `[:pgprompt, :llm, :request]` events with timings, statuses, and token counts when available.
- `PgpromptService.Cache` – ETS table keyed by `hash(prompt + context)` storing recent successful SQL results (optional enabling via config).

## Configuration Surfaces
- `config/config.exs` sets default adapter modules and JSON parsers.
- `config/runtime.exs` pulls environment variables (`GEMINI_API_KEY`, `PGPROMPT_SERVICE_PORT`, `PGPROMPT_SERVICE_TIMEOUT_MS`, `PGPROMPT_SERVICE_CACHE_TTL`).
- `config/dev.exs` enables debug logging; `config/test.exs` swaps in mock Gemini adapter and disables cache.
- Secrets live in `.env` (not checked in). Documented in `docs/setup.md`.

## Observability & Error Handling
- All controller responses follow schema: `%{status: "ok" | "error", sql: sql | nil, error: message | nil, diagnostics: map}`.
- Telemetry metrics exported for Hitch integration (future); logs include request ID correlated with PostgreSQL request ID.
- Timeout exceptions from `GeminiEx` converted to `"error"` responses with code `"timeout"`.
- Validation failures return HTTP 422; service-level issues return HTTP 503 with retry hints.
