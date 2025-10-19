\set QUIET 1
SET client_min_messages TO warning;
DROP EXTENSION IF EXISTS pgprompt CASCADE;
DROP SCHEMA IF EXISTS pgprompt CASCADE;
CREATE SCHEMA pgprompt;
CREATE EXTENSION pgprompt;
\set QUIET 0

SET client_min_messages TO notice;
SELECT pgprompt.llm('count the orders from yesterday');
SET client_min_messages TO warning;

SELECT status, prompt
FROM pgprompt.request_queue;
