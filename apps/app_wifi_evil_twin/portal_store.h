/*
 * portal_store.h — bounded capture queue and storage writer for the Wi-Fi
 * Evil Twin app (TASKS.md AKN-0008, ADR-0059). Captures arrive from the HTTP
 * server task via portal_store_enqueue() (single producer), are drained by
 * the app worker through the app's akn_storage API and written one per file
 * as captures/portal_NNNN.txt with an honest single-line record. The queue is
 * a single-producer/single-consumer ring using C11 atomics (no spinlock: the
 * HTTP task never waits on the worker), bounded to PORTAL_STORE_QUEUE_LEN
 * captures; a full queue drops the newest capture and counts it.
 *
 * Reader tasks (UI) only inspect the atomic counters. Storage exported over
 * USB reports AKN_ERR_BUSY, an unmounted card reports AKN_ERR_STATE and no
 * path crashes or retries forever.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "portal_core.h"

#define PORTAL_STORE_QUEUE_LEN 8u
#define PORTAL_STORE_NAME_MAX  20u /* "portal_9999.txt" is 15 + NUL headroom */

typedef struct {
    uint32_t received; /* captures handed to the store (incl. dropped/failed) */
    uint32_t saved;    /* files written and closed successfully */
    uint32_t failed;   /* captures that could not be written */
    uint32_t dropped;  /* captures refused because the queue was full */
    uint32_t pending;  /* queued captures not yet popped */
    akn_err_t last_err; /* last write error (AKN_OK until a failure) */
} portal_store_stats_t;

/* Scan a captures/ filename for the highest portal_NNNN.txt index. */
void portal_store_name_scan(const char *name, uint32_t *highest);

/* Next name after highest: portal_0001.txt .. portal_9999.txt. AKN_ERR_NO_SPACE
 * when highest >= 9999, AKN_ERR_INVALID_ARG for NULL/short buffer. */
akn_err_t portal_store_name_next(uint32_t highest, char *out, size_t cap);

/* Clear the queue and counters. Only call when no producer or worker runs
 * (app_on_start). */
void portal_store_reset(void);

/* Producer side (HTTP task): queue one capture. Counts received; returns
 * false and counts dropped when the bounded queue is full. Never blocks. */
bool portal_store_enqueue(const portal_capture_t *capture);

/* True while queued captures wait for the writer. */
bool portal_store_has_pending(void);

/* True while the worker function is running. */
bool portal_store_worker_active(void);

/* Snapshot of the counters and last error. */
void portal_store_stats(portal_store_stats_t *out);

/* Worker entry point (akn_app_worker_start): drains queued captures until
 * empty or akn_app_worker_should_stop(), writing each as
 * captures/portal_NNNN.txt. Logs file names and error labels only, never the
 * captured values. */
void portal_store_worker(void *ctx);
