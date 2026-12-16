/*
 * hidapp.h — the USB HID app's private interface between its screens (app_hid.c) and its worker
 * (hid_work.c): listing the card's scripts, loading one, arming and disarming the keyboard, the
 * run, and saving its record — one job at a time. TASKS.md STARK-1206.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "stark_err.h"
#include "stark_event.h"
#include "stark_hid.h"

#define HIDAPP_NOTE_DONE   330 /* STARK_APP_REQ_NOTIFY arg: the worker finished its job */
#define HIDAPP_SCRIPTS_MAX 16u
#define HIDAPP_NAME_MAX    33u /* a storage name (<= 32) and its NUL */

typedef enum {
    HIDAPP_JOB_LIST,
    HIDAPP_JOB_LOAD,
    HIDAPP_JOB_ARM,
    HIDAPP_JOB_DISARM,
    HIDAPP_JOB_RUN,
    HIDAPP_JOB_SAVE,
} hidapp_job_t;

typedef struct {
    hidapp_job_t job;
    stark_err_t err;
    /* JOB_SAVE */
    bool mismatch;
    char name[16];
    size_t bytes;
    uint32_t hash;
} hidapp_done_t;

/* The scripts found by the last JOB_LIST, sorted by name: how many, and the i-th's name. */
size_t hidapp_script_count(void);
const char *hidapp_script_name(size_t i);
/* Picks the script JOB_LOAD reads. */
void hidapp_select(size_t index);

/* The loaded script's name (NULL before a load), its examination, and the last run's outcome
 * (NULL before a run). Read by the UI task only after a job's notification. */
const char *hidapp_loaded(void);
const stark_hid_info_t *hidapp_info(void);
const hid_outcome_t *hidapp_outcome(void);

/* The user's abort key during JOB_RUN (UI task). */
void hidapp_abort(void);

bool hidapp_busy(void);
hidapp_job_t hidapp_job(void);
stark_err_t hidapp_start(hidapp_job_t job);
bool hidapp_event(const stark_event_t *e, hidapp_done_t *out);
void hidapp_reset(void);
