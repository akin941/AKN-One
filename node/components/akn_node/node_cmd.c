/*
 * node_cmd.c — command handler for the ESP-NOW helper node (AKN-0029,
 * ADR-0076). Pure state logic over node_proto + the radio/ESP-NOW ports:
 *   PING -> PONG (uptime)
 *   STATUS_REQ -> STATUS (uptime, channel, tx counters, last error)
 *   SCAN_REQ -> SCAN_RESULT chunks (active scan, <= 32 APs, <= 6 per chunk,
 *               payload <= 235, channel restored before replying)
 *   DEAUTH_REQ -> bounded deauth loop (100..3000 ms, 20..500 ms interval)
 *               -> DEAUTH_DONE (sent/tx_ok/tx_err, reason)
 *   BEACON_START -> beacons on the fixed channel (20..1000 ms interval,
 *               <= 4 SSIDs, auto stop after 60 s) -> ACK; BEACON_STOP -> ACK
 *   BLE_SCAN_REQ -> passive BLE scan (1..5 s, <= 24 devices) -> BLE_SCAN_RESULT
 *               chunks (<= 6 records, payload <= 235, raw AD)
 *   BLE_ADV_START -> non-connectable adv spam (100..1000 ms, <= 60 s) -> ACK;
 *               BLE_ADV_STOP -> ACK (or NOT_RUNNING)
 * Single radio: Wi-Fi commands (SCAN/DEAUTH/BEACON) and BLE commands never run
 * at the same time; the conflicting request is answered with ERROR(BUSY).
 * Every error is answered with ERROR (code); unserialized requests with BUSY.
 * Channel handling: the node saves its control channel, tunes to the
 * operation channel and restores the control channel when the run ends, so
 * the next ESP-NOW exchange is on the control channel (ESP-NOW shares the
 * Wi-Fi radio/channel).
 */
#include "node_cmd.h"

#include <string.h>

#include "akn_err.h"
#include "node_espnow.h"
#include "node_ble.h"
#include "node_ir.h"
#include "node_nfc.h"
#include "node_pmkid.h"
#include "node_proto.h"
#include "node_radio.h"

#define NODE_BEACON_INTERVAL_TU 100u
#define NODE_SCAN_STARTS_MAX    32u

static uint8_t s_node_id;
static uint8_t s_last_error;
static uint8_t s_reply_mac[6];
static bool s_has_reply_mac;

void node_cmd_set_reply_peer(const uint8_t mac[6])
{
    if (mac == NULL) {
        s_has_reply_mac = false;
        return;
    }
    memcpy(s_reply_mac, mac, 6u);
    s_has_reply_mac = true;
}

static bool s_deauth_active;
static node_deauth_req_t s_deauth;
static uint16_t s_deauth_seq;
static uint8_t s_prev_channel;
static uint64_t s_deauth_deadline_us;
static uint64_t s_deauth_next_us;
static uint32_t s_op_sent;
static uint32_t s_op_tx_ok;
static uint32_t s_op_tx_err;

static bool s_beacon_active;
static node_beacon_start_t s_beacon;
static uint8_t s_beacon_idx;
static uint64_t s_beacon_deadline_us;
static uint64_t s_beacon_next_us;

static void send_buf(const uint8_t *frame, size_t len)
{
    if (len == 0u) {
        return;
    }
    /* Reply to the sender of the request (AKN-0039 fix): the S3 does not
     * deliver ESP-NOW broadcast frames to its receive callback, so a reply
     * sent to ff:ff:.. would never reach it. */
    if (s_has_reply_mac) {
        (void)node_espnow_send_to(s_reply_mac, frame, len);
    } else {
        (void)node_espnow_send(frame, len);
    }
}

static void send_ack(uint16_t seq, uint8_t acked_type, uint8_t status)
{
    node_ack_t ack = {.acked_type = acked_type, .status = status};
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_ack(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, s_node_id, seq, &ack);
    send_buf(frame, n);
}

static void send_error(uint16_t seq, node_err_code_t code)
{
    s_last_error = (uint8_t)code;
    node_error_t msg = {.code = (uint16_t)code};
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_error(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, s_node_id, seq, &msg);
    send_buf(frame, n);
}

static void handle_ping(const node_frame_t *f, uint64_t now_us)
{
    if (f->payload_len != 0u) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    node_pong_t pong = {.uptime_ms = (uint32_t)(now_us / 1000u)};
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_pong(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, s_node_id, f->seq, &pong);
    send_buf(frame, n);
}

static void handle_status_req(const node_frame_t *f, uint64_t now_us)
{
    if (f->payload_len != 0u) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    node_radio_stats_t st;
    node_radio_stats(&st);
    node_status_t msg = {
        .uptime_ms = (uint32_t)(now_us / 1000u),
        .channel = node_radio_channel(),
        .last_error = s_last_error,
        .tx_ok = st.tx_ok,
        .tx_err = st.tx_err,
    };
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_status(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, s_node_id, f->seq, &msg);
    send_buf(frame, n);
}

static void handle_scan_req(const node_frame_t *f)
{
    if (f->payload_len != 0u) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    if (s_deauth_active || s_beacon_active || node_ble_adv_active() || node_pmkid_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    node_radio_ap_t aps[NODE_PROTO_SCAN_MAX_APS];
    size_t count = 0u;
    akn_err_t err = node_radio_scan(aps, NODE_PROTO_SCAN_MAX_APS, &count);
    if (err != AKN_OK) {
        send_error(f->seq, NODE_ERR_RADIO);
        return;
    }
    if (count > NODE_PROTO_SCAN_MAX_APS) {
        count = NODE_PROTO_SCAN_MAX_APS;
    }

    /* Greedy packing: <= 6 records and payload <= NODE_PROTO_MAX_PAYLOAD per chunk. */
    uint8_t starts[NODE_SCAN_STARTS_MAX];
    uint8_t counts[NODE_SCAN_STARTS_MAX];
    uint8_t total = 0u;
    size_t i = 0u;
    while (i < count) {
        size_t payload = 3u;
        size_t start = i;
        uint8_t c = 0u;
        while (i < count && c < NODE_PROTO_SCAN_CHUNK_APS) {
            size_t rec = 10u + (size_t)aps[i].ssid_len;
            if (payload + rec > NODE_PROTO_MAX_PAYLOAD) {
                break;
            }
            payload += rec;
            c++;
            i++;
        }
        if (c == 0u) {
            break; /* a single record always fits; defensive */
        }
        starts[total] = (uint8_t)start;
        counts[total] = c;
        total++;
    }
    if (count == 0u) {
        starts[0] = 0u;
        counts[0] = 0u;
        total = 1u;
    }

    for (uint8_t c = 0u; c < total; c++) {
        node_scan_result_t res;
        memset(&res, 0, sizeof(res));
        res.chunk_idx = c;
        res.chunk_total = total;
        res.count = counts[c];
        for (uint8_t j = 0u; j < counts[c]; j++) {
            const node_radio_ap_t *src = &aps[(size_t)starts[c] + (size_t)j];
            node_scan_ap_t *dst = &res.aps[j];
            memcpy(dst->bssid, src->bssid, 6u);
            dst->channel = src->channel;
            dst->rssi = src->rssi;
            dst->flags = src->flags;
            dst->ssid_len = src->ssid_len;
            if (src->ssid_len > 0u) {
                memcpy(dst->ssid, src->ssid, (size_t)src->ssid_len);
            }
        }
        uint8_t frame[NODE_PROTO_MAX_FRAME];
        size_t n = node_encode_scan_result(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, s_node_id,
                                           f->seq, &res);
        send_buf(frame, n);
    }
}

static void finish_deauth(void)
{
    s_deauth_active = false;
    (void)node_radio_set_channel(s_prev_channel);
    node_deauth_done_t done = {
        .sent = s_op_sent,
        .tx_ok = s_op_tx_ok,
        .tx_err = s_op_tx_err,
        .reason = (uint8_t)NODE_DEAUTH_DONE_COMPLETED,
    };
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_deauth_done(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, s_node_id,
                                       s_deauth_seq, &done);
    send_buf(frame, n);
}

static void handle_deauth_req(const node_frame_t *f, uint64_t now_us)
{
    if (s_deauth_active || s_beacon_active || node_ble_adv_active() || node_pmkid_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    node_deauth_req_t req;
    akn_err_t err = node_decode_deauth_req(f, &req);
    if (err != AKN_OK) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    uint8_t prev = node_radio_channel();
    if (prev == 0u) {
        send_error(f->seq, NODE_ERR_RADIO);
        return;
    }
    err = node_radio_set_channel(req.channel);
    if (err != AKN_OK) {
        send_error(f->seq, NODE_ERR_RADIO);
        return;
    }
    s_prev_channel = prev;
    s_deauth = req;
    s_deauth_seq = f->seq;
    s_op_sent = 0u;
    s_op_tx_ok = 0u;
    s_op_tx_err = 0u;
    s_deauth_next_us = now_us;
    s_deauth_deadline_us = now_us + (uint64_t)req.duration_ms * 1000u;
    s_deauth_active = true;
}

static void finish_beacon(bool notify_stop, uint16_t seq)
{
    s_beacon_active = false;
    (void)node_radio_set_channel(s_prev_channel);
    if (notify_stop) {
        send_ack(seq, (uint8_t)NODE_MSG_BEACON_STOP, (uint8_t)NODE_ERR_NONE);
    }
}

static void handle_beacon_start(const node_frame_t *f, uint64_t now_us)
{
    if (s_deauth_active || s_beacon_active || node_ble_adv_active() || node_pmkid_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    node_beacon_start_t req;
    akn_err_t err = node_decode_beacon_start(f, &req);
    if (err != AKN_OK) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    uint8_t prev = node_radio_channel();
    if (prev == 0u) {
        send_error(f->seq, NODE_ERR_RADIO);
        return;
    }
    err = node_radio_set_channel(req.channel);
    if (err != AKN_OK) {
        send_error(f->seq, NODE_ERR_RADIO);
        return;
    }
    s_prev_channel = prev;
    s_beacon = req;
    s_beacon_idx = 0u;
    s_op_sent = 0u;
    s_op_tx_ok = 0u;
    s_op_tx_err = 0u;
    s_beacon_next_us = now_us;
    s_beacon_deadline_us = now_us + (uint64_t)NODE_PROTO_BEACON_MAX_DURATION_MS * 1000u;
    s_beacon_active = true;
    send_ack(f->seq, (uint8_t)NODE_MSG_BEACON_START, (uint8_t)NODE_ERR_NONE);
}

static void handle_beacon_stop(const node_frame_t *f)
{
    if (f->payload_len != 0u) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    if (!s_beacon_active) {
        send_ack(f->seq, (uint8_t)NODE_MSG_BEACON_STOP, (uint8_t)NODE_ERR_NOT_RUNNING);
        return;
    }
    finish_beacon(true, f->seq);
}

static node_err_code_t ble_err_code(akn_err_t err)
{
    if (err == AKN_ERR_BUSY) {
        return NODE_ERR_BUSY;
    }
    if (err == AKN_ERR_INVALID_ARG) {
        return NODE_ERR_INVALID_ARG;
    }
    return NODE_ERR_RADIO;
}

static void handle_ble_scan_req(const node_frame_t *f)
{
    node_ble_scan_req_t req;
    if (node_decode_ble_scan_req(f, &req) != AKN_OK) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    if (s_deauth_active || s_beacon_active || node_ble_adv_active() || node_pmkid_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    node_ble_device_t devs[NODE_PROTO_BLE_SCAN_MAX_DEVICES];
    size_t count = 0u;
    akn_err_t err = node_ble_scan(req.duration_s, devs, NODE_PROTO_BLE_SCAN_MAX_DEVICES, &count);
    if (err != AKN_OK) {
        send_error(f->seq, ble_err_code(err));
        return;
    }
    if (count > NODE_PROTO_BLE_SCAN_MAX_DEVICES) {
        count = NODE_PROTO_BLE_SCAN_MAX_DEVICES;
    }
    /* Greedy packing: <= 6 records and payload <= NODE_PROTO_MAX_PAYLOAD per chunk. */
    uint8_t starts[NODE_PROTO_BLE_SCAN_MAX_DEVICES];
    uint8_t counts[NODE_PROTO_BLE_SCAN_MAX_DEVICES];
    uint8_t total = 0u;
    size_t i = 0u;
    while (i < count) {
        size_t payload = 3u;
        size_t start = i;
        uint8_t c = 0u;
        while (i < count && c < NODE_PROTO_BLE_SCAN_CHUNK_RECORDS) {
            size_t rec = 9u + (size_t)devs[i].adv_len;
            if (payload + rec > NODE_PROTO_MAX_PAYLOAD) {
                break;
            }
            payload += rec;
            c++;
            i++;
        }
        if (c == 0u) {
            break; /* a single record always fits; defensive */
        }
        starts[total] = (uint8_t)start;
        counts[total] = c;
        total++;
    }
    if (count == 0u) {
        starts[0] = 0u;
        counts[0] = 0u;
        total = 1u;
    }
    for (uint8_t c = 0u; c < total; c++) {
        node_ble_scan_result_t res;
        memset(&res, 0, sizeof(res));
        res.chunk_idx = c;
        res.chunk_total = total;
        res.count = counts[c];
        for (uint8_t j = 0u; j < counts[c]; j++) {
            res.devices[j] = devs[(size_t)starts[c] + (size_t)j];
        }
        uint8_t frame[NODE_PROTO_MAX_FRAME];
        size_t n = node_encode_ble_scan_result(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY,
                                               s_node_id, f->seq, &res);
        send_buf(frame, n);
    }
}

static void handle_ble_adv_start(const node_frame_t *f, uint64_t now_us)
{
    node_ble_adv_start_t req;
    if (node_decode_ble_adv_start(f, &req) != AKN_OK) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    if (s_deauth_active || s_beacon_active || node_pmkid_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    akn_err_t err = node_ble_adv_start(&req, now_us);
    if (err != AKN_OK) {
        send_error(f->seq, ble_err_code(err));
        return;
    }
    send_ack(f->seq, (uint8_t)NODE_MSG_BLE_ADV_START, (uint8_t)NODE_ERR_NONE);
}

static void handle_ble_adv_stop(const node_frame_t *f, uint64_t now_us)
{
    if (f->payload_len != 0u) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    if (s_deauth_active || s_beacon_active || node_pmkid_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    if (!node_ble_adv_active()) {
        send_ack(f->seq, (uint8_t)NODE_MSG_BLE_ADV_STOP, (uint8_t)NODE_ERR_NOT_RUNNING);
        return;
    }
    node_ble_adv_stop(now_us);
    send_ack(f->seq, (uint8_t)NODE_MSG_BLE_ADV_STOP, (uint8_t)NODE_ERR_NONE);
}

static void handle_pmkid_start(const node_frame_t *f, uint64_t now_us)
{
    node_pmkid_start_t req;
    if (node_decode_pmkid_start(f, &req) != AKN_OK) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    if (s_deauth_active || s_beacon_active || node_ble_adv_active() || node_pmkid_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    akn_err_t err = node_pmkid_start(&req, f->seq, s_node_id, now_us);
    if (err != AKN_OK) {
        send_error(f->seq, err == AKN_ERR_INVALID_ARG ? NODE_ERR_INVALID_ARG : NODE_ERR_RADIO);
        return;
    }
    /* ACK goes out on the control channel; the capture channel is tuned next tick. */
    send_ack(f->seq, (uint8_t)NODE_MSG_PMKID_START, (uint8_t)NODE_ERR_NONE);
}

static void handle_pmkid_stop(const node_frame_t *f, uint64_t now_us)
{
    if (f->payload_len != 0u) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    if (s_deauth_active || s_beacon_active || node_ble_adv_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    if (!node_pmkid_active()) {
        send_ack(f->seq, (uint8_t)NODE_MSG_PMKID_STOP, (uint8_t)NODE_ERR_NOT_RUNNING);
        return;
    }
    (void)node_pmkid_stop(now_us, f->seq);
}

static bool radio_op_active(void)
{
    return s_deauth_active || s_beacon_active || node_ble_adv_active() || node_pmkid_active();
}

static void send_nfc_result(const node_frame_t *f, const node_nfc_tag_t *tag)
{
    uint8_t rec[NODE_PROTO_NFC_RECORD_MAX];
    size_t rec_len = node_nfc_record_encode(tag, rec);
    if (rec_len == 0u) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    uint8_t total = (uint8_t)((rec_len + NODE_PROTO_NFC_CHUNK_DATA_MAX - 1u) /
                              NODE_PROTO_NFC_CHUNK_DATA_MAX);
    if (total == 0u) {
        total = 1u;
    }
    for (uint8_t idx = 0u; idx < total; idx++) {
        node_nfc_result_t res;
        memset(&res, 0, sizeof res);
        res.chunk_idx = idx;
        res.chunk_total = total;
        res.total_len = (uint16_t)rec_len;
        size_t off = (size_t)idx * NODE_PROTO_NFC_CHUNK_DATA_MAX;
        size_t n = rec_len - off;
        if (n > NODE_PROTO_NFC_CHUNK_DATA_MAX) {
            n = NODE_PROTO_NFC_CHUNK_DATA_MAX;
        }
        res.data_len = (uint8_t)n;
        memcpy(res.data, &rec[off], n);
        uint8_t frame[NODE_PROTO_MAX_FRAME];
        size_t flen = node_encode_nfc_result(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY,
                                             s_node_id, f->seq, &res);
        send_buf(frame, flen);
    }
}

static void handle_nfc_req(const node_frame_t *f)
{
    node_nfc_req_t req;
    if (node_decode_nfc_req(f, &req) != AKN_OK) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    if (radio_op_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    node_nfc_tag_t tag;
    akn_err_t err = node_nfc_read(req.timeout_s, &tag);
    if (err != AKN_OK) {
        send_error(f->seq, err == AKN_ERR_INVALID_ARG ? NODE_ERR_INVALID_ARG : NODE_ERR_RADIO);
        return;
    }
    send_nfc_result(f, &tag);
}

static void handle_ir_capture_req(const node_frame_t *f)
{
    node_ir_capture_req_t req;
    if (node_decode_ir_capture_req(f, &req) != AKN_OK) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    if (radio_op_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    node_ir_capture_result_t res;
    akn_err_t err = node_ir_capture(req.duration_s, &res);
    if (err != AKN_OK) {
        send_error(f->seq, err == AKN_ERR_INVALID_ARG ? NODE_ERR_INVALID_ARG : NODE_ERR_RADIO);
        return;
    }
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_ir_capture_result(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY,
                                             s_node_id, f->seq, &res);
    send_buf(frame, n);
}

static void handle_ir_send_req(const node_frame_t *f)
{
    node_ir_send_req_t req;
    if (node_decode_ir_send_req(f, &req) != AKN_OK) {
        send_error(f->seq, NODE_ERR_INVALID_ARG);
        return;
    }
    if (radio_op_active()) {
        send_error(f->seq, NODE_ERR_BUSY);
        return;
    }
    akn_err_t err = node_ir_send(&req);
    if (err != AKN_OK) {
        send_error(f->seq, err == AKN_ERR_INVALID_ARG ? NODE_ERR_INVALID_ARG : NODE_ERR_RADIO);
        return;
    }
    send_ack(f->seq, (uint8_t)NODE_MSG_IR_SEND_REQ, (uint8_t)NODE_ERR_NONE);
}

void node_cmd_init(uint8_t node_id)
{
    s_node_id = node_id;
    s_last_error = (uint8_t)NODE_ERR_NONE;
    s_deauth_active = false;
    s_beacon_active = false;
    s_op_sent = 0u;
    s_op_tx_ok = 0u;
    s_op_tx_err = 0u;
    memset(&s_deauth, 0, sizeof(s_deauth));
    memset(&s_beacon, 0, sizeof(s_beacon));
    node_ble_init();
    node_pmkid_init();
    node_nfc_init();
    node_ir_init();
}

void node_cmd_handle_frame(const uint8_t *data, size_t len, uint64_t now_us)
{
    if (data == NULL || len == 0u) {
        return;
    }
    node_frame_t f;
    if (node_frame_decode(data, len, &f) != AKN_OK) {
        return; /* corrupt/bad frames are dropped, never answered */
    }
    if (f.node_id != 0u && f.node_id != s_node_id) {
        return; /* addressed to another node */
    }
    switch (f.type) {
        case NODE_MSG_PING:
            handle_ping(&f, now_us);
            break;
        case NODE_MSG_STATUS_REQ:
            handle_status_req(&f, now_us);
            break;
        case NODE_MSG_SCAN_REQ:
            handle_scan_req(&f);
            break;
        case NODE_MSG_DEAUTH_REQ:
            handle_deauth_req(&f, now_us);
            break;
        case NODE_MSG_BEACON_START:
            handle_beacon_start(&f, now_us);
            break;
        case NODE_MSG_BEACON_STOP:
            handle_beacon_stop(&f);
            break;
        case NODE_MSG_BLE_SCAN_REQ:
            handle_ble_scan_req(&f);
            break;
        case NODE_MSG_BLE_ADV_START:
            handle_ble_adv_start(&f, now_us);
            break;
        case NODE_MSG_BLE_ADV_STOP:
            handle_ble_adv_stop(&f, now_us);
            break;
        case NODE_MSG_PMKID_START:
            handle_pmkid_start(&f, now_us);
            break;
        case NODE_MSG_PMKID_STOP:
            handle_pmkid_stop(&f, now_us);
            break;
        case NODE_MSG_NFC_REQ:
            handle_nfc_req(&f);
            break;
        case NODE_MSG_IR_CAPTURE_REQ:
            handle_ir_capture_req(&f);
            break;
        case NODE_MSG_IR_SEND_REQ:
            handle_ir_send_req(&f);
            break;
        case NODE_MSG_PONG:
        case NODE_MSG_STATUS:
        case NODE_MSG_SCAN_RESULT:
        case NODE_MSG_DEAUTH_DONE:
        case NODE_MSG_ACK:
        case NODE_MSG_ERROR:
        case NODE_MSG_BLE_SCAN_RESULT:
        case NODE_MSG_PMKID_RESULT:
        case NODE_MSG_PMKID_DONE:
        case NODE_MSG_NFC_RESULT:
        case NODE_MSG_IR_CAPTURE_RESULT:
        default:
            /* Replies/acks are not commands for the node; ignore silently. */
            break;
    }
}

void node_cmd_tick(uint64_t now_us)
{
    if (s_deauth_active) {
        if (now_us >= s_deauth_deadline_us) {
            finish_deauth();
        } else if (now_us >= s_deauth_next_us) {
            akn_err_t err =
                node_radio_send_deauth(s_deauth.bssid, s_deauth.client, s_deauth.broadcast,
                                       s_deauth.channel, s_deauth.reason);
            s_op_sent++;
            if (err == AKN_OK) {
                s_op_tx_ok++;
            } else {
                s_op_tx_err++;
                s_last_error = (uint8_t)NODE_ERR_RADIO;
            }
            s_deauth_next_us = now_us + (uint64_t)s_deauth.interval_ms * 1000u;
        }
    }
    if (s_beacon_active) {
        if (now_us >= s_beacon_deadline_us) {
            finish_beacon(false, 0u);
        } else if (now_us >= s_beacon_next_us) {
            uint8_t idx = s_beacon_idx;
            if (idx >= s_beacon.ssid_count) {
                idx = 0u;
            }
            uint8_t bssid[6] = {0x02u, 0x41u, 0x4Bu, 0x4Eu, 0x00u, idx};
            akn_err_t err =
                node_radio_send_beacon(bssid, s_beacon.ssids[idx], s_beacon.ssid_len[idx],
                                       s_beacon.channel, (uint16_t)NODE_BEACON_INTERVAL_TU);
            s_op_sent++;
            if (err == AKN_OK) {
                s_op_tx_ok++;
            } else {
                s_op_tx_err++;
                s_last_error = (uint8_t)NODE_ERR_RADIO;
            }
            uint8_t next = (uint8_t)(idx + 1u);
            if (next >= s_beacon.ssid_count) {
                next = 0u;
            }
            s_beacon_idx = next;
            s_beacon_next_us = now_us + (uint64_t)s_beacon.interval_ms * 1000u;
        }
    }
    node_ble_adv_tick(now_us);
    node_pmkid_tick(now_us);
}

bool node_cmd_busy(void)
{
    return s_deauth_active || s_beacon_active || node_ble_adv_active() || node_pmkid_active();
}
