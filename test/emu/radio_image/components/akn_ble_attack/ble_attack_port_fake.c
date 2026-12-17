/*
 * ble_attack_port_fake.c — test substitute for the NimBLE advertising port in
 * components/akn_ble_attack (AKN-0010, ADR-0053). The same start/stop/active
 * API without a controller, so the radio test image links the BLE TX port
 * with a fake seam. It is never started at boot; if a future BLE spam scenario
 * (AKN-0011) calls it, the log lines make start/stop symmetric visible.
 * Integration evidence only; it does not model RF or the real NimBLE stack.
 */
#include "akn_ble_attack_port.h"

#include <stdio.h>

static bool s_active;

akn_err_t akn_ble_attack_adv_start(const ble_adv_effective_t *eff, const uint8_t *ad,
                                   size_t ad_len)
{
    if (eff == NULL || ad == NULL || ad_len == 0u || ad_len > AKN_BLE_ADV_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (eff->itvl_units < AKN_BLE_ADV_ITVL_UNITS_MIN ||
        eff->itvl_units > AKN_BLE_ADV_ITVL_UNITS_MAX || eff->duration_ms == 0u ||
        eff->duration_ms > AKN_BLE_ADV_MAX_DURATION_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_active) {
        return AKN_ERR_BUSY;
    }
    s_active = true;
    printf("emu-ble-attack: adv start len=%u itvl=%u dur=%lu\n", (unsigned)ad_len,
           (unsigned)eff->itvl_units, (unsigned long)eff->duration_ms);
    return AKN_OK;
}

void akn_ble_attack_adv_stop(void)
{
    if (s_active) {
        s_active = false;
        printf("emu-ble-attack: adv stop\n");
    }
}

bool akn_ble_attack_adv_active(void)
{
    return s_active;
}
