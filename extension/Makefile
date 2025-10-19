EXTENSION = pgprompt
MODULE_big = pgprompt
OBJS = pgprompt.o pgprompt_worker.o

PGFILEDESC = "pgprompt - natural language to SQL extension"

DATA = sql/pgprompt--0.1.0.sql

REGRESS = llm_command llm_arguments llm_queue llm_config llm_timeout llm_worker

PG_CPPFLAGS = -DUSE_ASSERT_CHECKING
SHLIB_LINK += -lcurl

PG_CONFIG ?= pg_config
PGXS := $(shell $(PG_CONFIG) --pgxs)
include $(PGXS)
