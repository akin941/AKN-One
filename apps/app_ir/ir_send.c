/*
 * ir_send.c — the IR app's transmit step (TASKS.md AKN-0306/0015): the
 * signal is checked against the transmit gate, shown in a confirmation that
 * says exactly what will be sent (SECURITY_SCOPE §4.2), and transmitted
 * only on OK; a running transmission has a stop path and the result is both
 * logged and shown on screen.
 */
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "ir_tx_guard.h"
#include "irapp.h"
#include "akn_ir.h"
#include "akn_log.h"
#include "ui_dialog.h"

static char s_name[IR_PROFILE_NAME_MAX + 1]; /* what is being sent, for the log */
static EXT_RAM_BSS_ATTR ir_signal_t s_pending; /* what confirmation will send */
static char s_status[24] = "idle";
static bool s_sending;

static void set_status(const char *text)
{
    (void)snprintf(s_status, sizeof s_status, "%s", text);
}

static void send_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("irapp", "send cancelled");
        return;
    }
    akn_err_t err = akn_ir_transmit(&s_pending, 0);
    if (err == AKN_OK) {
        s_sending = true;
        set_status("sending");
    } else if (err == AKN_ERR_BUSY) {
        AKN_LOGI("irapp", "send refused: busy");
        set_status("busy");
        irapp_refresh();
        (void)akn_ui_dialog_alert("Wait a moment", "One transmission per second.", NULL, NULL);
        return;
    } else if (err == AKN_ERR_NOT_SUPPORTED) {
        AKN_LOGI("irapp", "send refused: IR transmitter not detected");
        set_status("no transmitter");
    } else {
        AKN_LOGW("irapp", "send refused: %s", akn_err_str(err));
        set_status("failed");
    }
    irapp_refresh();
}

void irsend_confirm_signal(const char *name, const ir_signal_t *s)
{
    ir_tx_plan_t plan;
    char what[24];
    char msg[112];
    (void)snprintf(s_name, sizeof s_name, "%s", name);
    if (s == NULL) {
        AKN_LOGI("irapp", "send refused: nothing selected");
        return;
    }
    if (!akn_ir_tx_available()) {
        AKN_LOGI("irapp", "send refused: IR transmitter not detected");
        set_status("no transmitter");
        return;
    }
    if (ir_tx_check(s, 0, &plan) != AKN_OK) {
        AKN_LOGW("irapp", "send refused: %s outside the transmit limits", s_name);
        set_status("guard refused");
        return;
    }
    s_pending = *s;
    irapp_describe(s, what, sizeof what);
    (void)snprintf(msg, sizeof msg, "%s, %u Hz, %u pulses, %u ms. Own devices only.", what,
                   (unsigned)s->carrier_hz, (unsigned)s->timings.n, (unsigned)plan.total_ms);
    AKN_LOGI("irapp", "confirm %s: %s", s_name, msg);
    (void)akn_ui_dialog_confirm("Transmit IR?", msg, send_confirmed, NULL);
}

void irsend_confirm(const char *name)
{
    irsend_confirm_signal(name, &irapp_work.signal);
}

bool irsend_event(const akn_event_t *e)
{
    if (e->type != AKN_EVT_SYSTEM || e->system.id != AKN_SYS_IR || !s_sending) {
        return false;
    }
    if (e->system.arg == AKN_IR_EVT_TX_DONE) {
        s_sending = false;
        set_status("sent");
        AKN_LOGI("irapp", "sent %s", s_name);
        return true;
    }
    if (e->system.arg == AKN_IR_EVT_TX_FAILED) {
        s_sending = false;
        set_status("failed");
        AKN_LOGW("irapp", "send failed: %s", s_name);
        return true;
    }
    if (e->system.arg == AKN_IR_EVT_TX_STOPPED) {
        s_sending = false;
        set_status("stopped");
        AKN_LOGI("irapp", "send stopped: %s", s_name);
        return true;
    }
    return false;
}

void irsend_stop_tx(void)
{
    if (!s_sending) {
        return;
    }
    akn_err_t err = akn_ir_transmit_stop();
    if (err == AKN_OK) {
        set_status("stopping");
        AKN_LOGI("irapp", "stop requested %s", s_name);
    } else {
        AKN_LOGW("irapp", "stop refused: %s", akn_err_str(err));
    }
}

void irsend_stop(void)
{
    if (s_sending) {
        (void)akn_ir_transmit_stop();
    }
    s_sending = false;
    set_status("idle");
}

bool irsend_busy(void)
{
    return s_sending;
}

const char *irsend_status(void)
{
    return s_status;
}
