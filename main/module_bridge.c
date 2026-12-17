/*
 * module_bridge.c — drivers → akn_module → the launcher (module_bridge.h,
 * AKN-0502, AKN-0504). The event handler runs on the UI task: it is the
 * event bus's one consumer.
 */
#include "module_bridge.h"
#include "akn_app.h"
#include "akn_event.h"
#include "akn_ir.h"
#include "akn_lab.h"
#include "akn_lf.h"
#include "akn_module.h"
#include "akn_nfc.h"
#include "akn_subghz.h"

static void confirm_nfc(void)
{
    akn_module_confirm(AKN_CAP_NFC, akn_nfc_module() == AKN_NFC_READY);
}

static void confirm_subghz(void)
{
    /* NOTE: the radio is confirmed by the driver's own identification, never by a descriptor. */
    akn_module_confirm(AKN_CAP_SUBGHZ, akn_subghz_ready());
}

static void on_system(const akn_event_t *e, void *ctx)
{
    (void)ctx;
    if (e->system.id == AKN_SYS_NFC && e->system.arg == AKN_NFC_EVT_MODULE) {
        confirm_nfc();
    } else if (e->system.id == AKN_SYS_SUBGHZ && e->system.arg == AKN_SUBGHZ_EVT_MODULE) {
        confirm_subghz();
    } else if (e->system.id == AKN_SYS_MODULE) {
        /* The LF module's owner claims or lets go first, so its bits are settled (ADR-0035 §2). */
        akn_lf_refresh();
        akn_app_set_caps(akn_module_caps());
        /* A slot's pins are on offer to the lab only while it reads empty (AKN-0701). */
        akn_lab_refresh();
    }
}

akn_err_t module_bridge_init(void)
{
    return akn_event_subscribe(AKN_EVT_MASK(AKN_EVT_SYSTEM), on_system, NULL);
}

void module_bridge_start(void)
{
    akn_module_provide(AKN_MODULE_ONBOARD, "IR", AKN_CAP_IR_TX | AKN_CAP_IR_RX);
    akn_module_provide(AKN_MODULE_BUS, "NFC reader", AKN_CAP_NFC);
    akn_module_confirm(AKN_CAP_IR_TX, akn_ir_tx_available());
    akn_module_confirm(AKN_CAP_IR_RX, akn_ir_rx_available());
    confirm_nfc();
    confirm_subghz();
}
