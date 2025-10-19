#ifndef PG_PROMPT_WORKER_H
#define PG_PROMPT_WORKER_H

#include "postgres.h"
#include "utils/jsonb.h"

extern int pgprompt_queue_poll_interval_ms;
extern Jsonb *pgprompt_call_service(text *prompt, Jsonb *options);
extern void pgprompt_complete_request(int64 request_id, Jsonb *response);
extern void pgprompt_fail_request(int64 request_id, const char *message);

extern void pgprompt_register_worker(void);
extern void pgprompt_worker_main(Datum main_arg);

#endif /* PG_PROMPT_WORKER_H */
