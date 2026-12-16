/*
 * stark_hid.c — the USB-HID service (TASKS.md STARK-1205, ADR-0036). See stark_hid.h.
 *
 * NOTE: the script's copy and its step list (about 7 KB) are in PSRAM (linker.lf), like the
 * LF read's scratch, so linking the service costs the 200 kB internal floor nothing. The run
 * that reads them is on an app worker and starts no flash operation.
 */
#include "stark_hid.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hid_log.h"
#include "stark_board.h"
#include "stark_hal.h"
#include "stark_log.h"
#include "stark_usb_transport.h"

#define LINE_MAX_CHARS 96

static char s_script[HID_POLICY_MAX_BYTES];
static hid_step_t s_steps[HID_POLICY_MAX_LINES];
static hid_session_t s_session;
static SemaphoreHandle_t s_lock;
static StaticSemaphore_t s_lock_mem;
static volatile hid_ses_state_t s_shadow;
static volatile uint16_t s_line;
static volatile uint32_t s_keys;

static uint32_t now_ms(void)
{
    return (uint32_t)(stark_hal_now_us() / 1000u);
}

static stark_err_t port_install(void *ctx)
{
    (void)ctx;
    return stark_usb_transport_install();
}

static void port_uninstall(void *ctx)
{
    (void)ctx;
    stark_usb_transport_uninstall();
}

static hid_host_t port_host(void *ctx)
{
    (void)ctx;
    switch (stark_usb_transport_host()) {
        case STARK_USB_HOST_MOUNTED:
            return HID_HOST_MOUNTED;
        case STARK_USB_HOST_SUSPENDED:
            return HID_HOST_SUSPENDED;
        case STARK_USB_HOST_NONE:
        default:
            return HID_HOST_NONE;
    }
}

static bool port_send(void *ctx, const uint8_t report[HID_REPORT_BYTES])
{
    (void)ctx;
    return stark_usb_transport_send(report);
}

static void port_busy(void *ctx, bool on)
{
    (void)ctx;
    stark_board_led_busy(on);
}

static void lock(void)
{
    if (s_lock == NULL) {
        /* NOTE: created on first use from the app's worker or UI task; both run after boot,
         * one at a time for this service (the app drives it), so the check needs no guard. */
        s_lock = xSemaphoreCreateMutexStatic(&s_lock_mem);
        hid_port_t port = {port_install, port_uninstall, port_host, port_send, port_busy, NULL};
        hid_session_init(&s_session, &port, s_steps, HID_POLICY_MAX_LINES);
    }
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void)
{
    s_shadow = s_session.state;
    (void)xSemaphoreGive(s_lock);
}

stark_err_t stark_hid_load(const char *data, size_t len, stark_hid_info_t *info)
{
    lock();
    stark_err_t err = STARK_ERR_STATE;
    if (s_session.state == HID_SES_IDLE) {
        if (len <= sizeof s_script && len > 0u) {
            memcpy(s_script, data, len);
        }
        /* An oversized script is refused by its length alone: it is never copied or read. */
        err = hid_session_load(&s_session, s_script, len);
        char line[LINE_MAX_CHARS];
        (void)hid_log_loaded(&s_session, line, sizeof line);
        STARK_LOGI("hid", "%s", line);
        if (info != NULL) {
            info->verdict = s_session.verdict;
            info->parse_err = s_session.script.err;
            info->err_line = s_session.script.err_line;
            info->lines = s_session.script.lines;
            info->keys = s_session.script.keys;
            info->est_ms = hid_policy_estimate_ms(&s_session.script);
            info->hash = s_session.hash;
        }
    }
    unlock();
    return err;
}

stark_err_t stark_hid_arm(void)
{
    lock();
    stark_err_t err = hid_session_arm(&s_session);
    if (err == STARK_OK) {
        STARK_LOGI("hid", "armed");
    } else {
        STARK_LOGI("hid", "arm refused (%s)", stark_err_str(err));
    }
    unlock();
    return err;
}

void stark_hid_disarm(void)
{
    lock();
    bool was = (s_session.state != HID_SES_IDLE);
    hid_session_disarm(&s_session, now_ms());
    if (was) {
        STARK_LOGI("hid", "disarmed");
    }
    unlock();
}

hid_ses_state_t stark_hid_state(void)
{
    if (s_lock == NULL) {
        return HID_SES_IDLE;
    }
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return s_shadow; /* a run holds the service */
    }
    hid_ses_state_t before = s_session.state;
    hid_ses_state_t st = hid_session_tick(&s_session, now_ms());
    if (st != before) {
        STARK_LOGI("hid", "host %s", st == HID_SES_READY ? "mounted" : "gone");
    }
    unlock();
    return st;
}

stark_err_t stark_hid_confirm(void)
{
    lock();
    stark_err_t err = hid_session_confirm(&s_session);
    unlock();
    return err;
}

void stark_hid_progress(uint16_t *line, uint32_t *keys)
{
    *line = s_line;
    *keys = s_keys;
}

stark_err_t stark_hid_run(stark_hid_abort_fn should_abort, void *ctx, hid_outcome_t *out)
{
    lock();
    stark_err_t err = hid_session_start(&s_session, now_ms());
    if (err != STARK_OK) {
        STARK_LOGI("hid", "run refused: %s", stark_err_str(err));
        unlock();
        return err;
    }
    s_shadow = HID_SES_RUNNING;
    STARK_LOGI("hid", "run start keys=%lu", (unsigned long)s_session.script.keys);
    bool aborted = false;
    while (s_session.state == HID_SES_RUNNING) {
        uint32_t t = now_ms();
        if (!aborted && should_abort != NULL && should_abort(ctx)) {
            aborted = true;
            hid_session_abort(&s_session, t);
        }
        (void)hid_session_tick(&s_session, t);
        s_line = s_session.run.line;
        s_keys = s_session.run.keys;
        vTaskDelay(1); /* one tick (1 ms): pacing is the runner's, and an abort is seen at once */
    }
    hid_outcome_t o;
    memset(&o, 0, sizeof o);
    (void)hid_session_take_outcome(&s_session, &o);
    char line[LINE_MAX_CHARS];
    (void)hid_log_outcome(&o, line, sizeof line);
    STARK_LOGI("hid", "%s", line);
    s_line = 0u;
    s_keys = 0u;
    if (out != NULL) {
        *out = o;
    }
    unlock();
    return STARK_OK;
}
