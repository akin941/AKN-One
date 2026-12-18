/*
 * node_ble.c — ESP32-C3 BLE second radio for the helper node (AKN-0031,
 * ADR-0078). The only file in node/ that calls NimBLE: lazy host bring-up,
 * passive observer scan (raw AD records, <= 24 devices) and non-connectable
 * broadcaster spam through the shared pure adv_build/ble_spam_ctrl cores.
 * Observer + broadcaster only: no central/peripheral, no connect, no scan
 * requests (passive=1), advertising is never connectable/scannable.
 */
#include "node_ble.h"

#include <string.h>

#include "esp_bt.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* NimBLE's os_mbuf.h has an inline int->uint16_t narrowing that trips our
 * -Wconversion (an error under ESP-IDF's -Werror); see ble_attack_port.c. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_hs_id.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#pragma GCC diagnostic pop

#include "akn_ble_attack.h"
#include "ble_spam_ctrl.h"

#define NODE_BLE_SYNC_WAIT_MS 500u
#define NODE_BLE_SYNC_POLL_MS 10u
#define NODE_BLE_SCAN_STEP_MS 10u
#define NODE_BLE_SCAN_SLACK_MS 1000u
#define NODE_BLE_SCAN_ITVL    0x0050u /* 50 ms scan interval/window (passive, 100% duty) */
#define NODE_BLE_SCAN_WINDOW  0x0050u
#define NODE_BLE_ADV_CHAN_37  0x01u
#define NODE_BLE_ADV_CHAN_38  0x02u
#define NODE_BLE_ADV_CHAN_39  0x04u

static bool s_host_started;

static node_ble_device_t s_scan_devices[NODE_PROTO_BLE_SCAN_MAX_DEVICES];
static volatile size_t s_scan_count;
static volatile bool s_scanning;

static ble_spam_ctrl_t s_ctrl;
static uint8_t s_adv_channel;
static bool s_adv_running;

static void host_task(void *param)
{
    (void)param;
    nimble_port_run();
}

static void on_sync(void)
{
    /* adv_start/disc check ble_hs_synced() themselves. */
}

static void on_reset(int reason)
{
    (void)reason;
}

/* Bring NimBLE up lazily on the first BLE command (never at boot). */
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
    for (uint32_t waited = 0u; waited <= NODE_BLE_SYNC_WAIT_MS;
         waited += NODE_BLE_SYNC_POLL_MS) {
        if (ble_hs_synced() == 1) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(NODE_BLE_SYNC_POLL_MS));
    }
    return false;
}

static void scan_record(const struct ble_gap_disc_desc *d)
{
    if (d == NULL || d->data == NULL) {
        return;
    }
    uint8_t adv_len = d->length_data;
    if (adv_len > (uint8_t)NODE_PROTO_BLE_ADV_DATA_MAX) {
        adv_len = (uint8_t)NODE_PROTO_BLE_ADV_DATA_MAX;
    }
    size_t count = s_scan_count;
    for (size_t i = 0u; i < count; i++) {
        node_ble_device_t *dev = &s_scan_devices[i];
        if (dev->addr_type == d->addr.type &&
            memcmp(dev->addr, d->addr.val, NODE_PROTO_BLE_ADDR_LEN) == 0) {
            dev->rssi = d->rssi;
            dev->adv_len = adv_len;
            memset(dev->adv, 0, sizeof(dev->adv));
            if (adv_len > 0u) {
                memcpy(dev->adv, d->data, (size_t)adv_len);
            }
            return;
        }
    }
    if (count >= NODE_PROTO_BLE_SCAN_MAX_DEVICES) {
        return; /* bounded: keep the first 24 distinct advertisers */
    }
    node_ble_device_t *dst = &s_scan_devices[count];
    memset(dst, 0, sizeof(*dst));
    memcpy(dst->addr, d->addr.val, NODE_PROTO_BLE_ADDR_LEN);
    dst->addr_type = d->addr.type;
    dst->rssi = d->rssi;
    dst->adv_len = adv_len;
    if (adv_len > 0u) {
        memcpy(dst->adv, d->data, (size_t)adv_len);
    }
    s_scan_count = count + 1u;
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    if (event == NULL) {
        return 0;
    }
    if (event->type == BLE_GAP_EVENT_DISC) {
        if (s_scanning) {
            scan_record(&event->disc);
        }
    } else if (event->type == BLE_GAP_EVENT_DISC_COMPLETE) {
        s_scanning = false;
    }
    /* BLE_GAP_EVENT_ADV_COMPLETE: the controller stopped the short adv slot;
     * the next tick restarts it with the next payload. */
    return 0;
}

akn_err_t node_ble_scan(uint8_t duration_s, node_ble_device_t *out, size_t max, size_t *out_count)
{
    if (out == NULL || out_count == NULL || max == 0u ||
        duration_s < (uint8_t)NODE_PROTO_BLE_SCAN_MIN_DURATION_S ||
        duration_s > (uint8_t)NODE_PROTO_BLE_SCAN_MAX_DURATION_S || max > NODE_PROTO_BLE_SCAN_MAX_DEVICES) {
        return AKN_ERR_INVALID_ARG;
    }
    *out_count = 0u;
    if (s_adv_running) {
        return AKN_ERR_BUSY; /* one radio: advertising owns it */
    }
    if (!ensure_host()) {
        return AKN_ERR_STATE;
    }
    uint8_t own_addr_type = 0u;
    if (ble_hs_id_infer_auto(0, &own_addr_type) != 0) {
        return AKN_ERR_IO;
    }
    memset(&s_scan_devices, 0, sizeof(s_scan_devices));
    s_scan_count = 0u;
    s_scanning = true;

    struct ble_gap_disc_params params;
    memset(&params, 0, sizeof(params));
    params.itvl = NODE_BLE_SCAN_ITVL;
    params.window = NODE_BLE_SCAN_WINDOW;
    params.passive = 1; /* observer only: never sends scan requests */
    params.filter_duplicates = 0;

    int rc = ble_gap_disc(own_addr_type, (int32_t)((uint32_t)duration_s * 1000u), &params,
                          gap_event, NULL);
    if (rc != 0) {
        s_scanning = false;
        return AKN_ERR_IO;
    }
    uint32_t steps = ((uint32_t)duration_s * 1000u + NODE_BLE_SCAN_SLACK_MS) /
                     NODE_BLE_SCAN_STEP_MS;
    for (uint32_t i = 0u; i < steps && s_scanning; i++) {
        vTaskDelay(pdMS_TO_TICKS(NODE_BLE_SCAN_STEP_MS));
    }
    if (s_scanning) {
        (void)ble_gap_disc_cancel();
        s_scanning = false;
    }
    size_t count = s_scan_count;
    if (count > max) {
        count = max;
    }
    for (size_t i = 0u; i < count; i++) {
        out[i] = s_scan_devices[i];
    }
    *out_count = count;
    return AKN_OK;
}

static uint8_t adv_channel_map(uint8_t channel)
{
    switch (channel) {
        case NODE_PROTO_BLE_CHANNEL_37:
            return NODE_BLE_ADV_CHAN_37;
        case NODE_PROTO_BLE_CHANNEL_38:
            return NODE_BLE_ADV_CHAN_38;
        case NODE_PROTO_BLE_CHANNEL_39:
            return NODE_BLE_ADV_CHAN_39;
        default:
            return 0u; /* stack default: all three primary advertising channels */
    }
}

static akn_err_t ble_tx_cb(void *ctx, const ble_adv_effective_t *eff, const uint8_t *ad,
                           size_t ad_len)
{
    (void)ctx;
    if (eff == NULL || ad == NULL || ad_len == 0u || ad_len > AKN_BLE_ADV_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (ble_gap_adv_active() != 0) {
        (void)ble_gap_adv_stop();
    }
    if (ble_gap_adv_set_data(ad, (int)ad_len) != 0) {
        return AKN_ERR_IO;
    }
    struct ble_gap_adv_params params;
    memset(&params, 0, sizeof(params));
    params.conn_mode = BLE_GAP_CONN_MODE_NON; /* broadcaster only: never connectable */
    params.disc_mode = BLE_GAP_DISC_MODE_NON; /* never scannable */
    params.itvl_min = eff->itvl_units;
    params.itvl_max = eff->itvl_units;
    params.channel_map = adv_channel_map(s_adv_channel);
    uint8_t own_addr_type = 0u;
    if (ble_hs_id_infer_auto(0, &own_addr_type) != 0) {
        return AKN_ERR_IO;
    }
    /* One interval slot per payload; node_ble_adv_tick rotates the payload. */
    int rc = ble_gap_adv_start(own_addr_type, NULL, (int32_t)eff->interval_ms, &params,
                               gap_event, NULL);
    if (rc == BLE_HS_EALREADY) {
        return AKN_ERR_BUSY;
    }
    if (rc != 0) {
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

static void stop_nimble_adv(void)
{
    if (s_host_started && ble_gap_adv_active() != 0) {
        (void)ble_gap_adv_stop();
    }
}

akn_err_t node_ble_adv_start(const node_ble_adv_start_t *cfg, uint64_t now_us)
{
    if (cfg == NULL || cfg->channel > NODE_PROTO_BLE_CHANNEL_39 ||
        (cfg->channel != NODE_PROTO_BLE_CHANNEL_ALL &&
         (cfg->channel < NODE_PROTO_BLE_CHANNEL_37 || cfg->channel > NODE_PROTO_BLE_CHANNEL_39)) ||
        cfg->mode < (uint8_t)NODE_BLE_ADV_FLOOD || cfg->mode > (uint8_t)NODE_BLE_ADV_EDDYSTONE ||
        cfg->interval_ms < NODE_PROTO_BLE_ADV_MIN_INTERVAL_MS ||
        cfg->interval_ms > NODE_PROTO_BLE_ADV_MAX_INTERVAL_MS ||
        cfg->duration_s < NODE_PROTO_BLE_ADV_MIN_DURATION_S ||
        cfg->duration_s > NODE_PROTO_BLE_ADV_MAX_DURATION_S) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_adv_running) {
        return AKN_ERR_BUSY;
    }
    if (!ensure_host()) {
        return AKN_ERR_STATE;
    }
    ble_spam_cfg_t spam;
    ble_spam_cfg_default(&spam, (ble_spam_mode_t)(cfg->mode - 1u));
    spam.req.interval_ms = cfg->interval_ms;
    spam.req.duration_ms = (uint32_t)cfg->duration_s * 1000u;
    spam.req.burst = AKN_BLE_ADV_MAX_BURST;

    akn_err_t err = ble_spam_ctrl_confirm(&s_ctrl, &spam);
    if (err != AKN_OK) {
        return err == AKN_ERR_INVALID_ARG ? AKN_ERR_INVALID_ARG : AKN_ERR_STATE;
    }
    err = ble_spam_ctrl_start(&s_ctrl, now_us);
    if (err != AKN_OK) {
        (void)ble_spam_ctrl_stop(&s_ctrl, now_us, BLE_SPAM_STOP_USER);
        return err == AKN_ERR_BUSY ? AKN_ERR_BUSY : AKN_ERR_STATE;
    }
    s_adv_channel = cfg->channel;
    s_adv_running = true;
    err = ble_spam_ctrl_tick(&s_ctrl, now_us, ble_tx_cb, NULL);
    if (err != AKN_OK || s_ctrl.state != BLE_SPAM_STATE_RUNNING) {
        stop_nimble_adv();
        s_adv_running = false;
        return err != AKN_OK ? err : AKN_ERR_IO;
    }
    return AKN_OK;
}

void node_ble_adv_stop(uint64_t now_us)
{
    if (s_adv_running) {
        (void)ble_spam_ctrl_stop_user(&s_ctrl, now_us);
        s_adv_running = false;
    }
    stop_nimble_adv();
}

void node_ble_adv_tick(uint64_t now_us)
{
    if (!s_adv_running) {
        return;
    }
    if (s_ctrl.state != BLE_SPAM_STATE_RUNNING) {
        stop_nimble_adv();
        s_adv_running = false;
        return;
    }
    akn_err_t err = ble_spam_ctrl_tick(&s_ctrl, now_us, ble_tx_cb, NULL);
    if (err != AKN_OK || s_ctrl.state != BLE_SPAM_STATE_RUNNING) {
        stop_nimble_adv();
        s_adv_running = false;
    }
}

bool node_ble_adv_active(void)
{
    return s_adv_running;
}

void node_ble_init(void)
{
    s_host_started = false;
    s_scan_count = 0u;
    s_scanning = false;
    s_adv_channel = NODE_PROTO_BLE_CHANNEL_ALL;
    s_adv_running = false;
    memset(&s_scan_devices, 0, sizeof(s_scan_devices));
    ble_spam_ctrl_init(&s_ctrl);
}
