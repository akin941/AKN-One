/*
 * lfapp.h — the RFID/1-Wire app's private interface between its screens (app_lf.c) and its
 * worker (lf_work.c): a tag read, a 1-Wire scan and the card save, one at a time.
 * TASKS.md STARK-1106.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lf_session.h"
#include "stark_err.h"
#include "stark_event.h"

#define LFAPP_NOTE_DONE 320 /* STARK_APP_REQ_NOTIFY arg: the worker finished its job */
#define LFAPP_DEVS_MAX  8u
#define LFAPP_READ_MS   3000u

typedef enum { LFAPP_JOB_READ, LFAPP_JOB_SCAN, LFAPP_JOB_SAVE } lfapp_job_t;

typedef struct {
    lfapp_job_t job;
    stark_err_t err;
    /* JOB_SAVE */
    bool mismatch;
    char name[16];
    size_t bytes;
    uint32_t hash;
} lfapp_done_t;

/* The last read and scan, kept by the worker for the screens and the save (UI task reads them
 * only after the job's notification). */
const lf_tag_t *lfapp_tag(void);
const lf_ow_dev_t *lfapp_devs(size_t *n, bool *scanned);

bool lfapp_busy(void);
stark_err_t lfapp_start(lfapp_job_t job);
bool lfapp_event(const stark_event_t *e, lfapp_done_t *out);
void lfapp_reset(void);
