/*
 * akn_app.h — L4, apps as independent modules: descriptor, explicit
 * static registry, lifecycle and the launcher (ARCHITECTURE.md §6.8,
 * ADR-0009, TASKS.md AKN-0019).
 *
 * caps_required (AKN-0502, ADR-0021): the akn_caps.h bits an app needs.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "akn_ui.h"

typedef struct {
    const char *id;                         /* "about", "i2c_scan" — stable, used in settings */
    const char *title;                      /* menu label */
    const char *category;                   /* "System", "Lab", "Radio" — menu grouping */
    akn_err_t (*on_start)(void **state);  /* optional; a failure is logged, never fatal */
    void (*on_stop)(void *state);           /* optional */
    akn_screen_t *(*screen)(void *state); /* the app's one screen */
    const uint8_t *icon;    /* optional launcher icon: 16x16 1bpp (ui_menu.h), NULL for none */
    uint32_t caps_required; /* akn_caps.h bits; 0: no requirement (AKN-0502) */
} akn_app_t;

/*
 * Takes the registry — the explicit static array the composition root
 * defines (main/app_registry.c, ADR-0009/ADR-0016); it must outlive the
 * firmware — logs it (`app: registry n=<N> <id>,<id>,…`, registry order),
 * builds the two-level launcher (AKN-0026) — the root category menu "AKN ONE"
 * in the fixed V1 order (WiFi, Bluetooth, NFC/RFID, Infrared, Network, System,
 * Tools, Developer; unknown categories after, in registry order) with an
 * available-app count per row; OK opens a category's app list in priority
 * order (unknown ids after known by title, icons included; AKN-0107, AKN-0020)
 * — and pushes it. Empty categories are hidden, unavailable apps dimmed. Call
 * after akn_ui_init().
 * AKN_ERR_STATE if already initialised; AKN_ERR_INVALID_ARG for a NULL array with n > 0 or
 * an entry (or its id) that is NULL.
 */
akn_err_t akn_app_init(const akn_app_t *const *apps, size_t n);

/* The registered app with this id, or NULL. */
const akn_app_t *akn_app_find(const char *id);

/* Copies up to max apps, in launcher order (category order, priority within
 * each), to out; returns how many exist. */
size_t akn_app_list(const akn_app_t **out, size_t max);

/*
 * on_start, then pushes the app's screen and logs `app: start <id>`. BACK on
 * that screen pops it (akn_ui), which calls on_stop and logs
 * `app: stop <id>`. A failing on_start, or a NULL screen, is logged
 * (`app: start <id> failed: <err>`) and the launcher stays — never a panic.
 * AKN_ERR_NOT_FOUND for an unknown id, AKN_ERR_BUSY while an app runs,
 * AKN_ERR_NOT_SUPPORTED (`app: <id> needs caps 0x…`) while its capabilities
 * are missing. One app at a time, one screen per app.
 */
akn_err_t akn_app_launch(const char *id);

/*
 * The effective capabilities, from the composition root (AKN-0502). UI task.
 * A running app is not closed by a loss: it handles its own hardware going
 * away, and the launcher is right when it returns.
 */
void akn_app_set_caps(uint32_t caps);

/* Whether this app's caps_required are all present now. */
bool akn_app_available(const akn_app_t *app);

/* Pops the running app's screen (-> on_stop); nothing if none runs. */
void akn_app_stop_current(void);

/* ---- worker, join contract, fault containment (AKN-0108) ------------- */

/* app.id values of AKN_EVT_APP_REQUEST events. */
#define AKN_APP_REQ_NOTIFY 1u /* worker -> its app; arg is app-defined */
#define AKN_APP_REQ_FAIL   2u /* akn_app_fail(); arg is the launch generation */

typedef void (*akn_app_worker_fn)(void *ctx);

/*
 * Starts the running app's one background worker: a FreeRTOS task in a
 * static slot (CONFIG_AKN_APP_WORKER_STACK bytes, priority
 * CONFIG_AKN_APP_WORKER_PRIO — below the UI task — pinned to core 0), no
 * allocation. It talks to its app through the bus (AKN_APP_REQ_NOTIFY) and
 * polls akn_app_worker_should_stop(). Stopping the app — BACK, long-BACK
 * or a fault — joins it BEFORE on_stop: the manager sets the stop flag and
 * waits up to CONFIG_AKN_APP_WORKER_JOIN_MS for fn to return (`app: worker
 * <id> joined`); past that the task is deleted anyway (`app: worker <id>
 * join timeout`, counted), and on_stop still runs. UI task only.
 * AKN_ERR_STATE without a running app, AKN_ERR_BUSY while its worker
 * runs (a worker that has returned is reaped here, so an app may run
 * several in turn — AKN-0203), AKN_ERR_INVALID_ARG for a NULL fn.
 */
/* AKN_EVT_SYSTEM system.id (ARCHITECTURE §6.3) the app worker publishes (AKN-1303, ADR-0038):
 * arg 1 when a worker starts, arg 0 when it returns or is deleted at a join timeout. Every start
 * is followed by exactly one end, so a listener may count them (the power service's hold). */
#define AKN_SYS_APP_WORKER 12u

akn_err_t akn_app_worker_start(akn_app_worker_fn fn, void *ctx);

/* For the worker: true once its app is stopping — return promptly. */
bool akn_app_worker_should_stop(void);

/* Workers deleted after ignoring the stop request, since boot (for
 * akn_diag, AKN-0109). Any task. */
uint32_t akn_app_worker_join_timeouts(void);

/*
 * Reports that the running app cannot go on (callable from the UI task or
 * its worker). The manager, on the UI task, logs `app: fault <id>: <err>`,
 * unwinds to the launcher (akn_ui_pop_to_root(): worker joined, on_stop,
 * `app: stop <id>`) and shows an "App stopped" alert — never a panic. A
 * report that arrives after that app has already stopped is ignored.
 * Containment covers reported errors, not memory corruption: a CPU
 * exception is still a reboot.
 */
void akn_app_fail(akn_err_t err);
