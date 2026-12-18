/*
 * ir_view.c — the IR app's learn view (TASKS.md AKN-0015): the last
 * IRAPP_RECENT captures (newest first) with their protocol, address and
 * command (or "unknown (raw)"), carrier and duration count; `Learn` starts or
 * cancels the listening session (15 s timeout, cleaned up); `Save last` and
 * `Save as...` save the newest capture; `Browse saved` opens the profile
 * manager; OK on a capture opens its detail/raw-timing view.
 */
#include <stdio.h>
#include "esp_attr.h"
#include "ir_codec.h"
#include "irapp.h"
#include "akn_hal.h"
#include "akn_ir.h"
#include "akn_log.h"

#define IR_LEARN_TIMEOUT_MS 15000u

enum { ROW_LEARN, ROW_SAVE_LAST, ROW_SAVE_AS, ROW_BROWSE, ROW_ACTIONS };

typedef enum { LEARN_IDLE, LEARN_LISTENING, LEARN_TIMEOUT, LEARN_NO_RX } learn_state_t;

static EXT_RAM_BSS_ATTR ir_signal_t s_caps[IRAPP_RECENT]; /* [0] is the newest */
static size_t s_count;
static EXT_RAM_BSS_ATTR char s_labels[IRAPP_RECENT][24];
static EXT_RAM_BSS_ATTR char s_values[IRAPP_RECENT][16];
static EXT_RAM_BSS_ATTR ui_menu_item_t s_items[ROW_ACTIONS + 4 + IRAPP_RECENT];
static learn_state_t s_learn;
static uint32_t s_deadline_ms;

static uint32_t now_ms(void)
{
    return (uint32_t)(akn_hal_now_us() / 1000u);
}

void irapp_describe(const ir_signal_t *s, char *label, size_t len)
{
    const ir_frame_t *f = &s->frame;
    if (f->protocol == IR_PROTO_UNKNOWN) {
        (void)snprintf(label, len, "unknown (raw)");
    } else if (f->repeat) {
        (void)snprintf(label, len, "%s repeat", ir_protocol_name(f->protocol));
    } else {
        (void)snprintf(label, len, "%s %02X/%02X", ir_protocol_name(f->protocol),
                       (unsigned)f->address, (unsigned)f->command);
    }
}

/* Number of fixed rows before the captures: actions, then the hardware
 * notices (both missing-channel notices when unavailable plus the two
 * always-present honesty notes). */
static size_t fixed_rows(void)
{
    size_t n = ROW_ACTIONS;
    if (!akn_ir_rx_available()) {
        n++;
    }
    if (!akn_ir_tx_available()) {
        n++;
    }
    return n + 2;
}

void irview_reset(void)
{
    s_count = 0;
    s_learn = LEARN_IDLE;
    s_deadline_ms = 0;
}

static const char *learn_value(void)
{
    switch (s_learn) {
        case LEARN_LISTENING:
            return "listening";
        case LEARN_TIMEOUT:
            return "timeout";
        case LEARN_NO_RX:
            return "no receiver";
        case LEARN_IDLE:
            break;
    }
    return "idle";
}

const ui_menu_item_t *irview_items(size_t *count)
{
    s_items[ROW_LEARN] =
        (ui_menu_item_t){.label = s_learn == LEARN_LISTENING ? "Stop learn" : "Learn"};
    s_items[ROW_SAVE_LAST] = (ui_menu_item_t){.label = "Save last"};
    s_items[ROW_SAVE_AS] = (ui_menu_item_t){.label = "Save as..."};
    s_items[ROW_BROWSE] = (ui_menu_item_t){.label = "Browse saved"};
    size_t row = ROW_ACTIONS;
    if (!akn_ir_rx_available()) {
        s_items[row++] = (ui_menu_item_t){.label = "IR receiver not detected", .disabled = true};
    }
    if (!akn_ir_tx_available()) {
        s_items[row++] = (ui_menu_item_t){.label = "IR transmitter not detected", .disabled = true};
    }
    s_items[row++] = (ui_menu_item_t){.label = "IR HW optional", .disabled = true};
    s_items[row++] = (ui_menu_item_t){.label = "Flying Fish not IR RX", .disabled = true};
    /* Fixed rows (the menu model counts them once): unused ones blank and
     * never selectable. */
    for (size_t i = 0; i < IRAPP_RECENT; i++) {
        s_labels[i][0] = '\0';
        s_values[i][0] = '\0';
        if (i < s_count) {
            irapp_describe(&s_caps[i], s_labels[i], sizeof s_labels[i]);
            (void)snprintf(s_values[i], sizeof s_values[i], "%uk n%u",
                           (unsigned)(s_caps[i].carrier_hz / 1000u),
                           (unsigned)s_caps[i].timings.n);
        }
        s_items[row + i] = (ui_menu_item_t){.label = s_labels[i], .disabled = i >= s_count};
    }
    *count = row + IRAPP_RECENT;
    return s_items;
}

const char *irview_value(size_t index)
{
    if (index == ROW_LEARN) {
        return learn_value();
    }
    size_t first = fixed_rows();
    return index >= first && index - first < s_count ? s_values[index - first] : NULL;
}

void irview_learn_start(void)
{
    if (!akn_ir_rx_available()) {
        s_learn = LEARN_NO_RX;
        AKN_LOGI("irapp", "learn refused: IR receiver not detected");
        return;
    }
    akn_err_t err = akn_ir_rx_start();
    if (err != AKN_OK) {
        s_learn = LEARN_IDLE;
        AKN_LOGW("irapp", "learn refused: %s", akn_err_str(err));
        return;
    }
    s_learn = LEARN_LISTENING;
    s_deadline_ms = now_ms() + IR_LEARN_TIMEOUT_MS;
    AKN_LOGI("irapp", "learn start");
}

void irview_learn_cancel(void)
{
    if (s_learn == LEARN_LISTENING) {
        (void)akn_ir_rx_stop();
        s_learn = LEARN_IDLE;
        AKN_LOGI("irapp", "learn cancelled");
    }
}

void irview_stop(void)
{
    if (s_learn == LEARN_LISTENING) {
        (void)akn_ir_rx_stop();
        s_learn = LEARN_IDLE;
    }
    if (akn_ir_rx_available()) {
        (void)akn_ir_rx_stop();
    }
}

void irview_tick(void)
{
    if (s_learn == LEARN_LISTENING && (int32_t)(now_ms() - s_deadline_ms) >= 0) {
        (void)akn_ir_rx_stop();
        s_learn = LEARN_TIMEOUT;
        AKN_LOGI("irapp", "learn timeout");
    }
}

void irview_activate(size_t index)
{
    if (index == ROW_LEARN) {
        if (s_learn == LEARN_LISTENING) {
            irview_learn_cancel();
        } else {
            irview_learn_start();
        }
    } else if (index == ROW_SAVE_LAST) {
        irapp_save(s_count > 0 ? &s_caps[0] : NULL);
    } else if (index == ROW_SAVE_AS) {
        if (s_count == 0) {
            AKN_LOGI("irapp", "save refused: nothing captured");
        } else {
            irapp_edit_save_as(&s_caps[0]);
        }
    } else if (index == ROW_BROWSE) {
        irbrowse_open();
    } else {
        size_t first = fixed_rows();
        if (index >= first && index - first < s_count) {
            const ir_signal_t *s = &s_caps[index - first];
            irdetail_open(s);
            irapp_show_detail();
        }
    }
}

void irview_drain(void)
{
    ir_signal_t s;
    while (akn_ir_take(&s) == AKN_OK) {
        size_t keep = s_count < IRAPP_RECENT ? s_count : IRAPP_RECENT - 1;
        for (size_t i = keep; i > 0; i--) {
            s_caps[i] = s_caps[i - 1];
        }
        s_caps[0] = s;
        s_count = keep + 1;
        if (s_learn == LEARN_LISTENING) {
            s_deadline_ms = now_ms() + IR_LEARN_TIMEOUT_MS;
        }
        char label[24];
        irapp_describe(&s, label, sizeof label);
        AKN_LOGI("irapp", "view %s", label);
    }
}
