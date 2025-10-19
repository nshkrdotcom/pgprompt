/*
 * pgprompt.c
 *		Minimal entrypoints for pgprompt extension.
 */

#include "postgres.h"

#include <stdlib.h>

#include "executor/spi.h"
#include "fmgr.h"
#include "miscadmin.h"
#include "tcop/tcopprot.h"
#include "utils/builtins.h"
#include "utils/guc.h"
#include "utils/json.h"
#include "utils/jsonb.h"
#include "utils/timestamp.h"
#include "utils/snapmgr.h"
#include "tcop/utility.h"

#include "pgprompt_worker.h"

#include "lib/stringinfo.h"

PG_MODULE_MAGIC;

char *pgprompt_service_url = NULL;
int	pgprompt_worker_count = 0;
int	pgprompt_http_timeout_ms = 30000;
int	pgprompt_queue_poll_interval_ms = 250;
int	pgprompt_wait_timeout_ms = 30000;
bool pgprompt_inline_processing = true;

PGDLLEXPORT void	_PG_init(void);
Datum		pgprompt_llm(PG_FUNCTION_ARGS);
Datum		pgprompt_start_workers(PG_FUNCTION_ARGS);

PG_FUNCTION_INFO_V1(pgprompt_llm);
PG_FUNCTION_INFO_V1(pgprompt_start_workers);

static Jsonb *pgprompt_jsonb_from_cstring(const char *json);
static Jsonb *pgprompt_copy_jsonb(Jsonb *source);
static int64 pgprompt_enqueue_request(text *prompt, Jsonb *options);
void pgprompt_complete_request(int64 request_id, Jsonb *response);
static Jsonb *pgprompt_wait_for_completion(int64 request_id);
static char *pgprompt_http_stub(void);
Jsonb *pgprompt_call_service(text *prompt, Jsonb *options);
void pgprompt_fail_request(int64 request_id, const char *message);

PGDLLEXPORT void
_PG_init(void)
{
	ereport(LOG, (errmsg("pgprompt _PG_init running")));
	DefineCustomStringVariable("pgprompt.service_url",
							   "HTTP endpoint used for LLM translation.",
							   NULL,
							   &pgprompt_service_url,
							   "http://localhost:4000/api/llm",
							   PGC_SUSET,
							   0,
							   NULL,
							   NULL,
							   NULL);

	DefineCustomIntVariable("pgprompt.http_timeout_ms",
						"Timeout for HTTP requests to the pgprompt service.",
						NULL,
						&pgprompt_http_timeout_ms,
						30000,
						100,
						60000,
						PGC_USERSET,
						0,
						NULL,
						NULL,
						NULL);

	DefineCustomIntVariable("pgprompt.queue_poll_interval_ms",
						"Sleep interval between queue polls while waiting for results.",
						NULL,
						&pgprompt_queue_poll_interval_ms,
						250,
						10,
						1000,
						PGC_USERSET,
						0,
						NULL,
						NULL,
						NULL);

	DefineCustomIntVariable("pgprompt.wait_timeout_ms",
					"Maximum time that pgprompt.llm waits for completion.",
					NULL,
					&pgprompt_wait_timeout_ms,
					30000,
					10,
					600000,
					PGC_USERSET,
					0,
					NULL,
					NULL,
					NULL);

	DefineCustomIntVariable("pgprompt.worker_count",
					"Number of pgprompt background workers to launch.",
					NULL,
					&pgprompt_worker_count,
					0,
					0,
					32,
					PGC_SUSET,
					0,
					NULL,
					NULL,
					NULL);

	DefineCustomBoolVariable("pgprompt.inline_processing",
						"Process pgprompt requests synchronously when background workers are unavailable.",
						NULL,
						&pgprompt_inline_processing,
						true,
						PGC_USERSET,
						0,
						NULL,
						NULL,
						NULL);

}

static Jsonb *
pgprompt_jsonb_from_cstring(const char *json)
{
	Datum		json_datum;

	json_datum = CStringGetDatum(json);

	return DatumGetJsonbP(DirectFunctionCall1(jsonb_in, json_datum));
}

static Jsonb *
pgprompt_copy_jsonb(Jsonb *source)
{
	Jsonb *copy;

	if (source == NULL)
		return NULL;

	copy = (Jsonb *) palloc(VARSIZE(source));
	memcpy(copy, source, VARSIZE(source));

	return copy;
}

static char *
pgprompt_http_stub(void)
{
	return pstrdup("{\"status\":\"ok\",\"sql\":\"SELECT 1\"}");
}

Jsonb *
pgprompt_call_service(text *prompt, Jsonb *options)
{
	char   *response_json = pgprompt_http_stub();
	Jsonb  *response = pgprompt_jsonb_from_cstring(response_json);

	pfree(response_json);
	return response;
}

static int64
pgprompt_enqueue_request(text *prompt, Jsonb *options)
{
	Oid		argtypes[2] = {TEXTOID, JSONBOID};
	Datum		values[2];
	int			spi_rc;
	int64		request_id = 0;
	char	   *request_id_str = NULL;

	values[0] = PointerGetDatum(prompt);
	values[1] = JsonbPGetDatum(options);

	if (SPI_connect() != SPI_OK_CONNECT)
		elog(ERROR, "pgprompt: SPI_connect failed");

	spi_rc = SPI_execute_with_args(
				"INSERT INTO pgprompt.request_queue (prompt, options)"
				" VALUES ($1, $2) RETURNING id",
				2,
				argtypes,
				values,
				NULL,
				false,
				0);

	if (spi_rc != SPI_OK_INSERT_RETURNING || SPI_processed != 1)
	{
		SPI_finish();
		elog(ERROR, "pgprompt: failed to enqueue request");
	}

	request_id_str = SPI_getvalue(SPI_tuptable->vals[0],
									 SPI_tuptable->tupdesc,
									 1);

	if (request_id_str == NULL)
	{
		SPI_finish();
		elog(ERROR, "pgprompt: failed to read request id");
	}

	request_id = strtoll(request_id_str, NULL, 10);
	pfree(request_id_str);

	CommandCounterIncrement();

	SPI_finish();

	ereport(DEBUG1, (errmsg("pgprompt enqueue: id=%ld", (long) request_id)));

	return request_id;
}

void
pgprompt_complete_request(int64 request_id, Jsonb *response)
{
	Oid		argtypes[2] = {INT8OID, JSONBOID};
	Datum		values[2];
	char		nulls[2] = {0, 0};
	int			spi_rc;

	values[0] = Int64GetDatum(request_id);

	if (response != NULL)
		values[1] = JsonbPGetDatum(response);
	else
	{
		values[1] = (Datum) 0;
		nulls[1] = 'n';
	}

	if (SPI_connect() != SPI_OK_CONNECT)
		elog(ERROR, "pgprompt: SPI_connect failed");

	spi_rc = SPI_execute_with_args(
				"UPDATE pgprompt.request_queue"
				"   SET status = 'completed',"
				"       response = $2,"
				"       updated_at = clock_timestamp()"
				" WHERE id = $1",
				2,
				argtypes,
				values,
				nulls,
				false,
				0);

	if (spi_rc != SPI_OK_UPDATE)
	{
		SPI_finish();
		elog(ERROR, "pgprompt: failed to update request status");
	}

	CommandCounterIncrement();

	SPI_finish();

	ereport(DEBUG1,
			(errmsg("pgprompt complete: marked request %ld", (long) request_id)));
}

void
pgprompt_fail_request(int64 request_id, const char *message)
{
	Oid		argtypes[2] = {INT8OID, JSONBOID};
	Datum		values[2];
	char		nulls[2] = {0, 0};
	Jsonb	 *response = NULL;
	int			spi_rc;

	if (message != NULL)
	{
		StringInfoData buf;

		initStringInfo(&buf);
		appendStringInfoString(&buf, "{\"status\":\"error\",\"error\":\"");
		escape_json(&buf, message);
		appendStringInfoString(&buf, "\"}");
		response = pgprompt_jsonb_from_cstring(buf.data);
		pfree(buf.data);
	}

	values[0] = Int64GetDatum(request_id);
	if (response != NULL)
		values[1] = JsonbPGetDatum(response);
	else
	{
		values[1] = (Datum) 0;
		nulls[1] = 'n';
	}

	if (SPI_connect() != SPI_OK_CONNECT)
		elog(ERROR, "pgprompt: SPI_connect failed");

	spi_rc = SPI_execute_with_args(
				"UPDATE pgprompt.request_queue"
				"   SET status = 'failed',"
				"       response = $2,"
				"       updated_at = clock_timestamp()"
				" WHERE id = $1",
				2,
				argtypes,
				values,
				nulls,
				false,
				0);

	if (spi_rc != SPI_OK_UPDATE)
	{
		SPI_finish();
		elog(ERROR, "pgprompt: failed to mark request failed");
	}

	CommandCounterIncrement();

	SPI_finish();

	if (response != NULL)
		pfree(response);
}

static Jsonb *
pgprompt_wait_for_completion(int64 request_id)
{
	TimestampTz deadline = TimestampTzPlusMilliseconds(GetCurrentTimestamp(),
											 pgprompt_wait_timeout_ms);

	for (;;)
	{
		int			spi_rc;
		Jsonb	   *response = NULL;
		char	   *status = NULL;
		bool		completed = false;
		bool		spi_active = false;

		CHECK_FOR_INTERRUPTS();

		PG_TRY();
		{
			PushActiveSnapshot(GetTransactionSnapshot());

			if (SPI_connect() != SPI_OK_CONNECT)
				elog(ERROR, "pgprompt: SPI_connect failed");
			spi_active = true;

			spi_rc = SPI_execute_with_args(
					"SELECT status, response"
					"  FROM pgprompt.request_queue"
					" WHERE id = $1",
					1,
					(Oid[]) {INT8OID},
					(Datum[]) {Int64GetDatum(request_id)},
					NULL,
					true,
					1);

			if (spi_rc != SPI_OK_SELECT)
				elog(ERROR, "pgprompt: failed to poll request_queue");

			if (SPI_processed == 1)
			{
				HeapTuple	tup = SPI_tuptable->vals[0];
				TupleDesc	tupdesc = SPI_tuptable->tupdesc;
				bool		isnull;

				status = SPI_getvalue(tup, tupdesc, 1);
				ereport(DEBUG1,
						(errmsg("pgprompt wait: status=%s",
							status ? status : "<null>")));

				if (status != NULL && strcmp(status, "completed") == 0)
				{
					Datum response_datum = SPI_getbinval(tup, tupdesc, 2, &isnull);

					if (!isnull)
						response = pgprompt_copy_jsonb(DatumGetJsonbP(response_datum));

					completed = true;
				}
				else if (status != NULL && strcmp(status, "failed") == 0)
				{
					Datum response_datum = SPI_getbinval(tup, tupdesc, 2, &isnull);
					Jsonb *err_json = NULL;
					StringInfoData errbuf;

					if (!isnull)
						err_json = pgprompt_copy_jsonb(DatumGetJsonbP(response_datum));

					initStringInfo(&errbuf);
					if (err_json != NULL)
					{
						JsonbToCString(&errbuf, &err_json->root, VARSIZE(err_json));
						pfree(err_json);
						if (status)
							pfree(status);
						ereport(ERROR,
							(errcode(ERRCODE_INTERNAL_ERROR),
							 errmsg("pgprompt request failed: %s", errbuf.data)));
					}

					if (status)
						pfree(status);

					ereport(ERROR,
						(errcode(ERRCODE_INTERNAL_ERROR),
						 errmsg("pgprompt request failed without details")));
				}

				if (status)
					pfree(status);
			}
			else
				ereport(DEBUG1,
						(errmsg("pgprompt wait: no rows for request %ld",
							(long) request_id)));

			SPI_finish();
			spi_active = false;
			PopActiveSnapshot();
		}
		PG_CATCH();
		{
			if (spi_active)
				SPI_finish();
			PopActiveSnapshot();
			PG_RE_THROW();
		}
		PG_END_TRY();

		if (completed)
			return response;

		if (TimestampDifferenceExceeds(deadline, GetCurrentTimestamp(), 0))
			ereport(ERROR,
				(errcode(ERRCODE_QUERY_CANCELED),
				 errmsg("pgprompt request timed out waiting for completion")));

		ereport(DEBUG1, (errmsg("pgprompt wait: sleeping for %d ms", pgprompt_queue_poll_interval_ms)));

		pg_usleep(pgprompt_queue_poll_interval_ms * 1000L);
	}
}

Datum
pgprompt_llm(PG_FUNCTION_ARGS)
{
	text   *prompt = PG_GETARG_TEXT_PP(0);
	Jsonb  *options = NULL;
	Jsonb  *response = NULL;
	Jsonb  *result = NULL;
	char   *options_cstr = NULL;
	bool	options_allocated = false;
	StringInfoData optbuf;
	int64	request_id;

	if (VARSIZE_ANY_EXHDR(prompt) == 0)
		ereport(ERROR,
				(errcode(ERRCODE_INVALID_PARAMETER_VALUE),
				 errmsg("pgprompt prompt must not be empty")));

	if (PG_NARGS() > 1 && !PG_ARGISNULL(1))
		options = PG_GETARG_JSONB_P(1);
	else
	{
		options = pgprompt_jsonb_from_cstring("{}");
		options_allocated = true;
	}

	initStringInfo(&optbuf);
	JsonbToCString(&optbuf, &options->root, VARSIZE(options));

	if (optbuf.len > 2)
		options_cstr = optbuf.data;
	else
		pfree(optbuf.data);

	request_id = pgprompt_enqueue_request(prompt, options);

	if (!pgprompt_inline_processing)
	{
		while (ActiveSnapshotSet())
			PopActiveSnapshot();

		CommitTransactionCommand();
		StartTransactionCommand();
	}

	if (pgprompt_inline_processing)
	{
		response = pgprompt_call_service(prompt, options);
		pgprompt_complete_request(request_id, response);
		if (response != NULL)
			result = pgprompt_copy_jsonb(response);
	}
	else
		result = pgprompt_wait_for_completion(request_id);

	if (options_cstr != NULL)
	{
		ereport(NOTICE,
				(errmsg("pgprompt: prompt enqueued (options=%s)",
					options_cstr)));
		pfree(options_cstr);
	}
	else
		ereport(NOTICE,
				(errmsg("pgprompt: prompt enqueued (stub)")));

	if (response != NULL)
		pfree(response);

	if (result != NULL)
		pfree(result);

	if (PG_NARGS() > 1 && !PG_ARGISNULL(1))
		PG_FREE_IF_COPY(options, 1);
	else if (options_allocated)
		pfree(options);

	PG_RETURN_TEXT_P(cstring_to_text("ok"));
}

Datum
pgprompt_start_workers(PG_FUNCTION_ARGS)
{
	int		count = pgprompt_worker_count;
	int		i;

	if (!superuser())
		ereport(ERROR,
				(errcode(ERRCODE_INSUFFICIENT_PRIVILEGE),
				 errmsg("pgprompt.start_workers requires superuser privileges")));

	if (count <= 0)
		count = 1;

	for (i = 0; i < count; i++)
		pgprompt_register_worker();

	PG_RETURN_VOID();
}
