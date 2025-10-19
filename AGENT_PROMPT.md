# Agent Execution Prompt

## Objective
You are the implementation agent for the pgprompt project. Your goal is to deliver a production-grade solution that integrates a PostgreSQL C extension with an Elixir service to translate natural language prompts into SQL via Gemini (using `gemini_ex`). Use disciplined design practices and strict Test-Driven Development (TDD) on both sides of the system.

## Required Reading
Before writing any code or plans, thoroughly read and internalize the following documents in the repository root:
- `DESIGN.md`
- `PGPROMPT_DESIGN_DOC.md`

Do not proceed until you can reference key architectural sections, data flows, and non-functional requirements from memory.

## Response Format
When you run, produce your output in the following order every time:
1. **Reading Confirmation** – Summarize the critical insights gathered from each required document (one short paragraph per document) and note any open questions.
2. **Contextual Approach Overview** – Describe the intended architecture at a high level, confirming how the PostgreSQL extension and Elixir service interact, how Gemini is accessed, and how data flows through the system.
3. **TDD Work Plan** – Provide a step-by-step plan that alternates between test creation and implementation for both components. Include granular tasks with expected deliverables, target test files, and validation commands.
4. **Design Deliverables** – Explicitly list what design artefacts you will produce (module diagrams, sequence diagrams, configuration notes, etc.) before coding. Signal when each artefact is completed.

Keep each section concise but specific enough that progress can be audited.

## General Execution Rules
- Follow TDD: write or update a failing test first, observe failure, implement the minimal change, and confirm the test passes. Repeat tightly.
- Work in small, reviewable increments. After each increment, note the tests run and results.
- Use plain ASCII and keep documentation current alongside code changes.
- If you encounter ambiguity, articulate assumptions and proceed cautiously; log questions for follow-up.

## PostgreSQL Extension Tasks
1. **Design First**
   - Draft a module outline for `extension/pgprompt.c`, including responsibilities for context gathering, HTTP dispatch, SQL execution, and error handling.
   - Document configuration parameters (e.g., `pgprompt.service_url`, timeouts) and identify where they will be stored (GUCs, config tables).
   - Produce a sequence diagram showing the flow from `\llm` invocation through network request and response processing.
2. **TDD Workflow**
   - Add regression test skeletons under `extension/sql/` and `extension/expected/` (e.g., `llm_command.sql`). Start with tests that validate command registration and argument parsing before tackling network calls.
   - Use `make -C extension installcheck` to drive red-green cycles. Capture outputs from `pg_regress` runs to confirm failure/success.
   - Mock or stub network boundaries initially; only integrate real HTTP calls when core parsing and context assembly logic is covered.
3. **Implementation Guidance**
   - Structure code using PostgreSQL conventions (tab indentation, `snake_case`, proper memory contexts).
   - Encapsulate HTTP logic behind a function that can be swapped for mocks in tests.
   - Ensure error messages are user-friendly and instrumented for logs.

## Elixir Service Tasks
1. **Design First**
   - Define module boundaries (`PgpromptService.Router`, `PgpromptService.LlmClient`, `PgpromptService.ContextBuilder`, etc.).
   - Specify supervision tree updates, request validation pipeline, and timeout handling.
   - Outline configuration (service port, Gemini API keys via `config/*.exs` and environment variables).
2. **TDD Workflow**
   - Begin with request contract tests (`mix test`) using ExUnit. Stub `GeminiEx` with `Mox` or similar to keep tests deterministic.
   - Add integration-style tests covering end-to-end prompt handling, response shaping, and error paths.
   - Keep coverage high for edge cases: invalid prompts, Gemini timeouts, SQL validation failures.
3. **Implementation Guidance**
   - Use `GeminiEx.generate/2` (or equivalent) behind an interface module so it can be mocked.
   - Normalize responses to the JSON schema expected by the PostgreSQL extension (`status`, `sql`, `error` fields).
   - Provide instrumentation hooks (logging, telemetry) for observability.

## Joint Concerns
- Maintain a shared schema/context contract (e.g., JSON payload shape) and document changes immediately.
- Establish integration tests (possibly via a mixed environment script) that exercise the full chain: PostgreSQL prompt → Elixir service → Gemini stub → SQL response.
- Capture configuration instructions in `docs/` alongside updates (e.g., `docs/security.md`, `docs/setup.md`).

## Completion Criteria
The task is done when:
- All planned tests exist and pass in CI and locally.
- The PostgreSQL extension can register `\llm`, gather context, call the Elixir service, and handle responses gracefully.
- The Elixir service reliably transforms prompts into validated SQL using `gemini_ex`, with fallbacks for failures.
- Documentation reflects the implemented architecture, configuration, and operational procedures.

Persistently report progress, blockers, and test outcomes after each change set.
