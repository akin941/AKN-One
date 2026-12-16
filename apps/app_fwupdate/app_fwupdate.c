/*
 * app_fwupdate.c — the Firmware Update app (TASKS.md STARK-1505, ADR-0040, ADR-0042). Updates
 * this device from an image the owner copies onto it over USB. Nothing is written to flash unless
 * the owner:
 *   1. arms the update ("Arm": the fwstage volume appears on the computer, never earlier, never
 *      at boot) and copies firmware.bin onto it;
 *   2. checks it ("Check": the device takes the volume back and verifies the whole file — chip,
 *      project, anti-rollback, slot size, checksum, SHA-256 — and shows what it is);
 *   3. confirms the apply ("Apply": the dialog names the project, version, size and SHA-256).
 * The new image boots on the next restart and confirms itself once its UI runs; one that does
 * not is rolled back by the bootloader, and this app says so when it next opens ("Running").
 * No capability gate: the USB port and the flash are onboard.
 */
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "gfx_font.h"
#include "stark_app.h"
#include "stark_diag.h"
#include "stark_event.h"
#include "stark_fwupdate.h"
#include "stark_log.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "ui_dialog.h"
#include "ui_menu.h"

#define TAG       "fwapp"
#define NOTE_DONE 340 /* STARK_APP_REQ_NOTIFY arg: the worker finished its job */
#define TICK_MS   250 /* host state and progress refresh */
#define LINE_DY   20
#define TEXT_MAX  48

typedef enum { JOB_ARM, JOB_DISARM, JOB_CHECK, JOB_APPLY } job_t;

enum { ROW_RUNNING = 0, ROW_ARM, ROW_CHECK, ROW_APPLY, ROW_COUNT };

static const ui_menu_item_t k_items[ROW_COUNT] = {
    {.label = "Running"}, {.label = "Arm"}, {.label = "Check"}, {.label = "Apply"}};

static ui_menu_t s_menu;
static bool (*s_menu_event)(stark_screen_t *self, const stark_event_t *e);
static stark_screen_t s_work_screen;
static char s_line[TEXT_MAX];
/* NOTE: a static timer, created once and never deleted: opening the app allocates nothing. */
static TimerHandle_t s_timer;
static StaticTimer_t s_timer_mem;

/* The worker's job and results: written by the worker, read by the UI task only after its one
 * notification (the event queue orders them); `s_busy` is the UI task's alone. */
static job_t s_job;
static bool s_busy;
static stark_err_t s_err;
static fw_verdict_t s_verdict;
static fw_image_info_t s_info;
static bool s_checked; /* s_info holds a verified image */

static void alert(const char *title, const char *text)
{
    (void)stark_ui_dialog_alert(title, text, NULL, NULL);
}

static void repaint(void)
{
    stark_ui_invalidate(&s_menu.screen, stark_ui_content_rect());
}

static void sha_hex(char *out, size_t cap, size_t bytes)
{
    out[0] = '\0';
    for (size_t i = 0u; i < bytes && i < FW_SHA256_LEN && 2u * i + 2u < cap; i++) {
        (void)snprintf(out + 2u * i, cap - 2u * i, "%02x", s_info.sha256[i]);
    }
}

/* ---- the worker ----------------------------------------------------------------------------- */

static void worker(void *ctx)
{
    (void)ctx;
    switch (s_job) {
        case JOB_ARM:
            s_err = stark_fwupdate_arm();
            break;
        case JOB_DISARM:
            s_err = stark_fwupdate_disarm();
            break;
        case JOB_CHECK:
            s_err = stark_fwupdate_check(STARK_FWUPDATE_STAGED, stark_app_worker_should_stop,
                                         &s_verdict, &s_info);
            break;
        case JOB_APPLY:
        default:
            s_err = stark_fwupdate_apply(STARK_FWUPDATE_STAGED, stark_app_worker_should_stop,
                                         &s_verdict);
            break;
    }
    stark_event_t e = {.type = STARK_EVT_APP_REQUEST};
    e.app.id = STARK_APP_REQ_NOTIFY;
    e.app.arg = NOTE_DONE;
    (void)stark_event_publish(&e);
}

static bool start(job_t job, const char *what)
{
    if (s_busy) {
        STARK_LOGI(TAG, "%s refused (busy)", what);
        return false;
    }
    /* NOTE: logged before the worker exists, so the worker's own lines never race it. */
    STARK_LOGI(TAG, "%s start", what);
    s_job = job;
    s_err = STARK_OK;
    stark_err_t err = stark_app_worker_start(worker, NULL);
    if (err != STARK_OK) {
        STARK_LOGW(TAG, "%s not started: %s", what, stark_err_str(err));
        alert("Not started", stark_err_str(err));
        return false;
    }
    s_busy = true;
    repaint();
    return true;
}

/* ---- the check and apply screen ------------------------------------------------------------- */

static void work_render(stark_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = stark_ui_content_rect();
    gfx_fill(s, s->clip, STARK_THEME_BG);
    int16_t x = STARK_THEME_TEXT_X;
    int16_t y = (int16_t)(c.y + 8);
    bool apply = s_job == JOB_APPLY;
    (void)gfx_text(s, &gfx_font_mono16, x, y, apply ? "Installing firmware" : "Checking firmware",
                   STARK_THEME_ACTIVE, STARK_THEME_BG, true);
    uint32_t done = 0u;
    uint32_t total = 0u;
    stark_fwupdate_progress(&done, &total);
    (void)snprintf(s_line, sizeof s_line, "%lu / %lu KB", (unsigned long)(done / 1024u),
                   (unsigned long)(total / 1024u));
    (void)gfx_text(s, &gfx_font_mono16, x, (int16_t)(y + 2 * LINE_DY), s_line, STARK_THEME_FG,
                   STARK_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono16, x, (int16_t)(y + 4 * LINE_DY),
                   apply ? "Keep the power on" : "", STARK_THEME_ERROR, STARK_THEME_BG, true);
}

static bool handle_done(const stark_event_t *e);

static bool work_event(stark_screen_t *self, const stark_event_t *e)
{
    if (handle_done(e)) {
        return true;
    }
    if (e->type == STARK_EVT_TICK) {
        stark_ui_invalidate(self, stark_ui_content_rect());
        return true;
    }
    /* Every key is swallowed: a pass is not stopped halfway by a stray press. Leaving the app
     * (long-BACK) still stops it cleanly between chunks. */
    return e->type == STARK_EVT_KEY;
}

static void push_work_screen(void)
{
    s_work_screen = (stark_screen_t){
        .name = "Update firmware", .on_event = work_event, .on_render = work_render};
    (void)stark_ui_push(&s_work_screen);
}

/* ---- the jobs' ends ------------------------------------------------------------------------- */

static void restart_confirmed(stark_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != STARK_DIALOG_OK) {
        STARK_LOGI(TAG, "restart later");
        alert("Installed", "The new firmware starts at the next restart.");
        return;
    }
    STARK_LOGI(TAG, "restart");
    stark_err_t err = stark_fwupdate_restart();
    STARK_LOGW(TAG, "restart refused (%s)", stark_err_str(err));
}

static void check_done(void)
{
    stark_diag_log_memory("fw-check");
    char msg[128];
    if (s_err != STARK_OK) {
        STARK_LOGI(TAG, "check failed (%s)", stark_err_str(s_err));
        /* The volume is the device's now: disarm, so the next Arm gives it back to the host. */
        (void)start(JOB_DISARM, "disarm");
        alert("Not checked", s_err == STARK_ERR_NOT_FOUND
                                 ? "No firmware.bin on the volume. Arm and copy it again."
                                 : stark_err_str(s_err));
        return;
    }
    if (s_verdict != FW_OK) {
        STARK_LOGI(TAG, "refused (%s)", fw_verdict_str(s_verdict));
        (void)snprintf(msg, sizeof msg, "Refused: %s. Nothing was written; still running %.24s.",
                       fw_verdict_str(s_verdict), stark_fwupdate_running_version());
        alert("Refused", msg);
        return;
    }
    s_checked = true;
    char sha[17];
    sha_hex(sha, sizeof sha, 8u);
    STARK_LOGI(TAG, "verified %s %s size=%lu sha256=%s", s_info.project, s_info.version,
               (unsigned long)s_info.size, sha);
    (void)snprintf(msg, sizeof msg, "%.24s %.24s, %lu B, SHA-256 %s... Choose Apply to install.",
                   s_info.project, s_info.version, (unsigned long)s_info.size, sha);
    alert("Verified", msg);
}

static void apply_done(void)
{
    stark_diag_log_memory("fw-apply");
    (void)stark_ui_pop(); /* the work screen */
    s_checked = false;
    if (s_err != STARK_OK) {
        STARK_LOGI(TAG, "apply failed (%s)", stark_err_str(s_err));
        char msg[96];
        (void)snprintf(msg, sizeof msg, "%s. Nothing changed; still running %.24s.",
                       stark_err_str(s_err), stark_fwupdate_running_version());
        alert("Not installed", msg);
        return;
    }
    STARK_LOGI(TAG, "applied");
    (void)stark_ui_dialog_confirm("Installed",
                                  "Restart now? If the new firmware does not start, the "
                                  "device goes back to this one by itself.",
                                  restart_confirmed, NULL);
}

static bool handle_done(const stark_event_t *e)
{
    if (e->type != STARK_EVT_APP_REQUEST || e->app.id != STARK_APP_REQ_NOTIFY ||
        e->app.arg != NOTE_DONE) {
        return false;
    }
    s_busy = false;
    switch (s_job) {
        case JOB_ARM:
            STARK_LOGI(TAG, "arm (%s)", stark_err_str(s_err));
            if (s_err != STARK_OK) {
                alert("USB not available", "The update volume did not come up.");
            } else {
                alert("Armed", "Copy firmware.bin onto the STARK ONE disk, eject it, then Check.");
            }
            break;
        case JOB_DISARM:
            STARK_LOGI(TAG, "disarm");
            break;
        case JOB_CHECK:
            (void)stark_ui_pop(); /* the work screen */
            check_done();
            break;
        case JOB_APPLY:
        default:
            apply_done();
            break;
    }
    repaint();
    return true;
}

/* ---- home ----------------------------------------------------------------------------------- */

static const char *value_of(size_t index, void *ctx)
{
    (void)ctx;
    fw_state_t st = stark_fwupdate_state();
    switch (index) {
        case ROW_RUNNING:
            return stark_fwupdate_running_version();
        case ROW_ARM:
            if (s_busy && (s_job == JOB_ARM || s_job == JOB_DISARM)) {
                return "...";
            }
            if (st != FW_RECEIVING) {
                return "off";
            }
            return stark_fwupdate_host_connected() ? "connected" : "waiting";
        case ROW_CHECK:
            return st == FW_READY ? "ok" : "-";
        default:
            return "";
    }
}

static void show_running(void)
{
    char msg[112];
    fw_state_t st = stark_fwupdate_state();
    const char *story = st == FW_ROLLED_BACK ? "The last update did not start and was rolled back."
                        : st == FW_CONFIRMED ? "Updated; this firmware confirmed itself."
                                             : "Updates are checked before they are written.";
    (void)snprintf(msg, sizeof msg, "Version %.24s. %s", stark_fwupdate_running_version(), story);
    alert("Running", msg);
}

static void toggle_arm(void)
{
    fw_state_t st = stark_fwupdate_state();
    if (st == FW_RECEIVING) {
        (void)start(JOB_DISARM, "disarm");
    } else if (st == FW_READY) {
        STARK_LOGI(TAG, "arm refused (verified image waiting)");
        alert("Arm", "A verified image is waiting: Apply it or leave the app.");
    } else {
        (void)start(JOB_ARM, "arm");
    }
}

static void ask_check(void)
{
    if (stark_fwupdate_state() != FW_RECEIVING) {
        STARK_LOGI(TAG, "check refused (not armed)");
        alert("Check", "Arm first, then copy firmware.bin onto the STARK ONE disk.");
        return;
    }
    if (start(JOB_CHECK, "check")) {
        push_work_screen();
    }
}

static void apply_confirmed(stark_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != STARK_DIALOG_OK) {
        STARK_LOGI(TAG, "apply declined");
        (void)stark_fwupdate_decline();
        s_checked = false;
        repaint();
        return;
    }
    if (start(JOB_APPLY, "apply")) {
        push_work_screen();
    }
}

static void ask_apply(void)
{
    if (s_busy) {
        STARK_LOGI(TAG, "apply refused (busy)");
        return;
    }
    if (stark_fwupdate_state() != FW_READY || !s_checked) {
        STARK_LOGI(TAG, "apply refused (not verified)");
        alert("Apply", "Check a staged image first.");
        return;
    }
    char sha[65];
    char msg[200];
    sha_hex(sha, sizeof sha, FW_SHA256_LEN);
    (void)snprintf(msg, sizeof msg,
                   "Install %.24s %.24s (%lu B)? SHA-256 %.32s %.32s. Only an image you trust.",
                   s_info.project, s_info.version, (unsigned long)s_info.size, sha, sha + 32);
    (void)stark_ui_dialog_confirm("Apply firmware", msg, apply_confirmed, NULL);
}

static void home_activate(size_t index, void *ctx)
{
    (void)ctx;
    if (s_busy) {
        STARK_LOGI(TAG, "refused (busy)");
        return;
    }
    if (index == ROW_RUNNING) {
        show_running();
    } else if (index == ROW_ARM) {
        toggle_arm();
    } else if (index == ROW_CHECK) {
        ask_check();
    } else if (index == ROW_APPLY) {
        ask_apply();
    }
}

static bool home_event(stark_screen_t *self, const stark_event_t *e)
{
    if (handle_done(e)) {
        return true;
    }
    if (e->type == STARK_EVT_TICK) {
        repaint(); /* the host's state and the Arm row follow the cable */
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

static stark_err_t fw_on_start(void **state)
{
    (void)state;
    s_busy = false;
    s_checked = false;
    memset(&s_info, 0, sizeof s_info);
    stark_diag_log_memory("fw-open");
    STARK_LOGI(TAG, "open running=%s state=%s", stark_fwupdate_running_version(),
               fw_state_str(stark_fwupdate_state()));
    ui_menu_init(&s_menu, "Update firmware", k_items, ROW_COUNT, home_activate, NULL);
    s_menu.value = value_of;
    s_menu_event = s_menu.screen.on_event;
    s_menu.screen.on_event = home_event;
    if (s_timer == NULL) {
        s_timer = xTimerCreateStatic("fwapp", pdMS_TO_TICKS(TICK_MS), pdTRUE, NULL, on_tick,
                                     &s_timer_mem);
    }
    if (stark_fwupdate_state() == FW_ROLLED_BACK) {
        show_running(); /* the rollback story, once per open */
    }
    return (s_timer != NULL && xTimerStart(s_timer, 0) == pdPASS) ? STARK_OK : STARK_ERR_IO;
}

/* The manager has joined the worker before this runs (a check or an apply sees the stop and ends
 * cleanly): whatever is left armed or verified is closed here, so the USB volume never outlives
 * the app. */
static void fw_on_stop(void *state)
{
    (void)state;
    if (s_timer != NULL) {
        (void)xTimerStop(s_timer, portMAX_DELAY);
    }
    fw_state_t st = stark_fwupdate_state();
    if (st == FW_RECEIVING) {
        (void)stark_fwupdate_disarm();
    } else if (st == FW_READY) {
        (void)stark_fwupdate_decline();
    }
    s_busy = false;
    stark_diag_log_memory("fw-stop");
    STARK_LOGI(TAG, "closed");
}

static stark_screen_t *fw_screen(void *state)
{
    (void)state;
    return &s_menu.screen;
}

const stark_app_t app_fwupdate = {
    .id = "fwupdate",
    .title = "Update firmware",
    .category = "USB", /* beside HID Keyboard; sorts after it, so no other row moves up */
    .on_start = fw_on_start,
    .on_stop = fw_on_stop,
    .screen = fw_screen,
    .caps_required = 0, /* the USB port and the flash are onboard; no capability bit */
};
