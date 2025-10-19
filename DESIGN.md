# pgprompt - Design Documentation

## Overview

**pgprompt** is a PostgreSQL extension that enables natural language query generation through an LLM interface. It adds a custom `\llm` command to the PostgreSQL REPL that routes natural language requests to an Elixir application, which uses Google's Gemini API (via `gemini_ex`) to generate SQL queries.

## Architecture

### High-Level Flow

```
┌─────────────────────┐
│   PostgreSQL REPL   │
│    (psql client)    │
└──────────┬──────────┘
           │ \llm write a select statement...
           ▼
┌─────────────────────┐
│  pgprompt Extension │
│    (C/PostgreSQL)   │
└──────────┬──────────┘
           │ HTTP/JSON
           ▼
┌─────────────────────┐
│   Elixir Service    │
│  (Phoenix/Cowboy)   │
└──────────┬──────────┘
           │ API Call
           ▼
┌─────────────────────┐
│   Gemini API        │
│  (via gemini_ex)    │
└──────────┬──────────┘
           │ Response
           ▼
┌─────────────────────┐
│   Elixir Service    │
│   Returns JSON      │
└──────────┬──────────┘
           │ {status, sql, error}
           ▼
┌─────────────────────┐
│  pgprompt Extension │
│   Executes SQL or   │
│   Returns Error     │
└─────────────────────┘
```

## Component Design

### 1. PostgreSQL Extension (C)

**File: `pgprompt.c`**

#### Responsibilities
- Register custom `\llm` metacommand with PostgreSQL
- Parse user input after `\llm` command
- Gather database context (schema, tables, columns)
- Make HTTP request to Elixir service
- Parse JSON response
- Execute generated SQL or display error

#### Key Functions

```c
// Extension initialization
void _PG_init(void);

// Command handler
PG_FUNCTION_INFO_V1(pgprompt_execute);
Datum pgprompt_execute(PG_FUNCTION_ARGS);

// HTTP client for Elixir service
char* call_elixir_service(const char* prompt, const char* context);

// Context gathering
char* get_database_context(void);

// SQL execution
void execute_generated_sql(const char* sql);
```

#### Database Context Extraction

The extension will gather:
- Current database name
- Available schemas
- Table names and structures
- Column names and types
- Foreign key relationships
- Recent query history (optional)

```sql
-- Context gathering queries
SELECT table_schema, table_name, column_name, data_type
FROM information_schema.columns
WHERE table_schema NOT IN ('pg_catalog', 'information_schema');
```

#### HTTP Communication

Using `libcurl` (lightweight C HTTP client):
- POST request to `http://localhost:4000/api/llm`
- Content-Type: `application/json`
- Body: `{"prompt": "...", "context": {...}}`

### 2. Elixir Service

**Dependencies:**
- Phoenix Framework (or standalone Cowboy/Plug)
- `gemini_ex` from Hex
- `jason` for JSON parsing
- `httpoison` (if needed for additional requests)

#### Application Structure

```
pgprompt_service/
├── mix.exs
├── config/
│   ├── config.exs
│   ├── dev.exs
│   └── prod.exs
├── lib/
│   ├── pgprompt_service.ex
│   ├── pgprompt_service/
│   │   ├── application.ex
│   │   ├── router.ex
│   │   ├── llm_handler.ex
│   │   ├── prompt_builder.ex
│   │   └── sql_validator.ex
└── test/
```

#### Core Modules

**`PgpromptService.Router`** (Plug.Router or Phoenix.Router)
```elixir
defmodule PgpromptService.Router do
  use Plug.Router

  plug :match
  plug :dispatch

  post "/api/llm" do
    # Handle LLM request
    PgpromptService.LLMHandler.process(conn)
  end
end
```

**`PgpromptService.LLMHandler`**
```elixir
defmodule PgpromptService.LLMHandler do
  @moduledoc """
  Handles incoming LLM requests from PostgreSQL extension
  """

  def process(conn) do
    with {:ok, body} <- read_body(conn),
         {:ok, params} <- Jason.decode(body),
         {:ok, sql} <- generate_sql(params) do

      json_response(conn, %{
        status: "valid",
        sql: sql,
        error: nil
      })
    else
      {:error, reason} ->
        json_response(conn, %{
          status: "error",
          sql: nil,
          error: reason
        })
    end
  end

  defp generate_sql(%{"prompt" => prompt, "context" => context}) do
    PgpromptService.PromptBuilder.build(prompt, context)
    |> call_gemini()
    |> validate_sql()
  end
end
```

**`PgpromptService.PromptBuilder`**
```elixir
defmodule PgpromptService.PromptBuilder do
  @moduledoc """
  Constructs prompts for Gemini with database context
  """

  def build(user_prompt, db_context) do
    """
    You are a PostgreSQL SQL expert. Generate a valid PostgreSQL query based on the following:

    Database Context:
    #{format_context(db_context)}

    User Request:
    #{user_prompt}

    Requirements:
    1. Return ONLY the SQL query, no explanations
    2. Use proper PostgreSQL syntax
    3. Include appropriate WHERE clauses, JOINs if needed
    4. Consider performance and use LIMIT when appropriate
    5. Ensure the query is safe (no DROP, DELETE without WHERE, etc.)

    SQL Query:
    """
  end

  defp format_context(context) do
    # Format schema, tables, columns into readable text
  end
end
```

**`PgpromptService.SQLValidator`**
```elixir
defmodule PgpromptService.SQLValidator do
  @moduledoc """
  Validates generated SQL before returning to PostgreSQL
  """

  @dangerous_keywords ["DROP", "TRUNCATE", "DELETE FROM", "UPDATE"]

  def validate(sql) do
    sql = String.trim(sql)

    cond do
      String.length(sql) == 0 ->
        {:error, "Empty SQL generated"}

      contains_dangerous_keywords?(sql) ->
        {:error, "Generated SQL contains potentially dangerous operations"}

      !starts_with_select?(sql) ->
        {:warn, sql}  # Allow but warn

      true ->
        {:ok, sql}
    end
  end

  defp contains_dangerous_keywords?(sql) do
    upper_sql = String.upcase(sql)
    Enum.any?(@dangerous_keywords, &String.contains?(upper_sql, &1))
  end
end
```

#### Gemini Integration

**`mix.exs` dependency:**
```elixir
{:gemini_ex, "~> 0.1.0"}
```

**Configuration (`config/config.exs`):**
```elixir
config :gemini_ex,
  api_key: System.get_env("GEMINI_API_KEY")

config :pgprompt_service,
  port: 4000,
  gemini_model: "gemini-2.0-flash-exp",
  max_tokens: 1000,
  temperature: 0.2  # Low temperature for consistent SQL generation
```

**Gemini Call:**
```elixir
defmodule PgpromptService.GeminiClient do
  def generate_sql(prompt) do
    case Gemini.chat(prompt,
      model: "gemini-2.0-flash-exp",
      temperature: 0.2,
      max_tokens: 1000
    ) do
      {:ok, %{text: sql}} ->
        {:ok, clean_sql(sql)}

      {:error, reason} ->
        {:error, "Gemini API error: #{inspect(reason)}"}
    end
  end

  defp clean_sql(text) do
    text
    |> String.trim()
    |> String.replace(~r/^```sql\n/, "")
    |> String.replace(~r/\n```$/, "")
    |> String.trim()
  end
end
```

### 3. Communication Protocol

#### Request Format (PostgreSQL → Elixir)

```json
{
  "prompt": "write a select statement that selects all with limit 5",
  "context": {
    "database": "mydb",
    "schema": "public",
    "tables": [
      {
        "name": "users",
        "columns": [
          {"name": "id", "type": "integer"},
          {"name": "email", "type": "varchar"},
          {"name": "created_at", "type": "timestamp"}
        ]
      },
      {
        "name": "orders",
        "columns": [
          {"name": "id", "type": "integer"},
          {"name": "user_id", "type": "integer"},
          {"name": "total", "type": "numeric"}
        ]
      }
    ]
  }
}
```

#### Response Format (Elixir → PostgreSQL)

**Success:**
```json
{
  "status": "valid",
  "sql": "SELECT * FROM users LIMIT 5;",
  "error": null
}
```

**Error:**
```json
{
  "status": "error",
  "sql": null,
  "error": "Unable to generate SQL: ambiguous table reference"
}
```

**Warning (potentially dangerous):**
```json
{
  "status": "warning",
  "sql": "DELETE FROM users WHERE id = 1;",
  "error": "Query contains DELETE operation. Proceed with caution."
}
```

## Usage Examples

### Basic Query
```sql
\llm show me all users
-- Generated: SELECT * FROM users;

\llm find users created in the last 7 days
-- Generated: SELECT * FROM users WHERE created_at >= NOW() - INTERVAL '7 days';
```

### Join Query
```sql
\llm show me users and their total order amounts
-- Generated:
-- SELECT u.email, SUM(o.total) as total_spent
-- FROM users u
-- JOIN orders o ON u.id = o.user_id
-- GROUP BY u.email;
```

### With Context
```sql
\llm what are the top 10 customers by order value
-- Generated:
-- SELECT u.email, SUM(o.total) as total_spent
-- FROM users u
-- JOIN orders o ON u.id = o.user_id
-- GROUP BY u.email
-- ORDER BY total_spent DESC
-- LIMIT 10;
```

## Installation & Setup

### 1. PostgreSQL Extension

```bash
# Build extension
cd pgprompt-extension
make
sudo make install

# Enable in PostgreSQL
psql -U postgres -d mydb
CREATE EXTENSION pgprompt;
```

### 2. Elixir Service

```bash
# Clone and setup
cd pgprompt-service
mix deps.get
mix compile

# Set environment variable
export GEMINI_API_KEY="your-api-key-here"

# Run service
mix run --no-halt

# Or with Phoenix
mix phx.server
```

### 3. Configuration

**PostgreSQL config (`postgresql.conf` or session):**
```sql
-- Set Elixir service endpoint
SET pgprompt.service_url = 'http://localhost:4000/api/llm';
SET pgprompt.timeout = 30000;  -- 30 second timeout
```

## Security Considerations

### SQL Injection Prevention
- All user input is sent as plain text prompt, never interpolated
- Gemini generates queries in isolation
- Validator checks for dangerous patterns
- Optional: require confirmation for DDL/DML operations

### API Key Management
- Store Gemini API key in environment variables
- Never commit keys to version control
- Use separate keys for dev/prod
- Implement rate limiting

### Network Security
- Elixir service runs on localhost by default
- Consider authentication token for production
- Use HTTPS in production deployments
- Firewall rules to restrict access

## Performance Optimization

### Caching
- Cache similar prompts → SQL mappings
- Use ETS for fast in-memory cache in Elixir
- Configurable TTL (time-to-live)

### Connection Pooling
- Reuse HTTP connections from PostgreSQL
- Connection pool in libcurl

### Context Optimization
- Only send relevant schema info
- Limit to current schema by default
- Option to expand to full database

## Error Handling

### Extension Errors
- Network timeout → clear error message
- Service unavailable → fallback message
- Invalid JSON → parsing error

### Elixir Errors
- Gemini API failure → retry logic (3 attempts)
- Invalid SQL generated → return error with explanation
- Timeout → configurable deadline

## Future Enhancements

1. **Query Explanation Mode**
   ```sql
   \llm explain SELECT * FROM users WHERE created_at > '2024-01-01'
   ```

2. **Query Optimization Suggestions**
   ```sql
   \llm optimize SELECT * FROM large_table
   ```

3. **Multi-turn Conversations**
   - Remember context from previous commands
   - Refinement: "make that query faster"

4. **Result Formatting**
   - Natural language summaries of results
   - Chart/visualization suggestions

5. **Safety Rails**
   - Dry-run mode (show SQL without executing)
   - Confirmation prompts for DML operations
   - Transaction wrapping

## Development Roadmap

### Phase 1: MVP (v0.1.0)
- [ ] Basic PostgreSQL extension with `\llm` command
- [ ] Elixir service with Gemini integration
- [ ] Simple SELECT query generation
- [ ] Basic error handling

### Phase 2: Safety & Validation (v0.2.0)
- [ ] SQL validation and safety checks
- [ ] Context-aware schema extraction
- [ ] Comprehensive error messages
- [ ] Unit and integration tests

### Phase 3: Production Ready (v1.0.0)
- [ ] Performance optimization
- [ ] Caching layer
- [ ] Security hardening
- [ ] Documentation and examples
- [ ] CI/CD pipeline

## Dependencies

### PostgreSQL Extension (C)
- PostgreSQL development headers (>=12)
- libcurl
- cJSON (JSON parsing)

### Elixir Service
- Elixir >= 1.14
- Phoenix Framework >= 1.7 (or Plug/Cowboy)
- gemini_ex >= 0.1.0
- jason >= 1.4
- httpoison >= 2.0

## Contributing

See CONTRIBUTING.md for development setup and guidelines.

## License

MIT License - See LICENSE file for details.

---

**Project Status:** Design Phase

**Repository:** https://github.com/nshkrdotcom/pgprompt
