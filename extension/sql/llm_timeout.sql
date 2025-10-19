\set QUIET 1
SET client_min_messages TO warning;
DROP EXTENSION IF EXISTS pgprompt CASCADE;
DROP SCHEMA IF EXISTS pgprompt CASCADE;
CREATE SCHEMA pgprompt;
CREATE EXTENSION pgprompt;
\set QUIET 0

SET pgprompt.inline_processing = off;
SET pgprompt.wait_timeout_ms = 50;
SELECT pgprompt.llm('this should time out');
RESET pgprompt.inline_processing;
RESET pgprompt.wait_timeout_ms;
