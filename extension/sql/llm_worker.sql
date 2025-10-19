\set QUIET 1
SET client_min_messages TO warning;
DROP EXTENSION IF EXISTS pgprompt CASCADE;
DROP SCHEMA IF EXISTS pgprompt CASCADE;
CREATE SCHEMA pgprompt;
CREATE EXTENSION pgprompt;
\set QUIET 0

LOAD 'pgprompt';
SET pgprompt.worker_count = 1;
SET pgprompt.inline_processing = off;
SELECT pgprompt.start_workers();
SELECT pg_sleep(0.1);
SET client_min_messages TO notice;
SELECT pgprompt.llm('handled by worker');
