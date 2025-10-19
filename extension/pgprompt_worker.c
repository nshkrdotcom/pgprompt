#include "postgres.h"

#include "executor/spi.h"
#include "libpq/pqsignal.h"
#include "miscadmin.h"
#include "pgstat.h"
#include "postmaster/bgworker.h"
#include "storage/ipc.h"
#include "storage/latch.h"
#include "storage/proc.h"
#include "tcop/utility.h"
#include "utils/builtins.h"
#include "utils/guc.h"
#include "utils/jsonb.h"
#include "utils/memutils.h"
#include "utils/varlena.h"
#include "utils/snapmgr.h"
#include "access/xact.h"

#include "pgprompt_worker.h"

static int pgprompt_worker_serial = 0;
static volatile sig_atomic_t got_sighup = false;

static void pgprompt_worker_sighup(SIGNAL_ARGS);

static bool pgprompt_worker_claim_request(int64 *request_id);
static bool pgprompt_worker_fetch_payload(int64 request_id, text **prompt, Jsonb **options);
static void pgprompt_worker_process(int64 request_id);

static void
pgprompt_worker_sighup(SIGNAL_ARGS)
{
	int save_errno = errno;

	got_sighup = true;
	SetLatch(MyLatch);
	errno = save_errno;
}

PGDLLEXPORT void
pgprompt_worker_main(Datum main_arg)
{
	Oid		dboid = DatumGetObjectId(main_arg);

pqsignal(SIGHUP, pgprompt_worker_sighup);
pqsignal(SIGTERM, die);

	BackgroundWorkerUnblockSignals();
	BackgroundWorkerInitializeConnectionByOid(dboid, InvalidOid, 0);
	ereport(LOG,
			(errmsg("pgprompt worker started for database %u", dboid)));

	for (;;)
	{
		int64 request_id;

		CHECK_FOR_INTERRUPTS();

		if (pgprompt_worker_claim_request(&request_id))
		{
			pgprompt_worker_process(request_id);
			continue;
		}

		WaitLatch(&MyProc->procLatch,
				  WL_LATCH_SET | WL_TIMEOUT | WL_EXIT_ON_PM_DEATH,
				  pgprompt_queue_poll_interval_ms,
				  PG_WAIT_EXTENSION);
		ResetLatch(&MyProc->procLatch);

		if (got_sighup)
		{
			got_sighup = false;
			ProcessConfigFile(PGC_SIGHUP);
		}
	}
}

void
pgprompt_register_worker(void)
{
    BackgroundWorker	worker;
    BackgroundWorkerHandle *handle = NULL;
    BgwHandleStatus status;
    pid_t   pid;

    if (!OidIsValid(MyDatabaseId))
    {
        return;
    }

	MemSet(&worker, 0, sizeof(BackgroundWorker));

	worker.bgw_flags = BGWORKER_SHMEM_ACCESS | BGWORKER_BACKEND_DATABASE_CONNECTION;
	worker.bgw_start_time = BgWorkerStart_ConsistentState;
	worker.bgw_restart_time = 5;
	snprintf(worker.bgw_name, BGW_MAXLEN, "pgprompt worker %d", ++pgprompt_worker_serial);
	snprintf(worker.bgw_type, BGW_MAXLEN, "pgprompt worker");
	snprintf(worker.bgw_library_name, BGW_MAXLEN, "pgprompt");
	snprintf(worker.bgw_function_name, BGW_MAXLEN, "pgprompt_worker_main");
	worker.bgw_main_arg = ObjectIdGetDatum(MyDatabaseId);
	worker.bgw_notify_pid = MyProcPid;

    if (!RegisterDynamicBackgroundWorker(&worker, &handle))
    {
        ereport(WARNING,
                (errmsg("pgprompt: could not start background worker")));
        return;
    }

    status = WaitForBackgroundWorkerStartup(handle, &pid);
    if (status != BGWH_STARTED)
    {
        ereport(WARNING,
                (errmsg("pgprompt: background worker failed to start")));
    }

    if (handle != NULL)
        pfree(handle);
}

static void
pgprompt_worker_process(int64 request_id)
{
	text   *prompt = NULL;
	Jsonb  *options = NULL;
	Jsonb  *response = NULL;

	if (!pgprompt_worker_fetch_payload(request_id, &prompt, &options))
		return;

	PG_TRY();
	{
		response = pgprompt_call_service(prompt, options);

		StartTransactionCommand();
		PushActiveSnapshot(GetTransactionSnapshot());
		pgprompt_complete_request(request_id, response);
		PopActiveSnapshot();
		CommitTransactionCommand();
		ereport(DEBUG1,
				(errmsg("pgprompt worker completed request %ld",
					(long) request_id)));
	}
	PG_CATCH();
	{
		ErrorData  *edata;
		MemoryContext oldctx;

		oldctx = MemoryContextSwitchTo(TopMemoryContext);
		edata = CopyErrorData();
		FlushErrorState();
		MemoryContextSwitchTo(oldctx);

		StartTransactionCommand();
		PushActiveSnapshot(GetTransactionSnapshot());
		pgprompt_fail_request(request_id, edata->message);
		PopActiveSnapshot();
		CommitTransactionCommand();
		FreeErrorData(edata);
	}
	PG_END_TRY();

	if (response != NULL)
		pfree(response);
	if (prompt != NULL)
		pfree(prompt);
	if (options != NULL)
		pfree(options);
}

static bool
pgprompt_worker_claim_request(int64 *request_id)
{
	int		spi_rc;
	bool	found = false;

	StartTransactionCommand();
	PushActiveSnapshot(GetTransactionSnapshot());

	if (SPI_connect() != SPI_OK_CONNECT)
		elog(ERROR, "pgprompt worker: SPI_connect failed");

	spi_rc = SPI_execute(
		"WITH next AS ("
		"    SELECT id"
		"      FROM pgprompt.request_queue"
		"     WHERE status = 'pending'"
		"     ORDER BY created_at"
		"     LIMIT 1"
		"     FOR UPDATE SKIP LOCKED"
		")"
		"UPDATE pgprompt.request_queue"
		"   SET status = 'processing',"
		"       updated_at = clock_timestamp()"
		" WHERE id IN (SELECT id FROM next)"
		" RETURNING id",
		false,
		0);

	if (spi_rc == SPI_OK_UPDATE && SPI_processed == 1)
	{
		Datum id_datum;
		bool isnull;

		id_datum = SPI_getbinval(SPI_tuptable->vals[0],
								  SPI_tuptable->tupdesc,
								  1,
								  &isnull);
		if (!isnull)
		{
			*request_id = DatumGetInt64(id_datum);
			ereport(DEBUG1,
					(errmsg("pgprompt worker claimed request %ld",
						(long) *request_id)));
			found = true;
		}
	}

	SPI_finish();
	PopActiveSnapshot();
	CommitTransactionCommand();

	return found;
}

static bool
pgprompt_worker_fetch_payload(int64 request_id, text **prompt, Jsonb **options)
{
	int		spi_rc;
	bool	isnull;
	Datum	prompt_datum;
	Datum	options_datum;
	text   *prompt_txt;
	Size	prompt_len;
	Jsonb  *options_json;
	Size	options_size;

	StartTransactionCommand();
	PushActiveSnapshot(GetTransactionSnapshot());

	if (SPI_connect() != SPI_OK_CONNECT)
		elog(ERROR, "pgprompt worker: SPI_connect failed");

	spi_rc = SPI_execute_with_args(
		"SELECT prompt, options"
		"  FROM pgprompt.request_queue"
		" WHERE id = $1",
		1,
		(Oid[]) {INT8OID},
		(Datum[]) {Int64GetDatum(request_id)},
		NULL,
		true,
		1);

	if (spi_rc != SPI_OK_SELECT || SPI_processed != 1)
	{
		SPI_finish();
		return false;
	}

	prompt_datum = SPI_getbinval(SPI_tuptable->vals[0],
										 SPI_tuptable->tupdesc,
										 1,
										 &isnull);
	if (isnull)
	{
		SPI_finish();
		return false;
	}

	prompt_txt = DatumGetTextPP(prompt_datum);
	prompt_len = VARSIZE_ANY_EXHDR(prompt_txt);
	*prompt = cstring_to_text_with_len(VARDATA_ANY(prompt_txt), prompt_len);
	if ((Pointer) prompt_txt != DatumGetPointer(prompt_datum))
		pfree(prompt_txt);

	options_datum = SPI_getbinval(SPI_tuptable->vals[0],
										  SPI_tuptable->tupdesc,
										  2,
										 &isnull);
	if (!isnull)
	{
		options_json = DatumGetJsonbP(options_datum);
		options_size = VARSIZE(options_json);
		*options = (Jsonb *) palloc(options_size);
		memcpy(*options, options_json, options_size);
	}
	else
		*options = NULL;

	SPI_finish();
	PopActiveSnapshot();
	CommitTransactionCommand();

	return true;
}
