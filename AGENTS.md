# Repository Guidelines

## Project Structure & Module Organization
- Keep design references in `docs/` (`DESIGN.md`, `PGPROMPT_DESIGN_DOC.md`) and mirror future specs there.
- Place the PostgreSQL C extension under `extension/` (e.g., `extension/pgprompt.c`, `extension/sql/pgprompt--*.sql`).
- House the Elixir service in `service/` with standard Phoenix layout (`lib/`, `config/`, `test/`).
- Store shared fixtures (schema snapshots, prompt examples) in `assets/` and reference them from tests.

## Build, Test, and Development Commands
- `make -C extension install` builds and installs the pgprompt extension against your local PostgreSQL headers.
- `make -C extension installcheck` runs extension regression tests via `pg_regress`.
- `cd service && mix deps.get && mix phx.server` boots the Elixir API for manual prompts.
- `cd service && mix test` executes Elixir unit and integration suites.

## Coding Style & Naming Conventions
- C code should follow PostgreSQL conventions: tab-indented blocks, braces on their own line, `snake_case` identifiers, and comments in full sentences.
- Run `clang-format -i` with the project-provided style once added; do not hand-format large diffs.
- Elixir modules use `PascalCase`, functions `snake_case`, and pipelines keep one step per line; always run `mix format`.
- Keep SQL files readable with uppercase keywords and lowercase identifiers.

## Testing Guidelines
- Cover every new C entry point with `pg_regress` cases; name scripts after the feature (`llm_context.sql` with companion `expected/` file).
- For Elixir, pair controller/worker changes with `mix test` coverage, including stubs for Gemini calls.
- Add end-to-end prompts that exercise the queue + worker flow before merging features touching both components.
- Document known limitations in test README files when coverage is deferred.

## Commit & Pull Request Guidelines
- Use Conventional Commits (`feat:`, `fix:`, `docs:`) so changelog automation remains predictable.
- Squash work-in-progress commits locally; PRs should tell a coherent story with a checklist of verification steps.
- Reference related issues in the PR body and attach screenshots or sample prompt transcripts for UI/API changes.
- Include a short rollback plan when touching deployment or configuration code paths.

## Security & Configuration Tips
- Never hard-code Gemini or PostgreSQL credentials; rely on `.env` files ignored by Git and document required keys.
- Restrict the worker service to `localhost` during development and consider auth tokens before exposing it externally.
- Validate generated SQL with the planned sanitizer module and log rejections for review.
- Capture secrets and incident procedures in `docs/security.md` so operational guidance stays current.
