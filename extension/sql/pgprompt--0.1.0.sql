\echo Use "CREATE EXTENSION pgprompt" to load this file. \quit

CREATE FUNCTION pgprompt.version()
RETURNS text
LANGUAGE sql
AS $$
  SELECT '0.1.0';
$$;

CREATE FUNCTION pgprompt.llm(prompt text, options jsonb DEFAULT '{}'::jsonb)
RETURNS text
AS 'MODULE_PATHNAME', 'pgprompt_llm'
LANGUAGE C STRICT;
CREATE FUNCTION pgprompt.start_workers()
RETURNS void
AS '$libdir/pgprompt', 'pgprompt_start_workers'
LANGUAGE C STRICT;


CREATE SEQUENCE pgprompt.request_id_seq;

CREATE TABLE pgprompt.request_queue (
	id bigint PRIMARY KEY DEFAULT nextval('pgprompt.request_id_seq'),
	prompt text NOT NULL,
	options jsonb NOT NULL DEFAULT '{}'::jsonb,
	status text NOT NULL DEFAULT 'pending',
	created_at timestamptz NOT NULL DEFAULT clock_timestamp(),
	updated_at timestamptz NOT NULL DEFAULT clock_timestamp(),
	response jsonb
);

ALTER SEQUENCE pgprompt.request_id_seq OWNED BY pgprompt.request_queue.id;
