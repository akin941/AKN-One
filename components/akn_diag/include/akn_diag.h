/*
 * akn_diag.h — L3, diagnostics v1 (TASKS.md AKN-0109, ARCHITECTURE.md
 * §6.9): heap, task stack high-water marks, FPS, frame overruns and event
 * drops, measured in one place, logged, and shown by the Diagnostics app.
 * Local only — nothing leaves the device. The self-test (AKN-0707) is at the end.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

/* The UI's counters, which L3 cannot read itself (akn_ui/akn_app are
 * L4): main injects a source that fills them (akn_diag_init()). */
typedef struct {
    uint32_t frames;
    uint32_t overruns;
    uint32_t render_errors;
    uint32_t join_timeouts;
} akn_diag_ui_t;

typedef void (*akn_diag_ui_fn)(akn_diag_ui_t *out);

typedef struct {
    uint32_t heap_free;    /* free internal heap, bytes */
    uint32_t heap_min;     /* minimum ever free (the allocator tracks it) */
    uint32_t heap_largest; /* largest free block */
    uint32_t fps_x10;      /* frames per second x 10, over the last sampling window */
    akn_diag_ui_t ui;
    uint32_t ev_published;
    uint32_t ev_dropped;
    uint32_t ev_max_depth;
    uint32_t uptime_s;
    /* System monitor (TASKS.md AKN-0018): CPU load over the last 1 s sample
     * window and the memory, flash, task and log bounds shown on screen. */
    uint32_t cpu_load_pct;   /* 0..100 all-core load (100 - idle share) */
    uint32_t ram_total;      /* internal 8-bit-capable heap total, bytes */
    uint32_t psram_free;     /* free external RAM, bytes (0 without PSRAM) */
    uint32_t psram_total;    /* external RAM total, bytes */
    uint32_t flash_total;    /* SPI flash chip size, bytes */
    uint32_t flash_app_used; /* running app image length, bytes */
    uint32_t flash_app_slot; /* running app partition size, bytes */
    uint32_t task_count;
    uint32_t log_lines;      /* complete log-capture lines held now */
    uint32_t log_bytes;      /* bytes held in the capture ring */
    uint32_t log_cap;        /* capture ring capacity, bytes (0: capture off) */
    char version[32];        /* firmware version string (AKN_FIRMWARE_VERSION) */
} akn_diag_snapshot_t;

typedef struct {
    char name[16];
    uint32_t stack_free; /* high-water mark: the least free stack seen, bytes */
} akn_diag_task_t;

/* AKN_EVT_SYSTEM system.id published after every sample (once a second);
 * the Diagnostics app refreshes on it. */
#define AKN_SYS_DIAG_SAMPLE 1u

/*
 * Takes a silent first sample (the snapshot is valid at once), then starts
 * the 1 s sampler (an esp_timer). Each timer sample computes FPS from the
 * frame counter, refreshes the snapshot and publishes AKN_SYS_DIAG_SAMPLE;
 * the first one and then one every CONFIG_AKN_DIAG_LOG_PERIOD_S (10; 0 =
 * never) also log the line
 *     diag: heap=<n> min=<n> fps=<n.n> drops=<n> overruns=<n>
 * ui_source may be NULL (UI counters stay 0). Needs akn_event_init().
 * AKN_ERR_STATE if already started.
 */
akn_err_t akn_diag_init(akn_diag_ui_fn ui_source);

/* The latest sample (any task). AKN_ERR_INVALID_ARG for NULL,
 * AKN_ERR_STATE before init. */
akn_err_t akn_diag_snapshot(akn_diag_snapshot_t *out);

/*
 * Log one memory picture at a named point (ADR-0031):
 *     diag: mem <when> int=<n> int_min=<n> int_big=<n> dma=<n> dma_big=<n> psram=<n>
 * int* are internal 8-bit-capable RAM (free, all-time minimum, largest block) — the
 * figures the 200 kB floor is about; dma* are DMA-capable RAM; psram is free
 * external RAM (0 on a build without it). PSRAM never counts toward the floor.
 * Safe from any task; `when` is a short token such as "boot" or "wifi-scan".
 */
void akn_diag_log_memory(const char *when);

/* Name and stack high-water mark of up to max tasks; returns how many
 * were written. */
size_t akn_diag_tasks(akn_diag_task_t *out, size_t max);

/* ---- self-test (TASKS.md AKN-0707, ADR-0023 §8) ------------------------
 *
 * A check table registered by the composition root (main/selftest_checks.c, so akn_diag needs no
 * new edge), a runner that bounds and records each check, and a result table the Self-Test app
 * reads. An operator-attested result is never ST_PASS: the device cannot see or hear itself.
 * Everything stays on the device (SECURITY_SCOPE §2). */
typedef enum {
    ST_NOT_RUN,
    ST_PASS,
    ST_FAIL,
    ST_SKIP,
    ST_ATTESTED,
} akn_selftest_result_t;

#define AKN_SELFTEST_MAX      12u /* checks in a table */
#define AKN_SELFTEST_EVIDENCE 48u /* characters of evidence, a line, no control characters */

/*
 * One check. `run` writes at most cap - 1 characters of evidence (a one-line string) and returns
 * ST_PASS, ST_FAIL or ST_SKIP; anything else is a failure ("bad result"). It runs on the caller
 * (the app worker) and must be bounded and free of side effects. A NULL `run` is an interactive
 * check: the app observes it and records the result with akn_selftest_report(). `attested`
 * marks what only the operator can judge.
 */
typedef struct {
    const char *name; /* "RAM", "Flash", ... shown and logged (lower-cased) */
    bool attested;
    akn_selftest_result_t (*run)(char *evidence, size_t cap);
} akn_selftest_check_t;

typedef struct {
    const char *name;
    bool attested;
    akn_selftest_result_t result;
    char evidence[AKN_SELFTEST_EVIDENCE + 1u];
    uint32_t ms; /* how long the check took (0 for a reported result) */
} akn_selftest_row_t;

/* AKN_EVT_SYSTEM system.id; arg is AKN_SELFTEST_EVT_STEP after every recorded result and
 * AKN_SELFTEST_EVT_DONE once no row is left at ST_NOT_RUN. */
#define AKN_SYS_SELFTEST      9u
#define AKN_SELFTEST_EVT_STEP 1
#define AKN_SELFTEST_EVT_DONE 2

/* One registration, at most AKN_SELFTEST_MAX checks; the table must outlive the firmware.
 * AKN_ERR_INVALID_ARG (NULL, 0, too many, a NULL name), AKN_ERR_STATE (twice, or before
 * akn_diag_init()). */
akn_err_t akn_selftest_register(const akn_selftest_check_t *table, size_t n);

/* Runs one check on the caller and records it (as akn_selftest_report()). A check
 * that takes longer than 10 s is recorded ST_FAIL "timeout". AKN_ERR_INVALID_ARG for an index
 * past the table, AKN_ERR_NOT_SUPPORTED for an interactive check, AKN_ERR_STATE before
 * registration. */
akn_err_t akn_selftest_run(size_t index);

/* Records a result the app observed; evidence is truncated to 48 characters and stripped of control
 * characters. ST_NOT_RUN clears a row, silently (no log line, no event). An index past the table is
 * ignored. The log line is `selftest: <name> <result> <evidence>` and, once no row is left at
 * ST_NOT_RUN, `selftest: summary 7 pass  3 attested  0 fail  0 skip`. */
void akn_selftest_report(size_t index, akn_selftest_result_t r, const char *evidence);

/* Copies up to max rows and returns how many checks are registered. */
size_t akn_selftest_results(akn_selftest_row_t *out, size_t max);

/*
 * The report export, installed by the composition root (main/selftest_export.c: the root alone
 * knows the module table, the board and the card). Writes `logs/report_NNNN.txt` (at most 16 kB,
 * whole or not at all, read back and compared before it is reported good), copies the file name
 * into `name` and the size into `*bytes`. AKN_ERR_STATE when no exporter is installed or no card
 * is mounted, any storage error otherwise (no file is left behind). Runs on the caller (a worker:
 * it blocks on the card).
 */
typedef akn_err_t (*akn_selftest_export_fn)(char *name, size_t cap, size_t *bytes);
void akn_selftest_set_export(akn_selftest_export_fn fn);
akn_err_t akn_selftest_export(char *name, size_t cap, size_t *bytes);
