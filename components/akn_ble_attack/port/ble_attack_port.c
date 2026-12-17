/*
 * ble_attack_port.c — the NimBLE advertising port for akn_ble_attack
 * (TASKS.md AKN-0010 AC 2, ADR-0053). Target-only: the only file in this
 * component that calls NimBLE or the BT controller. It starts and stops
 * non-connectable, non-discoverable undirected advertising (ADV_NONCONN_IND)
 * with caller-built AD bytes and policy-clamped interval/duration.
 *
 * The stack is brought up lazily on the first start and never at boot. If the
 * passive observer transport (akn_ble_transport) already brought NimBLE up for
 * the session, this port reuses it; the pure arbiter in adv_policy.c keeps the
 * scan and advertising from owning the radio at the same time.
 */
#include "akn_ble_attack_port.h"

#include <string.h>

#include "esp_bt.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* NimBLE's os_mbuf.h has an inline int->uint16_t narrowing that trips our
 * -Wconversion (an error under ESP-IDF's -Werror); see ble_transport.c. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_hs_id.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#pragma GCC diagnostic pop

#define BLE_ATTACK_SYNC_WAIT_MS 500u
#define BLE_ATTACK_SYNC_POLL_MS 10u

static volatile bool s_active;
static bool s_host_started; /* this port called nimble_port_init/freertos_init */

static void host_task(void *param)
{
    (void)param;
    nimble_port_run();
}

static void on_sync(void)
{
    /* Nothing to do: adv_start checks ble_hs_synced() itself. */
}

static void on_reset(int reason)
{
    (void)reason;
    s_active = false;
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    if (event->type == BLE_GAP_EVENT_ADV_COMPLETE) {
        s_active = false;
    }
    return 0;
}

/* Ensure the NimBLE host is initialised and synced. Reuses the observer
 * transport's session when it already enabled the controller. */
static bool ensure_host(void)
{
    if (!s_host_started) {
        if (esp_bt_controller_get_status() != ESP_BT_CONTROLLER_STATUS_ENABLED) {
            if (nimble_port_init() != ESP_OK) {
                return false;
            }
            ble_hs_cfg.sync_cb = on_sync;
            ble_hs_cfg.reset_cb = on_reset;
            nimble_port_freertos_init(host_task);
            s_host_started = true;
        }
    }
    for (uint32_t waited = 0u; waited <= BLE_ATTACK_SYNC_WAIT_MS; waited += BLE_ATTACK_SYNC_POLL_MS) {
        if (ble_hs_synced() == 1) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(BLE_ATTACK_SYNC_POLL_MS));
    }
    return false;
}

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
    if (!ensure_host()) {
        return AKN_ERR_STATE;
    }
    if (s_active || ble_gap_adv_active() != 0) {
        return AKN_ERR_BUSY;
    }

    int rc = ble_gap_adv_set_data(ad, (int)ad_len);
    if (rc != 0) {
        return AKN_ERR_IO;
    }

    struct ble_gap_adv_params params;
    memset(&params, 0, sizeof params);
    params.conn_mode = BLE_GAP_CONN_MODE_NON; /* never connectable */
    params.disc_mode = BLE_GAP_DISC_MODE_NON; /* never scannable */
    params.itvl_min = eff->itvl_units;
    params.itvl_max = eff->itvl_units;
    params.channel_map = 0u; /* stack default: all three primary channels */

    uint8_t own_addr_type = 0u;
    rc = ble_hs_id_infer_auto(0, &own_addr_type);
    if (rc != 0) {
        return AKN_ERR_IO;
    }
    rc = ble_gap_adv_start(own_addr_type, NULL, (int32_t)eff->duration_ms, &params, gap_event,
                           NULL);
    if (rc == BLE_HS_EALREADY) {
        return AKN_ERR_BUSY;
    }
    if (rc != 0) {
        return AKN_ERR_IO;
    }
    s_active = true;
    return AKN_OK;
}

void akn_ble_attack_adv_stop(void)
{
    if (!s_active) {
        return;
    }
    if (ble_gap_adv_active() != 0) {
        (void)ble_gap_adv_stop();
    }
    s_active = false;
}

bool akn_ble_attack_adv_active(void)
{
    return s_active && ble_gap_adv_active() != 0;
}
