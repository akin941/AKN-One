/*
 * irapp.h — private to the IR app (TASKS.md AKN-0015).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "ir_profile.h"
#include "ir_raw.h"
#include "ir_types.h"
#include "akn_event.h"
#include "ui_menu.h"

#define IRAPP_RECENT     6  /* captures shown, newest first */
#define IRAPP_BROWSE_MAX 16 /* saved files listed */

/* The worker's buffers, shared by profile operations (ir_save.c/ir_browse.c).
 * NOTE: akn_app runs one worker at a time; every job that owns these sets
 * irbrowse_busy() until its notification arrives. */
typedef struct {
    ir_signal_t signal;         /* save: the capture; browse: the file loaded */
    char text[IR_RAW_TEXT_MAX]; /* the `.ir` text written or read */
} irapp_work_t;
extern irapp_work_t irapp_work;

/* Saves s as the next captures/ir_NNNN.ir on the app worker (ir_save.c).
 * Logs `irapp: saved <name>`, `irapp: save failed: <err>` or
 * `irapp: save refused: <why>`. */
void irapp_save(const ir_signal_t *s);

/* On the worker: reads and parses captures/<name> (ir_save.c). */
akn_err_t irapp_load(const char *name, ir_signal_t *out);

/* "NEC 00/12", "RC5 05/35", "NEC repeat", "unknown (raw)" (ir_view.c). */
void irapp_describe(const ir_signal_t *s, char *label, size_t len);

/* ---- Receive / learn view (ir_view.c, AKN-0015) ---- */
void irview_reset(void);                           /* app start: no captures */
const ui_menu_item_t *irview_items(size_t *count); /* rows, rebuilt */
const char *irview_value(size_t index);            /* learn state / "38k n67" */
void irview_activate(size_t index);                /* learn / save / browse / detail */
void irview_drain(void);                           /* take new captures */
void irview_learn_start(void);                     /* listen (timeout armed) */
void irview_learn_cancel(void);                    /* stop listening now */
void irview_tick(void);                            /* learn timeout check */
void irview_stop(void);                            /* app leaving: RX off */

/* ---- Capture detail (ir_detail.c, AKN-0015) ---- */
void irdetail_open(const ir_signal_t *s);
const ui_menu_item_t *irdetail_items(size_t *count);
const char *irdetail_value(size_t index);
void irdetail_activate(size_t index);

/* ---- Profile manager / browse (ir_browse.c, AKN-0015) ---- */
typedef struct {
    char name[IR_PROFILE_NAME_MAX + 1];
    char what[24]; /* irapp_describe() of the parsed file, or "(invalid)" */
    bool valid;
} irbrowse_entry_t;

/* Lists captures/ *.ir on the worker; irapp_show_browse() follows. */
void irbrowse_open(void);
const irbrowse_entry_t *irbrowse_entries(size_t *count);
/* The browse menu (status row first, then the files). */
const ui_menu_item_t *irbrowse_items(size_t *count);
const char *irbrowse_value(size_t index);
/* A list/load/operation is running on the worker (it owns irapp_work). */
bool irbrowse_busy(void);
/* The app stopped (its worker joined): forget the list and any pending job. */
void irbrowse_stop(void);
/* The card went away: the list empties (no file can be read any more). */
void irbrowse_forget(void);
/* OK on a list entry: select it and open its action screen. */
void irbrowse_activate(size_t index);
/* The selected file's actions: Send / Stop TX / Rename / Delete (MODE_FILE). */
const ui_menu_item_t *irbrowse_file_items(size_t *count);
const char *irbrowse_file_value(size_t index);
void irbrowse_file_activate(size_t index);
const irbrowse_entry_t *irbrowse_selected(void);
/* Status text shown on the profile screens (idle/sent/failed/no card/...). */
const char *irbrowse_status(void);
void irbrowse_set_status(const char *text);

/* Profile operations. Validation/state refusal is logged at once; the file
 * operation runs on the app worker and logs `irapp: saved|renamed|deleted`
 * or `irapp: <op> failed: <why>`. */
void irbrowse_save_as(const ir_signal_t *s, const char *base);
void irbrowse_rename(const char *from, const char *base);
void irbrowse_delete(const char *name);
void irbrowse_list_files(void); /* WORKER ONLY: fills s_list from captures/ */

/* Worker notifications; true when consumed. */
bool irbrowse_event(const akn_event_t *e);

/* ---- Name editor (ir_edit.c, AKN-0015) ---- */
void irapp_edit_save_as(const ir_signal_t *s); /* prompt, then irbrowse_save_as */
void irapp_rename_prompt(const char *name);    /* prompt, then irbrowse_rename */
void irapp_edit_cancel(void);                  /* app stop: drop any prompt */

/* ---- Transmit (ir_send.c, AKN-0306/0015) ---- */
/* Gate-checks the signal, logs and shows the confirmation; OK sends. */
void irsend_confirm(const char *name); /* uses irapp_work.signal */
void irsend_confirm_signal(const char *name, const ir_signal_t *s);
bool irsend_event(const akn_event_t *e); /* logs result; true when consumed */
void irsend_stop_tx(void);               /* the user's stop path while sending */
void irsend_stop(void);                  /* app leaving */
bool irsend_busy(void);
const char *irsend_status(void);

/* ---- Target tick source (ir_tick.c; host port supplies no-op stubs) ---- */
akn_err_t irapp_tick_start(void);
void irapp_tick_stop(void);

/* ---- Screen switching (app_ir.c) ---- */
void irapp_show_view(void);
void irapp_show_browse(void);
void irapp_show_file(void);
void irapp_show_detail(void);
void irapp_refresh(void);
