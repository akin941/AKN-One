/*
 * ir_detail.c — a capture's detail view (TASKS.md AKN-0015): protocol,
 * address/command (when the frame has them), carrier and duration count,
 * then the full raw timing list (mark/space per row) in a scrollable menu,
 * with Send / Save / Save as... actions at the top.
 */
#include <stdio.h>
#include "esp_attr.h"
#include "ir_codec.h"
#include "irapp.h"
#include "akn_ir.h"

enum {
    DET_SEND,
    DET_SAVE,
    DET_SAVE_AS,
    DET_PROTO,
    DET_ADDR,
    DET_CMD,
    DET_CARRIER,
    DET_DURATIONS,
    DET_RAW_HEADER,
    DET_RAW_FIRST,
};

static EXT_RAM_BSS_ATTR ir_signal_t s_sig;static uint16_t s_n;
static EXT_RAM_BSS_ATTR char s_raw_labels[IR_MAX_DURATIONS][16];
static char s_addr[16];
static char s_cmd[16];
static char s_proto[24];
static char s_carrier[16];
static char s_count[16];
static EXT_RAM_BSS_ATTR ui_menu_item_t s_items[DET_RAW_FIRST + IR_MAX_DURATIONS];

void irdetail_open(const ir_signal_t *s)
{
    s_sig = *s;
    s_n = s->timings.n;
    if (s_n > IR_MAX_DURATIONS) {
        s_n = IR_MAX_DURATIONS;
    }
    for (uint16_t i = 0; i < s_n; i++) {
        (void)snprintf(s_raw_labels[i], sizeof s_raw_labels[i], "%s %u",
                       (i % 2u == 0u) ? "mark" : "space", (unsigned)s->timings.us[i]);
    }
    const ir_frame_t *f = &s->frame;
    const bool has_fields = f->protocol != IR_PROTO_UNKNOWN && !f->repeat;
    if (f->protocol == IR_PROTO_UNKNOWN) {
        (void)snprintf(s_proto, sizeof s_proto, "unknown (raw)");
    } else if (f->repeat) {
        (void)snprintf(s_proto, sizeof s_proto, "%s repeat", ir_protocol_name(f->protocol));
    } else {
        (void)snprintf(s_proto, sizeof s_proto, "%s", ir_protocol_name(f->protocol));
    }
    if (has_fields) {
        (void)snprintf(s_addr, sizeof s_addr, "0x%04X", (unsigned)f->address);
        (void)snprintf(s_cmd, sizeof s_cmd, "0x%04X", (unsigned)f->command);
    } else {
        (void)snprintf(s_addr, sizeof s_addr, "-");
        (void)snprintf(s_cmd, sizeof s_cmd, "-");
    }
    (void)snprintf(s_carrier, sizeof s_carrier, "%u Hz", (unsigned)s->carrier_hz);
    (void)snprintf(s_count, sizeof s_count, "%u", (unsigned)s_n);
}

const ui_menu_item_t *irdetail_items(size_t *count)
{
    s_items[DET_SEND] = (ui_menu_item_t){.label = "Send", .disabled = !akn_ir_tx_available()};
    s_items[DET_SAVE] = (ui_menu_item_t){.label = "Save"};
    s_items[DET_SAVE_AS] = (ui_menu_item_t){.label = "Save as..."};
    s_items[DET_PROTO] = (ui_menu_item_t){.label = "Protocol", .disabled = true};
    s_items[DET_ADDR] = (ui_menu_item_t){.label = "Address", .disabled = true};
    s_items[DET_CMD] = (ui_menu_item_t){.label = "Command", .disabled = true};
    s_items[DET_CARRIER] = (ui_menu_item_t){.label = "Carrier", .disabled = true};
    s_items[DET_DURATIONS] = (ui_menu_item_t){.label = "Durations", .disabled = true};
    s_items[DET_RAW_HEADER] = (ui_menu_item_t){.label = "Raw timings", .header = true};
    for (uint16_t i = 0; i < s_n; i++) {
        /* raw timing rows are selectable so UP/DOWN scrolls the list */
        s_items[DET_RAW_FIRST + i] = (ui_menu_item_t){.label = s_raw_labels[i]};
    }
    *count = DET_RAW_FIRST + s_n;
    return s_items;
}

const char *irdetail_value(size_t index)
{
    switch (index) {
        case DET_PROTO:
            return s_proto;
        case DET_ADDR:
            return s_addr;
        case DET_CMD:
            return s_cmd;
        case DET_CARRIER:
            return s_carrier;
        case DET_DURATIONS:
            return s_count;
        default:
            return NULL;
    }
}

void irdetail_activate(size_t index)
{
    if (index == DET_SEND) {
        irsend_confirm_signal("capture", &s_sig);
    } else if (index == DET_SAVE) {
        irapp_save(&s_sig);
    } else if (index == DET_SAVE_AS) {
        irapp_edit_save_as(&s_sig);
    }
}
