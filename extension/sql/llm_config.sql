\set QUIET 1
SET client_min_messages TO warning;
DROP EXTENSION IF EXISTS pgprompt CASCADE;
DROP SCHEMA IF EXISTS pgprompt CASCADE;
CREATE SCHEMA pgprompt;
CREATE EXTENSION pgprompt;
\set QUIET 0

SHOW pgprompt.queue_poll_interval_ms;
SHOW pgprompt.wait_timeout_ms;
