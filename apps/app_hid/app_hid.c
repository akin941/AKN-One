/*
 * app_hid.c — the USB HID app (TASKS.md STARK-1206, ADR-0036, SECURITY_SCOPE §4.8). Types the
 * user's own `stark-hid v1` scripts from /stark/scripts on the card into a computer the user owns,
 * as a USB keyboard on the native USB port. Nothing types unless the user:
 *   1. picks a script ("Script": the policy examines it; "Details" shows the verdict);
 *   2. arms the keyboard ("Arm": the USB stack comes up, never earlier, never at boot);
 *   3. connects a computer, which mounts the device ("ready");
 *   4. confirms the run ("Run": the dialog names the script, its counts, the time and the
 *      layout, and says "Only on a computer you own").
 * While it types, a full screen shows the progress and the status LED is on; any key aborts.
 * Every end disarms the keyboard. "Save record" writes what ran, not what was typed, to
 * logs/hid_NNNN.txt. No capability gate (ADR-0036 §3): the USB port is onboard.
 *
 * The console carries counts, durations, hashes and outcomes only (ADR-0036 §6). The script
 * list's rows are numbered ("Script 3"), so even the file names stay off the console.
 */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "gfx_font.h"
#include "hidapp.h"
#include "stark_app.h"
#include "stark_diag.h"
#include "stark_event.h"
#include "stark_input.h"
#include "stark_log.h"
#include "stark_storage.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "ui_dialog.h"
#include "ui_menu.h"

#define TICK_MS  200 /* host state and progress refresh */
#define LINE_DY  20
#define TEXT_MAX 48

enum { ROW_SCRIPT = 0, ROW_DETAILS, ROW_ARM, ROW_RUN, ROW_SAVE, ROW_COUNT };

static const ui_menu_item_t k_items[ROW_COUNT] = {
    {.label = "Script"}, {.label = "Details"},     {.label = "Arm"},
    {.label = "Run"},    {.label = "Save record"},
};

static ui_menu_t s_menu;
static bool (*s_menu_event)(stark_screen_t *self, const stark_event_t *e);
static hid_ses_state_t s_state;
/* NOTE: a static FreeRTOS timer, created once and never deleted: opening the app allocates
 * nothing on the heap, so the medium's transient stays the image's only post-boot low
 * (ADR-0035 addendum's limitation). */
static TimerHandle_t s_timer;
static StaticTimer_t s_timer_mem;

static ui_menu_t s_list;
static bool (*s_list_event)(stark_screen_t *self, const stark_event_t *e);
static EXT_RAM_BSS_ATTR ui_menu_item_t s_list_items[HIDAPP_SCRIPTS_MAX];
static EXT_RAM_BSS_ATTR char s_list_label[HIDAPP_SCRIPTS_MAX][12]; /* "Script 16" */

static stark_screen_t s_run_screen;
static char s_run_line[TEXT_MAX];

static void alert(const char *title, const char *text)
{
    (void)stark_ui_dialog_alert(title, text, NULL, NULL);
}

static void repaint(void)
{
    stark_ui_invalidate(&s_menu.screen, stark_ui_content_rect());
}

static const char *state_str(void)
{
    if (hidapp_busy() && hidapp_job() == HIDAPP_JOB_ARM) {
        return "arming";
    }
    switch (s_state) {
        case HID_SES_ARMED:
            return "waiting";
        case HID_SES_READY:
            return "ready";
        case HID_SES_RUNNING:
            return "typing";
        case HID_SES_IDLE:
        default:
            return "off";
    }
}

static const char *value_of(size_t index, void *ctx)
{
    (void)ctx;
    switch (index) {
        case ROW_SCRIPT:
            return hidapp_loaded() != NULL ? hidapp_loaded() : "-";
        case ROW_DETAILS:
            if (hidapp_loaded() == NULL) {
                return "-";
            }
            return hidapp_info()->verdict == HID_POLICY_OK ? "ok" : "refused";
        case ROW_ARM:
            return state_str();
        case ROW_SAVE:
            return (hidapp_busy() && hidapp_job() == HIDAPP_JOB_SAVE) ? "saving" : "";
        default:
            return "";
    }
}

static bool start(hidapp_job_t job, const char *what)
{
    if (hidapp_busy()) {
        STARK_LOGI("hidapp", "%s refused (busy)", what);
        return false;
    }
    /* NOTE: logged before the worker exists, so the worker's own lines never race it. */
    STARK_LOGI("hidapp", "%s start", what);
    stark_err_t err = hidapp_start(job);
    if (err != STARK_OK) {
        STARK_LOGW("hidapp", "%s not started: %s", what, stark_err_str(err));
        alert("Not started", stark_err_str(err));
        return false;
    }
    repaint();
    return true;
}

static bool card_ready(const char *what)
{
    stark_storage_state_t st = stark_storage_state();
    if (st != STARK_STORAGE_MOUNTED) {
        STARK_LOGI("hidapp", "%s refused (%s)", what, stark_storage_state_str(st));
        alert("No card", "Insert the card with your scripts.");
        return false;
    }
    return true;
}

/* ---- the running screen --------------------------------------------------------------------- */

static void run_render(stark_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = stark_ui_content_rect();
    gfx_fill(s, s->clip, STARK_THEME_BG);
    int16_t x = STARK_THEME_TEXT_X;
    int16_t y = (int16_t)(c.y + 8);
    (void)gfx_text(s, &gfx_font_mono16, x, y, "Typing into the computer", STARK_THEME_ACTIVE,
                   STARK_THEME_BG, true);
    const char *name = hidapp_loaded() != NULL ? hidapp_loaded() : "";
    /* NOTE: a 32-character name is 29 cells too many for a 240-px panel in the 8x16 font; in the
     * 6x10 one it fits whole (STARK-1602). */
    const gfx_font_t *font =
        gfx_text_width(&gfx_font_mono16, name) <= c.w - 2 * x ? &gfx_font_mono16 : &gfx_font_mono10;
    (void)gfx_text(s, font, x, (int16_t)(y + LINE_DY), name, STARK_THEME_FG, STARK_THEME_BG, true);
    uint16_t line = 0u;
    uint32_t keys = 0u;
    stark_hid_progress(&line, &keys);
    (void)snprintf(s_run_line, sizeof s_run_line, "line %u  keys %lu/%lu", (unsigned)line,
                   (unsigned long)keys, (unsigned long)hidapp_info()->keys);
    (void)gfx_text(s, &gfx_font_mono16, x, (int16_t)(y + 2 * LINE_DY), s_run_line, STARK_THEME_FG,
                   STARK_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono16, x, (int16_t)(y + 4 * LINE_DY), "Any key aborts",
                   STARK_THEME_ERROR, STARK_THEME_BG, true);
}

static bool handle_done(const stark_event_t *e);

static bool run_event(stark_screen_t *self, const stark_event_t *e)
{
    if (handle_done(e)) {
        return true;
    }
    if (e->type == STARK_EVT_KEY) {
        if (e->key.action == STARK_KEY_PRESS && hidapp_busy()) {
            STARK_LOGI("hidapp", "abort key");
            hidapp_abort();
        }
        return true; /* every key is the abort key here: none leaves the screen */
    }
    if (e->type == STARK_EVT_TICK) {
        stark_ui_invalidate(self, stark_ui_content_rect());
        return true;
    }
    return false;
}

/* ---- the jobs' ends ------------------------------------------------------------------------- */

static void load_done(const hidapp_done_t *d)
{
    stark_diag_log_memory("hid-load");
    const stark_hid_info_t *in = hidapp_info();
    char msg[96];
    if (d->err != STARK_OK) {
        STARK_LOGI("hidapp", "load failed (%s)", stark_err_str(d->err));
        alert("Not loaded", stark_err_str(d->err));
        return;
    }
    STARK_LOGI("hidapp", "loaded (%s)", hid_policy_str(in->verdict));
    if (in->verdict == HID_POLICY_OK) {
        (void)snprintf(msg, sizeof msg, "%lu lines, %lu keys, about %lu s, US layout.",
                       (unsigned long)in->lines, (unsigned long)in->keys,
                       (unsigned long)((in->est_ms + 999u) / 1000u));
        alert("Script ready", msg);
    } else if (in->verdict == HID_POLICY_INVALID) {
        (void)snprintf(msg, sizeof msg, "Line %u: %s.", (unsigned)in->err_line,
                       hid_parse_err_str(in->parse_err));
        alert("Refused", msg);
    } else {
        (void)snprintf(msg, sizeof msg, "Over the %s limit.", hid_policy_str(in->verdict));
        alert("Refused", msg);
    }
}

static void list_activate(size_t index, void *ctx)
{
    (void)ctx;
    STARK_LOGI("hidapp", "pick script %u", (unsigned)(index + 1u));
    hidapp_select(index);
    (void)stark_ui_pop();
    (void)start(HIDAPP_JOB_LOAD, "load");
}

static const char *list_value(size_t index, void *ctx)
{
    (void)ctx;
    return hidapp_script_name(index);
}

static bool list_event(stark_screen_t *self, const stark_event_t *e)
{
    if (handle_done(e)) {
        return true;
    }
    return s_list_event(self, e);
}

static void list_done(const hidapp_done_t *d)
{
    size_t n = hidapp_script_count();
    STARK_LOGI("hidapp", "list n=%u (%s)", (unsigned)n, stark_err_str(d->err));
    if (d->err != STARK_OK) {
        alert("No scripts", stark_err_str(d->err));
        return;
    }
    if (n == 0u) {
        alert("No scripts", "Put stark-hid v1 scripts in /stark/scripts.");
        return;
    }
    for (size_t i = 0u; i < n; i++) {
        (void)snprintf(s_list_label[i], sizeof s_list_label[i], "Script %u", (unsigned)(i + 1u));
        s_list_items[i] = (ui_menu_item_t){.label = s_list_label[i]};
    }
    ui_menu_init(&s_list, "Scripts", s_list_items, n, list_activate, NULL);
    s_list.value = list_value;
    s_list_event = s_list.screen.on_event;
    s_list.screen.on_event = list_event;
    (void)stark_ui_push(&s_list.screen);
}

static void arm_done(const hidapp_done_t *d)
{
    stark_diag_log_memory("hid-arm");
    s_state = stark_hid_state();
    STARK_LOGI("hidapp", "arm (%s)", stark_err_str(d->err));
    if (d->err != STARK_OK) {
        alert("USB not available", "The USB keyboard did not come up.");
    }
}

static void run_done(const hidapp_done_t *d)
{
    stark_diag_log_memory("hid-run");
    s_state = stark_hid_state();
    (void)stark_ui_pop(); /* the running screen */
    const hid_outcome_t *o = hidapp_outcome();
    if (d->err != STARK_OK || o == NULL) {
        STARK_LOGI("hidapp", "run refused (%s)", stark_err_str(d->err));
        alert("Not run", stark_err_str(d->err));
        return;
    }
    char msg[64];
    STARK_LOGI("hidapp", "run end=%s keys=%lu", hid_end_str(o->end), (unsigned long)o->keys);
    if (o->end == HID_END_DONE) {
        (void)snprintf(msg, sizeof msg, "%lu keys in %lu ms. Disarmed.", (unsigned long)o->keys,
                       (unsigned long)o->ms);
        alert("Done", msg);
    } else {
        (void)snprintf(msg, sizeof msg, "Stopped at line %u (%s). Keys released, disarmed.",
                       (unsigned)o->line, hid_end_str(o->end));
        alert("Aborted", msg);
    }
}

static void save_done(const hidapp_done_t *d)
{
    char msg[48];
    stark_diag_log_memory("hid-save");
    if (d->err == STARK_OK) {
        STARK_LOGI("hidapp", "saved %s %lu B hash 0x%08lx read back match", d->name,
                   (unsigned long)d->bytes, (unsigned long)d->hash);
        (void)snprintf(msg, sizeof msg, "logs/%s", d->name);
        alert("Saved", msg);
    } else if (d->mismatch) {
        STARK_LOGW("hidapp", "read-back mismatch %s", d->name);
        alert("Save failed", "The card did not read back what was written.");
    } else {
        STARK_LOGW("hidapp", "save failed: %s", stark_err_str(d->err));
        alert("Save failed", stark_err_str(d->err));
    }
}

static bool handle_done(const stark_event_t *e)
{
    hidapp_done_t d;
    if (!hidapp_event(e, &d)) {
        return false;
    }
    switch (d.job) {
        case HIDAPP_JOB_LIST:
            list_done(&d);
            break;
        case HIDAPP_JOB_LOAD:
            load_done(&d);
            break;
        case HIDAPP_JOB_ARM:
            arm_done(&d);
            break;
        case HIDAPP_JOB_DISARM:
            s_state = stark_hid_state();
            STARK_LOGI("hidapp", "disarm");
            break;
        case HIDAPP_JOB_RUN:
            run_done(&d);
            break;
        case HIDAPP_JOB_SAVE:
        default:
            save_done(&d);
            break;
    }
    repaint();
    return true;
}

/* ---- home ----------------------------------------------------------------------------------- */

static void pick_script(void)
{
    if (s_state != HID_SES_IDLE) {
        STARK_LOGI("hidapp", "script refused (armed)");
        alert("Armed", "Disarm before choosing another script.");
        return;
    }
    if (card_ready("list")) {
        (void)start(HIDAPP_JOB_LIST, "list");
    }
}

static void show_details(void)
{
    const stark_hid_info_t *in = hidapp_info();
    char msg[96];
    if (hidapp_loaded() == NULL) {
        alert("Details", "Choose a script first.");
        return;
    }
    if (in->verdict == HID_POLICY_OK) {
        (void)snprintf(msg, sizeof msg, "%lu lines, %lu keys, about %lu s, US layout. Hash %08lX.",
                       (unsigned long)in->lines, (unsigned long)in->keys,
                       (unsigned long)((in->est_ms + 999u) / 1000u), (unsigned long)in->hash);
    } else if (in->verdict == HID_POLICY_INVALID) {
        (void)snprintf(msg, sizeof msg, "Refused: line %u, %s.", (unsigned)in->err_line,
                       hid_parse_err_str(in->parse_err));
    } else {
        (void)snprintf(msg, sizeof msg, "Refused: over the %s limit.", hid_policy_str(in->verdict));
    }
    alert("Details", msg);
}

static void toggle_arm(void)
{
    if (s_state == HID_SES_IDLE) {
        if (hidapp_loaded() == NULL || hidapp_info()->verdict != HID_POLICY_OK) {
            STARK_LOGI("hidapp", "arm refused (no script)");
            alert("Arm", "Choose a script the policy accepts first.");
            return;
        }
        (void)start(HIDAPP_JOB_ARM, "arm");
    } else {
        (void)start(HIDAPP_JOB_DISARM, "disarm");
    }
}

static void run_confirmed(stark_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != STARK_DIALOG_OK) {
        STARK_LOGI("hidapp", "run cancelled");
        return;
    }
    stark_err_t err = stark_hid_confirm();
    if (err != STARK_OK) {
        STARK_LOGI("hidapp", "run refused (%s)", stark_err_str(err));
        alert("Not ready", "The computer went away.");
        return;
    }
    if (start(HIDAPP_JOB_RUN, "run")) {
        s_run_screen =
            (stark_screen_t){.name = "USB HID", .on_event = run_event, .on_render = run_render};
        (void)stark_ui_push(&s_run_screen);
    }
}

static void ask_run(void)
{
    if (hidapp_busy()) {
        STARK_LOGI("hidapp", "run refused (busy)");
        return;
    }
    if (s_state != HID_SES_READY) {
        STARK_LOGI("hidapp", "run refused (%s)", state_str());
        alert("Not ready", s_state == HID_SES_IDLE ? "Arm the keyboard first."
                                                   : "Waiting for the computer to connect.");
        return;
    }
    const stark_hid_info_t *in = hidapp_info();
    char msg[160];
    (void)snprintf(msg, sizeof msg,
                   "Type %.32s? %lu lines, %lu keys, about %lu s, US layout. Only on a computer "
                   "you own.",
                   hidapp_loaded(), (unsigned long)in->lines, (unsigned long)in->keys,
                   (unsigned long)((in->est_ms + 999u) / 1000u));
    (void)stark_ui_dialog_confirm("Run script", msg, run_confirmed, NULL);
}

static void save_confirmed(stark_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != STARK_DIALOG_OK) {
        STARK_LOGI("hidapp", "save cancelled");
        return;
    }
    (void)start(HIDAPP_JOB_SAVE, "save");
}

static void ask_save(void)
{
    if (hidapp_outcome() == NULL) {
        STARK_LOGI("hidapp", "save refused (no run)");
        alert("Save record", "Nothing has run yet.");
        return;
    }
    if (hidapp_busy() || !card_ready("save")) {
        return;
    }
    (void)stark_ui_dialog_confirm("Save record", "Write what ran (not what was typed) to logs/?",
                                  save_confirmed, NULL);
}

static void home_activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index == ROW_SCRIPT) {
        pick_script();
    } else if (index == ROW_DETAILS) {
        show_details();
    } else if (index == ROW_ARM) {
        toggle_arm();
    } else if (index == ROW_RUN) {
        ask_run();
    } else if (index == ROW_SAVE) {
        ask_save();
    }
}

static bool hid_event(stark_screen_t *self, const stark_event_t *e)
{
    if (handle_done(e)) {
        return true;
    }
    if (e->type == STARK_EVT_TICK) {
        if (!hidapp_busy()) {
            hid_ses_state_t st = stark_hid_state();
            if (st != s_state) {
                s_state = st;
                repaint();
            }
        }
        return true;
    }
    return s_menu_event(self, e);
}

static void on_tick(TimerHandle_t timer)
{
    (void)timer;
    const stark_event_t tick = {.type = STARK_EVT_TICK};
    (void)stark_event_publish(&tick);
}

static stark_err_t hid_on_start(void **state)
{
    (void)state;
    hidapp_reset();
    s_state = HID_SES_IDLE;
    stark_diag_log_memory("hid-open");
    ui_menu_init(&s_menu, "USB HID", k_items, ROW_COUNT, home_activate, NULL);
    s_menu.value = value_of;
    s_menu_event = s_menu.screen.on_event;
    s_menu.screen.on_event = hid_event;
    if (s_timer == NULL) {
        s_timer = xTimerCreateStatic("hidapp", pdMS_TO_TICKS(TICK_MS), pdTRUE, NULL, on_tick,
                                     &s_timer_mem);
    }
    return (s_timer != NULL && xTimerStart(s_timer, 0) == pdPASS) ? STARK_OK : STARK_ERR_IO;
}

/* The manager has joined the worker before this runs (a run sees the stop and aborts, keys
 * released): whatever is left armed is disarmed here, so the keyboard never outlives the app. */
static void hid_on_stop(void *state)
{
    (void)state;
    if (s_timer != NULL) {
        (void)xTimerStop(s_timer, portMAX_DELAY);
    }
    stark_hid_disarm();
    hidapp_reset();
    stark_diag_log_memory("hid-stop");
    STARK_LOGI("hidapp", "closed");
}

static stark_screen_t *hid_screen(void *state)
{
    (void)state;
    return &s_menu.screen;
}

const stark_app_t app_hid = {
    .id = "hid",
    .title = "HID Keyboard",
    .category = "USB", /* its own, between Examples and Lab (registered after Hello) */
    .on_start = hid_on_start,
    .on_stop = hid_on_stop,
    .screen = hid_screen,
    .caps_required = 0, /* ADR-0036 §3: the USB port is onboard; no capability bit */
};
