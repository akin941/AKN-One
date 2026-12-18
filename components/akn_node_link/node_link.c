/*
 * node_link.c — pure AKN main-side Node Link core (TASKS.md AKN-0030,
 * ADR-0077). Pure state machines over node_proto; no ESP-IDF header, no
 * clock, no radio call. See node_link.h for the state model.
 */
#include "node_link.h"

#include <string.h>

#define US_PER_MS 1000u

static uint64_t ms_to_us(uint32_t ms)
{
    return (uint64_t)ms * (uint64_t)US_PER_MS;
}

static uint16_t next_seq(node_link_t *l)
{
    l->next_seq = (uint16_t)(l->next_seq + 1u);
    if (l->next_seq == 0u) {
        l->next_seq = 1u;
    }
    return l->next_seq;
}

/* ---- outbound queue --------------------------------------------------------------------- */

static void tx_push(node_link_t *l, const uint8_t *dst_mac, const uint8_t *frame, size_t len)
{
    if (l == NULL || frame == NULL || len == 0u || len > NODE_PROTO_MAX_FRAME) {
        return;
    }
    if (l->tx_count >= NODE_LINK_TX_QUEUE_LEN) {
        l->send_errors++;
        return;
    }
    size_t idx = (l->tx_head + l->tx_count) % NODE_LINK_TX_QUEUE_LEN;
    node_link_tx_item_t *it = &l->txq[idx];
    memset(it, 0, sizeof(*it));
    it->len = len;
    memcpy(it->data, frame, len);
    it->has_dst = dst_mac != NULL;
    if (dst_mac != NULL) {
        memcpy(it->dst, dst_mac, 6u);
    }
    l->tx_count++;
}

static void tx_flush(node_link_t *l)
{
    while (l->tx_count > 0u) {
        node_link_tx_item_t *it = &l->txq[l->tx_head];
        akn_err_t err = AKN_ERR_STATE;
        if (l->send != NULL) {
            err = l->send(l->send_ctx, it->has_dst ? it->dst : NULL, it->data, it->len);
        }
        if (err == AKN_OK) {
            l->tx_frames++;
        } else {
            l->send_errors++;
        }
        l->tx_head = (l->tx_head + 1u) % NODE_LINK_TX_QUEUE_LEN;
        l->tx_count--;
    }
}

static void clear_tx(node_link_t *l)
{
    l->tx_head = 0u;
    l->tx_count = 0u;
}

static void set_pending(node_link_t *l, const uint8_t *dst_mac, const uint8_t *frame, size_t len)
{
    l->pending_len = 0u;
    l->pending_has_dst = false;
    if (frame == NULL || len == 0u || len > NODE_PROTO_MAX_FRAME) {
        return;
    }
    if (dst_mac != NULL) {
        memcpy(l->pending_dst, dst_mac, 6u);
        l->pending_has_dst = true;
    }
    memcpy(l->pending_frame, frame, len);
    l->pending_len = len;
}

static void resend_pending(node_link_t *l)
{
    if (l->pending_len == 0u) {
        return;
    }
    tx_push(l, l->pending_has_dst ? l->pending_dst : NULL, l->pending_frame, l->pending_len);
    tx_flush(l);
}

static void flush_pending(node_link_t *l)
{
    if (l->pending_len == 0u) {
        return;
    }
    tx_push(l, l->pending_has_dst ? l->pending_dst : NULL, l->pending_frame, l->pending_len);
    tx_flush(l);
}

/* ---- state helpers ---------------------------------------------------------------------- */

static void finish(node_link_t *l, node_link_done_t done, node_link_stop_reason_t reason)
{
    l->state = NODE_LINK_STATE_IDLE;
    l->done = done;
    l->stop_reason = reason;
    l->pending_len = 0u;
    l->pending_has_dst = false;
    l->deadline_us = 0u;
    l->attempt_deadline_us = 0u;
    l->retries_left = 0u;
}

static void finish_local_error(node_link_t *l, akn_err_t err)
{
    l->node_error = (uint16_t)NODE_ERR_NONE;
    l->last_err = err;
    finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
}

static bool is_busy(const node_link_t *l)
{
    return l->state != NODE_LINK_STATE_IDLE;
}

static node_link_node_t *find_node(node_link_t *l, uint16_t node_id)
{
    for (size_t i = 0u; i < NODE_LINK_MAX_NODES; i++) {
        if (l->nodes[i].used && l->nodes[i].node_id == node_id) {
            return &l->nodes[i];
        }
    }
    return NULL;
}

static node_link_node_t *touch_node(node_link_t *l, uint16_t node_id, const uint8_t *src_mac,
                                    uint64_t now_us, int8_t rssi, bool has_rssi)
{
    if (node_id == 0u) {
        return NULL;
    }
    node_link_node_t *n = find_node(l, node_id);
    if (n == NULL) {
        if (l->node_count >= NODE_LINK_MAX_NODES) {
            return NULL;
        }
        for (size_t i = 0u; i < NODE_LINK_MAX_NODES; i++) {
            if (!l->nodes[i].used) {
                n = &l->nodes[i];
                break;
            }
        }
        if (n == NULL) {
            return NULL;
        }
        memset(n, 0, sizeof(*n));
        n->used = true;
        n->node_id = node_id;
        l->node_count++;
    }
    if (src_mac != NULL) {
        memcpy(n->mac, src_mac, 6u);
        n->has_mac = true;
    }
    n->last_seen_us = now_us;
    if (has_rssi) {
        n->has_rssi = true;
        n->rssi = rssi;
    }
    return n;
}

static void select_target(node_link_t *l, uint16_t node_id)
{
    l->target_node = node_id;
    l->has_target_mac = false;
    memset(l->target_mac, 0, sizeof(l->target_mac));
    const node_link_node_t *n = node_link_find(l, node_id);
    if (n != NULL && n->has_mac) {
        memcpy(l->target_mac, n->mac, 6u);
        l->has_target_mac = true;
    }
}

static void arm_request(node_link_t *l, node_link_state_t state, uint32_t timeout_ms,
                        uint8_t retries)
{
    l->state = state;
    l->done = NODE_LINK_DONE_NONE;
    l->stop_reason = NODE_LINK_STOP_NONE;
    l->last_err = AKN_OK;
    l->node_error = (uint16_t)NODE_ERR_NONE;
    l->attempt_timeout_ms = timeout_ms;
    l->retries_left = retries;
    l->attempts = 1u;
}

/* ---- config validation ------------------------------------------------------------------ */

akn_err_t node_link_validate_deauth(const node_link_deauth_cfg_t *cfg)
{
    if (cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    node_deauth_req_t req;
    memset(&req, 0, sizeof(req));
    memcpy(req.bssid, cfg->bssid, 6u);
    memcpy(req.client, cfg->client, 6u);
    req.broadcast = cfg->broadcast;
    req.channel = cfg->channel;
    req.reason = cfg->reason;
    req.duration_ms = cfg->duration_ms;
    req.interval_ms = cfg->interval_ms;
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_deauth_req(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, 1u, 1u, &req);
    return n == 0u ? AKN_ERR_INVALID_ARG : AKN_OK;
}

akn_err_t node_link_validate_beacon(const node_link_beacon_cfg_t *cfg)
{
    if (cfg == NULL || cfg->ssid_len > NODE_PROTO_SSID_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (cfg->duration_ms < NODE_LINK_BEACON_MIN_DURATION_MS ||
        cfg->duration_ms > NODE_LINK_BEACON_MAX_DURATION_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    node_beacon_start_t req;
    memset(&req, 0, sizeof(req));
    req.channel = cfg->channel;
    req.interval_ms = cfg->interval_ms;
    req.ssid_count = 1u;
    req.ssid_len[0] = cfg->ssid_len;
    if (cfg->ssid_len > 0u) {
        memcpy(req.ssids[0], cfg->ssid, (size_t)cfg->ssid_len);
    }
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_beacon_start(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, 1u, 1u, &req);
    return n == 0u ? AKN_ERR_INVALID_ARG : AKN_OK;
}

/* ---- public: init ----------------------------------------------------------------------- */

void node_link_init(node_link_t *l, node_link_send_fn send, void *ctx)
{
    if (l == NULL) {
        return;
    }
    memset(l, 0, sizeof(*l));
    l->send = send;
    l->send_ctx = ctx;
    l->state = NODE_LINK_STATE_IDLE;
    l->done = NODE_LINK_DONE_NONE;
    l->stop_reason = NODE_LINK_STOP_NONE;
    l->last_err = AKN_OK;
}

/* ---- public: operations ---------------------------------------------------------------- */

akn_err_t node_link_discover(node_link_t *l, uint64_t now_us, uint32_t window_ms)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (is_busy(l)) {
        return AKN_ERR_BUSY;
    }
    if (window_ms < NODE_LINK_DISCOVER_MIN_WINDOW_MS ||
        window_ms > NODE_LINK_DISCOVER_MAX_WINDOW_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(l->nodes, 0, sizeof(l->nodes));
    l->node_count = 0u;
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_ping(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, 0u, seq);
    if (n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    l->seq = seq;
    l->target_node = 0u;
    l->has_target_mac = false;
    l->op_start_us = now_us;
    l->window_ms = window_ms;
    l->deadline_us = now_us + ms_to_us(window_ms);
    arm_request(l, NODE_LINK_STATE_DISCOVER, NODE_LINK_REPLY_TIMEOUT_MS, NODE_LINK_MAX_RETRIES);
    l->attempt_deadline_us = now_us + ms_to_us(NODE_LINK_REPLY_TIMEOUT_MS);
    set_pending(l, NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

static akn_err_t begin_single(node_link_t *l, uint64_t now_us, uint16_t node_id,
                              node_link_state_t state, uint8_t msg_type)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (is_busy(l)) {
        return AKN_ERR_BUSY;
    }
    if (node_id == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = 0u;
    switch (msg_type) {
        case NODE_MSG_PING:
            n = node_encode_ping(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id, seq);
            break;
        case NODE_MSG_STATUS_REQ:
            n = node_encode_status_req(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id, seq);
            break;
        case NODE_MSG_SCAN_REQ:
            n = node_encode_scan_req(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id, seq);
            break;
        default:
            return AKN_ERR_INVALID_ARG;
    }
    if (n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    select_target(l, node_id);
    l->seq = seq;
    l->op_start_us = now_us;
    uint32_t timeout = state == NODE_LINK_STATE_SCAN ? NODE_LINK_SCAN_REPLY_TIMEOUT_MS
                                                     : NODE_LINK_REPLY_TIMEOUT_MS;
    uint8_t retries = state == NODE_LINK_STATE_SCAN ? 1u : NODE_LINK_MAX_RETRIES;
    arm_request(l, state, timeout, retries);
    l->attempt_deadline_us = now_us + ms_to_us(timeout);
    l->deadline_us = state == NODE_LINK_STATE_SCAN ? now_us + ms_to_us(NODE_LINK_SCAN_WINDOW_MS)
                                                   : 0u;
    if (state == NODE_LINK_STATE_PING) {
        l->has_pong = false;
    } else if (state == NODE_LINK_STATE_STATUS) {
        l->has_status = false;
    } else if (state == NODE_LINK_STATE_SCAN) {
        memset(&l->scan, 0, sizeof(l->scan));
    }
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

akn_err_t node_link_ping(node_link_t *l, uint64_t now_us, uint16_t node_id)
{
    return begin_single(l, now_us, node_id, NODE_LINK_STATE_PING, NODE_MSG_PING);
}

akn_err_t node_link_status(node_link_t *l, uint64_t now_us, uint16_t node_id)
{
    return begin_single(l, now_us, node_id, NODE_LINK_STATE_STATUS, NODE_MSG_STATUS_REQ);
}

akn_err_t node_link_scan(node_link_t *l, uint64_t now_us, uint16_t node_id)
{
    return begin_single(l, now_us, node_id, NODE_LINK_STATE_SCAN, NODE_MSG_SCAN_REQ);
}

akn_err_t node_link_deauth(node_link_t *l, uint64_t now_us, uint16_t node_id,
                           const node_link_deauth_cfg_t *cfg)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (is_busy(l)) {
        return AKN_ERR_BUSY;
    }
    if (node_id == 0u || node_link_validate_deauth(cfg) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    node_deauth_req_t req;
    memset(&req, 0, sizeof(req));
    memcpy(req.bssid, cfg->bssid, 6u);
    memcpy(req.client, cfg->client, 6u);
    req.broadcast = cfg->broadcast;
    req.channel = cfg->channel;
    req.reason = cfg->reason;
    req.duration_ms = cfg->duration_ms;
    req.interval_ms = cfg->interval_ms;
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_deauth_req(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id, seq, &req);
    if (n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    select_target(l, node_id);
    l->seq = seq;
    l->deauth_cfg = *cfg;
    l->has_deauth_done = false;
    memset(&l->deauth_done, 0, sizeof(l->deauth_done));
    l->op_start_us = now_us;
    uint32_t timeout_ms = (uint32_t)cfg->duration_ms + NODE_LINK_DEAUTH_TIMEOUT_MARGIN_MS;
    arm_request(l, NODE_LINK_STATE_DEAUTH, timeout_ms, 0u);
    l->deadline_us = now_us + ms_to_us(timeout_ms);
    l->attempt_deadline_us = l->deadline_us;
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

akn_err_t node_link_beacon_start(node_link_t *l, uint64_t now_us, uint16_t node_id,
                                 const node_link_beacon_cfg_t *cfg)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (is_busy(l)) {
        return AKN_ERR_BUSY;
    }
    if (node_id == 0u || node_link_validate_beacon(cfg) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    node_beacon_start_t req;
    memset(&req, 0, sizeof(req));
    req.channel = cfg->channel;
    req.interval_ms = cfg->interval_ms;
    req.ssid_count = 1u;
    req.ssid_len[0] = cfg->ssid_len;
    if (cfg->ssid_len > 0u) {
        memcpy(req.ssids[0], cfg->ssid, (size_t)cfg->ssid_len);
    }
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_beacon_start(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id, seq, &req);
    if (n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    select_target(l, node_id);
    l->seq = seq;
    l->beacon_cfg = *cfg;
    memset(l->beacon_cfg.ssid, 0, sizeof(l->beacon_cfg.ssid));
    if (cfg->ssid_len > 0u) {
        memcpy(l->beacon_cfg.ssid, cfg->ssid, (size_t)cfg->ssid_len);
    }
    l->beacon_stop_reason = NODE_LINK_STOP_NONE;
    l->beacon_auto_stopped = false;
    l->op_start_us = now_us;
    arm_request(l, NODE_LINK_STATE_BEACON_START, NODE_LINK_REPLY_TIMEOUT_MS,
                NODE_LINK_MAX_RETRIES);
    l->attempt_deadline_us = now_us + ms_to_us(NODE_LINK_REPLY_TIMEOUT_MS);
    l->deadline_us = 0u;
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

static akn_err_t start_beacon_stop(node_link_t *l, uint64_t now_us,
                                   node_link_stop_reason_t reason)
{
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_beacon_stop(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, l->target_node, seq);
    if (n == 0u) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return AKN_ERR_INVALID_ARG;
    }
    l->seq = seq;
    l->beacon_stop_reason = reason;
    l->op_start_us = now_us;
    arm_request(l, NODE_LINK_STATE_BEACON_STOP, NODE_LINK_REPLY_TIMEOUT_MS,
                NODE_LINK_MAX_RETRIES);
    l->attempt_deadline_us = now_us + ms_to_us(NODE_LINK_REPLY_TIMEOUT_MS);
    l->deadline_us = 0u;
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

akn_err_t node_link_beacon_stop(node_link_t *l, uint64_t now_us)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (l->state != NODE_LINK_STATE_BEACON_ACTIVE) {
        return AKN_ERR_STATE;
    }
    return start_beacon_stop(l, now_us, NODE_LINK_STOP_USER);
}

/* ---- BLE second radio (AKN-0031) ------------------------------------------------------- */

akn_err_t node_link_validate_ble_adv(const node_link_ble_adv_cfg_t *cfg)
{
    if (cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    node_ble_adv_start_t req = {.channel = cfg->channel, .mode = cfg->mode,
                                .interval_ms = cfg->interval_ms, .duration_s = cfg->duration_s};
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_ble_adv_start(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, 1u, 1u, &req);
    return n == 0u ? AKN_ERR_INVALID_ARG : AKN_OK;
}

akn_err_t node_link_validate_pmkid(const node_link_pmkid_cfg_t *cfg)
{
    if (cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    node_pmkid_start_t req = {.channel = cfg->channel, .duration_s = cfg->duration_s};
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_pmkid_start(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, 1u, 1u, &req);
    return n == 0u ? AKN_ERR_INVALID_ARG : AKN_OK;
}

/* ---- optional C3 RC522/NFC + IR (v3, AKN-0036) ----------------------------------------- */

akn_err_t node_link_validate_ir_send(const node_link_ir_send_cfg_t *cfg)
{
    if (cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    node_ir_send_req_t req = {.protocol = cfg->protocol, .flags = cfg->flags,
                              .address = cfg->address, .command = cfg->command,
                              .repeats = cfg->repeats};
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_ir_send_req(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, 1u, 1u, &req);
    return n == 0u ? AKN_ERR_INVALID_ARG : AKN_OK;
}

akn_err_t node_link_nfc_read(node_link_t *l, uint64_t now_us, uint16_t node_id, uint8_t timeout_s)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (is_busy(l)) {
        return AKN_ERR_BUSY;
    }
    if (node_id == 0u || timeout_s < NODE_PROTO_NFC_MIN_TIMEOUT_S ||
        timeout_s > NODE_PROTO_NFC_MAX_TIMEOUT_S) {
        return AKN_ERR_INVALID_ARG;
    }
    node_nfc_req_t req = {.timeout_s = timeout_s};
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_nfc_req(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id, seq, &req);
    if (n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    select_target(l, node_id);
    l->seq = seq;
    memset(&l->nfc_tag, 0, sizeof(l->nfc_tag));
    l->has_nfc_tag = false;
    l->nfc_assembling = false;
    l->nfc_chunk_total = 0u;
    l->nfc_chunks_received = 0u;
    l->nfc_total_len = 0u;
    l->nfc_pos = 0u;
    l->nfc_records = 0u;
    memset(l->nfc_record, 0, sizeof(l->nfc_record));
    l->op_start_us = now_us;
    uint32_t timeout_ms = (uint32_t)timeout_s * 1000u + NODE_LINK_NFC_TIMEOUT_MARGIN_MS;
    arm_request(l, NODE_LINK_STATE_NFC, timeout_ms, 0u);
    l->attempt_deadline_us = 0u;
    l->deadline_us = now_us + ms_to_us(timeout_ms);
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

akn_err_t node_link_ir_capture(node_link_t *l, uint64_t now_us, uint16_t node_id,
                               uint8_t duration_s)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (is_busy(l)) {
        return AKN_ERR_BUSY;
    }
    if (node_id == 0u || duration_s < NODE_PROTO_IR_MIN_DURATION_S ||
        duration_s > NODE_PROTO_IR_MAX_DURATION_S) {
        return AKN_ERR_INVALID_ARG;
    }
    node_ir_capture_req_t req = {.duration_s = duration_s};
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_ir_capture_req(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id,
                                          seq, &req);
    if (n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    select_target(l, node_id);
    l->seq = seq;
    memset(&l->ir_capture, 0, sizeof(l->ir_capture));
    l->has_ir_capture = false;
    l->op_start_us = now_us;
    uint32_t timeout_ms = (uint32_t)duration_s * 1000u + NODE_LINK_IR_CAPTURE_TIMEOUT_MARGIN_MS;
    arm_request(l, NODE_LINK_STATE_IR_CAPTURE, timeout_ms, 0u);
    l->attempt_deadline_us = 0u;
    l->deadline_us = now_us + ms_to_us(timeout_ms);
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

akn_err_t node_link_ir_send(node_link_t *l, uint64_t now_us, uint16_t node_id,
                            const node_link_ir_send_cfg_t *cfg)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (is_busy(l)) {
        return AKN_ERR_BUSY;
    }
    if (node_id == 0u || node_link_validate_ir_send(cfg) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    node_ir_send_req_t req = {.protocol = cfg->protocol, .flags = cfg->flags,
                              .address = cfg->address, .command = cfg->command,
                              .repeats = cfg->repeats};
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_ir_send_req(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id, seq, &req);
    if (n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    select_target(l, node_id);
    l->seq = seq;
    l->ir_send_cfg = *cfg;
    l->ir_sent = false;
    l->op_start_us = now_us;
    arm_request(l, NODE_LINK_STATE_IR_SEND, NODE_LINK_IR_SEND_TIMEOUT_MS, 0u);
    l->attempt_deadline_us = 0u;
    l->deadline_us = now_us + ms_to_us(NODE_LINK_IR_SEND_TIMEOUT_MS);
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

akn_err_t node_link_ble_scan(node_link_t *l, uint64_t now_us, uint16_t node_id, uint8_t duration_s)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (is_busy(l)) {
        return AKN_ERR_BUSY;
    }
    if (node_id == 0u || duration_s < NODE_LINK_BLE_SCAN_MIN_DURATION_S ||
        duration_s > NODE_LINK_BLE_SCAN_MAX_DURATION_S) {
        return AKN_ERR_INVALID_ARG;
    }
    node_ble_scan_req_t req = {.duration_s = duration_s};
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_ble_scan_req(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id, seq, &req);
    if (n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    select_target(l, node_id);
    l->seq = seq;
    l->op_start_us = now_us;
    memset(&l->ble_scan, 0, sizeof(l->ble_scan));
    arm_request(l, NODE_LINK_STATE_BLE_SCAN, NODE_LINK_BLE_SCAN_WINDOW_MS, 0u);
    l->attempt_deadline_us = now_us + ms_to_us(NODE_LINK_BLE_SCAN_WINDOW_MS);
    l->deadline_us = now_us + ms_to_us(NODE_LINK_BLE_SCAN_WINDOW_MS);
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

akn_err_t node_link_ble_adv_start(node_link_t *l, uint64_t now_us, uint16_t node_id,
                                  const node_link_ble_adv_cfg_t *cfg)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (is_busy(l)) {
        return AKN_ERR_BUSY;
    }
    if (node_id == 0u || node_link_validate_ble_adv(cfg) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    node_ble_adv_start_t req = {.channel = cfg->channel, .mode = cfg->mode,
                                .interval_ms = cfg->interval_ms, .duration_s = cfg->duration_s};
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_ble_adv_start(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id, seq, &req);
    if (n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    select_target(l, node_id);
    l->seq = seq;
    l->ble_adv_cfg = *cfg;
    l->ble_adv_stop_reason = NODE_LINK_STOP_NONE;
    l->ble_adv_auto_stopped = false;
    l->op_start_us = now_us;
    arm_request(l, NODE_LINK_STATE_BLE_ADV_START, NODE_LINK_REPLY_TIMEOUT_MS,
                NODE_LINK_MAX_RETRIES);
    l->attempt_deadline_us = now_us + ms_to_us(NODE_LINK_REPLY_TIMEOUT_MS);
    l->deadline_us = 0u;
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

static akn_err_t start_ble_adv_stop(node_link_t *l, uint64_t now_us,
                                    node_link_stop_reason_t reason)
{
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_ble_adv_stop(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, l->target_node, seq);
    if (n == 0u) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return AKN_ERR_INVALID_ARG;
    }
    l->seq = seq;
    l->ble_adv_stop_reason = reason;
    l->op_start_us = now_us;
    arm_request(l, NODE_LINK_STATE_BLE_ADV_STOP, NODE_LINK_REPLY_TIMEOUT_MS,
                NODE_LINK_MAX_RETRIES);
    l->attempt_deadline_us = now_us + ms_to_us(NODE_LINK_REPLY_TIMEOUT_MS);
    l->deadline_us = 0u;
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

akn_err_t node_link_ble_adv_stop(node_link_t *l, uint64_t now_us)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (l->state != NODE_LINK_STATE_BLE_ADV_ACTIVE) {
        return AKN_ERR_STATE;
    }
    return start_ble_adv_stop(l, now_us, NODE_LINK_STOP_USER);
}

/* ---- passive PMKID / handshake capture (AKN-0032) -------------------------------------- */

akn_err_t node_link_pmkid_start(node_link_t *l, uint64_t now_us, uint16_t node_id,
                                const node_link_pmkid_cfg_t *cfg)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (is_busy(l)) {
        return AKN_ERR_BUSY;
    }
    if (node_id == 0u || node_link_validate_pmkid(cfg) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    node_pmkid_start_t req = {.channel = cfg->channel, .duration_s = cfg->duration_s};
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_pmkid_start(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, node_id, seq, &req);
    if (n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    select_target(l, node_id);
    l->seq = seq;
    l->pmkid_cfg = *cfg;
    memset(&l->pmkid, 0, sizeof(l->pmkid));
    l->has_pmkid_done = false;
    memset(&l->pmkid_done, 0, sizeof(l->pmkid_done));
    l->pmkid_stop_reason = NODE_LINK_STOP_NONE;
    l->pmkid_auto_stopped = false;
    l->op_start_us = now_us;
    arm_request(l, NODE_LINK_STATE_PMKID_START, NODE_LINK_REPLY_TIMEOUT_MS,
                NODE_LINK_MAX_RETRIES);
    l->attempt_deadline_us = now_us + ms_to_us(NODE_LINK_REPLY_TIMEOUT_MS);
    l->deadline_us = 0u;
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

static akn_err_t start_pmkid_stop(node_link_t *l, uint64_t now_us,
                                  node_link_stop_reason_t reason)
{
    uint16_t seq = next_seq(l);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n =
        node_encode_pmkid_stop(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, l->target_node, seq);
    if (n == 0u) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return AKN_ERR_INVALID_ARG;
    }
    l->seq = seq;
    l->pmkid_stop_reason = reason;
    l->op_start_us = now_us;
    arm_request(l, NODE_LINK_STATE_PMKID_STOP, NODE_LINK_PMKID_STOP_TIMEOUT_MS,
                NODE_LINK_MAX_RETRIES);
    l->attempt_deadline_us = now_us + ms_to_us(NODE_LINK_PMKID_STOP_TIMEOUT_MS);
    l->deadline_us = l->attempt_deadline_us;
    set_pending(l, l->has_target_mac ? l->target_mac : NULL, frame, n);
    flush_pending(l);
    return AKN_OK;
}

akn_err_t node_link_pmkid_stop(node_link_t *l, uint64_t now_us)
{
    if (l == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (l->state != NODE_LINK_STATE_PMKID_RUNNING) {
        return AKN_ERR_STATE;
    }
    return start_pmkid_stop(l, now_us, NODE_LINK_STOP_USER);
}

/* ---- inbound frames -------------------------------------------------------------------- */

static void handle_error_frame(node_link_t *l, const node_frame_t *f)
{
    node_error_t msg;
    if (node_decode_error(f, &msg) != AKN_OK) {
        l->dropped++;
        return;
    }
    l->node_error = msg.code;
    l->last_err = node_link_error_to_err(msg.code);
    finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
}

static void handle_scan_chunk(node_link_t *l, const node_frame_t *f, node_link_node_t *node,
                              uint64_t now_us)
{
    node_scan_result_t res;
    if (node_decode_scan_result(f, &res) != AKN_OK) {
        l->dropped++;
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if (res.chunk_total > 32u) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if (l->scan.chunks_total == 0u) {
        l->scan.chunks_total = res.chunk_total;
        l->scan.chunk_mask = 0u;
        l->scan.chunks_received = 0u;
        l->scan.count = 0u;
        l->scan.complete = false;
    } else if (res.chunk_total != l->scan.chunks_total) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if (res.chunk_idx >= l->scan.chunks_total) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    uint32_t bit = (uint32_t)1u << res.chunk_idx;
    if ((l->scan.chunk_mask & bit) != 0u) {
        /* Duplicate/overlapping chunk: report an error instead of merging. */
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if ((uint32_t)l->scan.count + (uint32_t)res.count > (uint32_t)NODE_PROTO_SCAN_MAX_APS) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    for (size_t i = 0u; i < (size_t)res.count; i++) {
        l->scan.aps[l->scan.count] = res.aps[i];
        l->scan.count++;
    }
    l->scan.chunk_mask |= bit;
    l->scan.chunks_received++;
    if (node != NULL) {
        node->last_seen_us = now_us;
    }
    if (l->scan.chunks_received == l->scan.chunks_total) {
        l->scan.complete = true;
        finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_DONE);
        return;
    }
    /* Wait for the remaining chunks until the scan window closes. */
    l->retries_left = 0u;
    l->attempt_deadline_us = 0u;
}

static void handle_ble_scan_chunk(node_link_t *l, const node_frame_t *f, node_link_node_t *node,
                                  uint64_t now_us)
{
    node_ble_scan_result_t res;
    if (node_decode_ble_scan_result(f, &res) != AKN_OK) {
        l->dropped++;
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if (res.chunk_total == 0u || res.chunk_total > NODE_PROTO_BLE_SCAN_MAX_CHUNKS) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if (l->ble_scan.chunks_total == 0u) {
        l->ble_scan.chunks_total = res.chunk_total;
        l->ble_scan.chunk_mask = 0u;
        l->ble_scan.chunks_received = 0u;
        l->ble_scan.count = 0u;
        l->ble_scan.complete = false;
    } else if (res.chunk_total != l->ble_scan.chunks_total) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if (res.chunk_idx >= l->ble_scan.chunks_total) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    uint32_t bit = (uint32_t)1u << res.chunk_idx;
    if ((l->ble_scan.chunk_mask & bit) != 0u) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if ((uint32_t)l->ble_scan.count + (uint32_t)res.count >
        (uint32_t)NODE_PROTO_BLE_SCAN_MAX_DEVICES) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    for (size_t i = 0u; i < (size_t)res.count; i++) {
        l->ble_scan.devices[l->ble_scan.count] = res.devices[i];
        l->ble_scan.count++;
    }
    l->ble_scan.chunk_mask |= bit;
    l->ble_scan.chunks_received++;
    if (node != NULL) {
        node->last_seen_us = now_us;
    }
    if (l->ble_scan.chunks_received == l->ble_scan.chunks_total) {
        l->ble_scan.complete = true;
        finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_DONE);
        return;
    }
    l->retries_left = 0u;
    l->attempt_deadline_us = 0u;
}

static void handle_pmkid_result(node_link_t *l, const node_frame_t *f, node_link_node_t *node,
                                 uint64_t now_us)
{
    node_pmkid_result_t res;
    if (node_decode_pmkid_result(f, &res) != AKN_OK) {
        l->dropped++;
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if (!l->pmkid.assembling) {
        if (res.chunk_idx != 0u || l->pmkid.count >= NODE_LINK_PMKID_MAX_FINDINGS) {
            finish_local_error(l, AKN_ERR_INVALID_ARG);
            return;
        }
        l->pmkid.assembling = true;
        l->pmkid.chunk_total = res.chunk_total;
        l->pmkid.chunks_received = 0u;
        l->pmkid.total_len = res.total_len;
        l->pmkid.pos = 0u;
        l->pmkid.kind = res.kind;
        l->pmkid.ssid_len = res.ssid_len;
        if (res.ssid_len > 0u) {
            memcpy(l->pmkid.ssid, res.ssid, (size_t)res.ssid_len);
        }
        memcpy(l->pmkid.bssid, res.bssid, 6u);
        node_link_pmkid_finding_t *slot = &l->pmkid.findings[l->pmkid.count];
        memset(slot, 0, sizeof(*slot));
        slot->kind = res.kind;
        memcpy(slot->bssid, res.bssid, 6u);
        slot->ssid_len = res.ssid_len;
        if (res.ssid_len > 0u) {
            memcpy(slot->ssid, res.ssid, (size_t)res.ssid_len);
        }
    } else {
        if (res.chunk_total != l->pmkid.chunk_total || res.total_len != l->pmkid.total_len ||
            res.kind != l->pmkid.kind || res.ssid_len != l->pmkid.ssid_len ||
            (res.ssid_len > 0u && memcmp(res.ssid, l->pmkid.ssid, (size_t)res.ssid_len) != 0) ||
            memcmp(res.bssid, l->pmkid.bssid, 6u) != 0) {
            finish_local_error(l, AKN_ERR_INVALID_ARG);
            return;
        }
        if (res.chunk_idx != l->pmkid.chunks_received) {
            finish_local_error(l, AKN_ERR_INVALID_ARG);
            return;
        }
    }
    if ((uint32_t)l->pmkid.pos + (uint32_t)res.data_len > (uint32_t)l->pmkid.total_len) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    node_link_pmkid_finding_t *slot = &l->pmkid.findings[l->pmkid.count];
    memcpy(&slot->line[l->pmkid.pos], res.data, (size_t)res.data_len);
    l->pmkid.pos = (uint16_t)(l->pmkid.pos + (uint16_t)res.data_len);
    l->pmkid.chunks_received++;
    l->retries_left = 0u;
    l->attempt_deadline_us = 0u;
    if (l->pmkid.chunks_received == l->pmkid.chunk_total) {
        if (l->pmkid.pos != l->pmkid.total_len) {
            finish_local_error(l, AKN_ERR_INVALID_ARG);
            return;
        }
        slot->line[l->pmkid.total_len] = '\0';
        slot->line_len = l->pmkid.total_len;
        l->pmkid.count++;
        l->pmkid.assembling = false;
        if (node != NULL) {
            node->last_seen_us = now_us;
        }
    }
}

static void handle_pmkid_done(node_link_t *l, const node_frame_t *f, node_link_node_t *node,
                              uint64_t now_us)
{
    node_pmkid_done_t done;
    if (node_decode_pmkid_done(f, &done) != AKN_OK) {
        l->dropped++;
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if (l->pmkid.assembling) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    l->pmkid_done = done;
    l->has_pmkid_done = true;
    if (node != NULL) {
        node->last_seen_us = now_us;
    }
    if (done.stop_reason == (uint8_t)NODE_PMKID_DONE_ERROR) {
        l->last_err = AKN_ERR_IO;
        finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
    } else if (done.stop_reason == (uint8_t)NODE_PMKID_DONE_STOPPED ||
               done.stop_reason == (uint8_t)NODE_PMKID_DONE_ABORTED) {
        finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_USER);
    } else {
        finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_DONE);
    }
}

static void handle_nfc_result(node_link_t *l, const node_frame_t *f, node_link_node_t *node,
                              uint64_t now_us)
{
    node_nfc_result_t res;
    if (node_decode_nfc_result(f, &res) != AKN_OK) {
        l->dropped++;
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if (!l->nfc_assembling) {
        if (res.chunk_idx != 0u || l->nfc_records >= NODE_LINK_NFC_MAX_RECORDS) {
            finish_local_error(l, AKN_ERR_INVALID_ARG);
            return;
        }
        l->nfc_assembling = true;
        l->nfc_chunk_total = res.chunk_total;
        l->nfc_chunks_received = 0u;
        l->nfc_total_len = res.total_len;
        l->nfc_pos = 0u;
    } else {
        if (res.chunk_total != l->nfc_chunk_total || res.total_len != l->nfc_total_len ||
            res.chunk_idx != l->nfc_chunks_received) {
            finish_local_error(l, AKN_ERR_INVALID_ARG);
            return;
        }
    }
    if (res.chunk_total != l->nfc_chunk_total || res.total_len != l->nfc_total_len) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    if ((uint32_t)l->nfc_pos + (uint32_t)res.data_len > (uint32_t)l->nfc_total_len) {
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    memcpy(&l->nfc_record[l->nfc_pos], res.data, (size_t)res.data_len);
    l->nfc_pos = (uint16_t)(l->nfc_pos + (uint16_t)res.data_len);
    l->nfc_chunks_received++;
    l->retries_left = 0u;
    l->attempt_deadline_us = 0u;
    if (l->nfc_chunks_received == l->nfc_chunk_total) {
        if (l->nfc_pos != l->nfc_total_len ||
            node_nfc_record_decode(l->nfc_record, l->nfc_total_len, &l->nfc_tag) != AKN_OK) {
            finish_local_error(l, AKN_ERR_INVALID_ARG);
            return;
        }
        l->has_nfc_tag = true;
        l->nfc_records++;
        l->nfc_assembling = false;
        if (node != NULL) {
            node->last_seen_us = now_us;
        }
        finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_DONE);
    }
}

static void handle_ir_capture_result(node_link_t *l, const node_frame_t *f,
                                     node_link_node_t *node, uint64_t now_us)
{
    node_ir_capture_result_t res;
    if (node_decode_ir_capture_result(f, &res) != AKN_OK) {
        l->dropped++;
        finish_local_error(l, AKN_ERR_INVALID_ARG);
        return;
    }
    l->ir_capture = res;
    l->has_ir_capture = true;
    if (node != NULL) {
        node->last_seen_us = now_us;
    }
    finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_DONE);
}

void node_link_on_frame(node_link_t *l, const uint8_t *data, size_t len, uint64_t now_us,
                        const uint8_t *src_mac, int8_t rssi, bool has_rssi)
{
    if (l == NULL || data == NULL || len == 0u) {
        return;
    }
    node_frame_t f;
    if (node_frame_decode(data, len, &f) != AKN_OK) {
        l->dropped++;
        return;
    }
    l->rx_frames++;
    if ((f.flags & NODE_PROTO_FLAG_REPLY) == 0u || f.node_id == 0u) {
        l->dropped++;
        return;
    }
    switch (f.type) {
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
            break;
        default:
            l->dropped++;
            return;
    }
    if (l->state == NODE_LINK_STATE_IDLE) {
        l->late_replies++;
        return;
    }
    if (f.seq != l->seq) {
        l->late_replies++;
        return;
    }
    if (l->state == NODE_LINK_STATE_BEACON_ACTIVE || l->state == NODE_LINK_STATE_BLE_ADV_ACTIVE) {
        l->late_replies++;
        return;
    }
    if (l->state == NODE_LINK_STATE_DISCOVER) {
        if (f.type == NODE_MSG_PONG) {
            node_pong_t p;
            if (node_decode_pong(&f, &p) != AKN_OK) {
                l->dropped++;
                return;
            }
            node_link_node_t *n = touch_node(l, f.node_id, src_mac, now_us, rssi, has_rssi);
            if (n != NULL) {
                n->has_uptime = true;
                n->uptime_ms = p.uptime_ms;
            }
            l->last_pong = p;
            l->has_pong = true;
            return;
        }
        if (f.type == NODE_MSG_ERROR) {
            handle_error_frame(l, &f);
            return;
        }
        l->dropped++;
        return;
    }
    if (l->target_node != 0u && f.node_id != l->target_node) {
        l->dropped++;
        return;
    }
    if (f.type == NODE_MSG_ERROR) {
        handle_error_frame(l, &f);
        return;
    }
    node_link_node_t *node = touch_node(l, f.node_id, src_mac, now_us, rssi, has_rssi);
    switch (l->state) {
        case NODE_LINK_STATE_PING: {
            if (f.type != NODE_MSG_PONG) {
                l->dropped++;
                return;
            }
            node_pong_t p;
            if (node_decode_pong(&f, &p) != AKN_OK) {
                l->dropped++;
                return;
            }
            l->last_pong = p;
            l->has_pong = true;
            if (node != NULL) {
                node->has_uptime = true;
                node->uptime_ms = p.uptime_ms;
            }
            finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_DONE);
            return;
        }
        case NODE_LINK_STATE_STATUS: {
            if (f.type != NODE_MSG_STATUS) {
                l->dropped++;
                return;
            }
            node_status_t st;
            if (node_decode_status(&f, &st) != AKN_OK) {
                l->dropped++;
                return;
            }
            l->last_status = st;
            l->has_status = true;
            if (node != NULL) {
                node->has_status = true;
                node->status = st;
                node->has_uptime = true;
                node->uptime_ms = st.uptime_ms;
            }
            finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_DONE);
            return;
        }
        case NODE_LINK_STATE_SCAN:
            if (f.type != NODE_MSG_SCAN_RESULT) {
                l->dropped++;
                return;
            }
            handle_scan_chunk(l, &f, node, now_us);
            return;
        case NODE_LINK_STATE_BLE_SCAN:
            if (f.type != NODE_MSG_BLE_SCAN_RESULT) {
                l->dropped++;
                return;
            }
            handle_ble_scan_chunk(l, &f, node, now_us);
            return;
        case NODE_LINK_STATE_DEAUTH: {
            if (f.type != NODE_MSG_DEAUTH_DONE) {
                l->dropped++;
                return;
            }
            node_deauth_done_t done;
            if (node_decode_deauth_done(&f, &done) != AKN_OK) {
                l->dropped++;
                return;
            }
            l->deauth_done = done;
            l->has_deauth_done = true;
            if (done.reason == (uint8_t)NODE_DEAUTH_DONE_ERROR) {
                l->last_err = AKN_ERR_IO;
                finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
            } else if (done.reason == (uint8_t)NODE_DEAUTH_DONE_ABORTED) {
                finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_USER);
            } else {
                finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_DONE);
            }
            return;
        }
        case NODE_LINK_STATE_BEACON_START: {
            if (f.type != NODE_MSG_ACK) {
                l->dropped++;
                return;
            }
            node_ack_t ack;
            if (node_decode_ack(&f, &ack) != AKN_OK) {
                l->dropped++;
                return;
            }
            if (ack.acked_type != (uint8_t)NODE_MSG_BEACON_START) {
                finish_local_error(l, AKN_ERR_INVALID_ARG);
                return;
            }
            if (ack.status != (uint8_t)NODE_ERR_NONE) {
                l->node_error = ack.status;
                l->last_err = node_link_error_to_err(ack.status);
                finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
                return;
            }
            l->done = NODE_LINK_DONE_NONE;
            l->stop_reason = NODE_LINK_STOP_NONE;
            l->last_err = AKN_OK;
            l->node_error = (uint16_t)NODE_ERR_NONE;
            l->state = NODE_LINK_STATE_BEACON_ACTIVE;
            l->op_start_us = now_us;
            l->pending_len = 0u;
            l->pending_has_dst = false;
            l->attempt_deadline_us = 0u;
            l->deadline_us = now_us + ms_to_us(NODE_PROTO_BEACON_MAX_DURATION_MS);
            l->next_duration_us = now_us + ms_to_us(l->beacon_cfg.duration_ms);
            return;
        }
        case NODE_LINK_STATE_BEACON_STOP: {
            if (f.type != NODE_MSG_ACK) {
                l->dropped++;
                return;
            }
            node_ack_t ack;
            if (node_decode_ack(&f, &ack) != AKN_OK) {
                l->dropped++;
                return;
            }
            if (ack.acked_type != (uint8_t)NODE_MSG_BEACON_STOP) {
                finish_local_error(l, AKN_ERR_INVALID_ARG);
                return;
            }
            if (ack.status == (uint8_t)NODE_ERR_NONE) {
                node_link_stop_reason_t reason = l->beacon_stop_reason;
                if (reason == NODE_LINK_STOP_NONE) {
                    reason = NODE_LINK_STOP_DONE;
                }
                finish(l, NODE_LINK_DONE_OK, reason);
            } else if (ack.status == (uint8_t)NODE_ERR_NOT_RUNNING) {
                l->beacon_auto_stopped = true;
                finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_AUTO_STOP);
            } else {
                l->node_error = ack.status;
                l->last_err = node_link_error_to_err(ack.status);
                finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
            }
            return;
        }
        case NODE_LINK_STATE_BLE_ADV_START: {
            if (f.type != NODE_MSG_ACK) {
                l->dropped++;
                return;
            }
            node_ack_t ack;
            if (node_decode_ack(&f, &ack) != AKN_OK) {
                l->dropped++;
                return;
            }
            if (ack.acked_type != (uint8_t)NODE_MSG_BLE_ADV_START) {
                finish_local_error(l, AKN_ERR_INVALID_ARG);
                return;
            }
            if (ack.status != (uint8_t)NODE_ERR_NONE) {
                l->node_error = ack.status;
                l->last_err = node_link_error_to_err(ack.status);
                finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
                return;
            }
            l->done = NODE_LINK_DONE_NONE;
            l->stop_reason = NODE_LINK_STOP_NONE;
            l->last_err = AKN_OK;
            l->node_error = (uint16_t)NODE_ERR_NONE;
            l->state = NODE_LINK_STATE_BLE_ADV_ACTIVE;
            l->op_start_us = now_us;
            l->pending_len = 0u;
            l->pending_has_dst = false;
            l->attempt_deadline_us = 0u;
            l->deadline_us = now_us + ms_to_us(NODE_PROTO_BLE_ADV_MAX_DURATION_MS);
            l->next_duration_us = now_us + ms_to_us((uint32_t)l->ble_adv_cfg.duration_s * 1000u);
            return;
        }
        case NODE_LINK_STATE_BLE_ADV_STOP: {
            if (f.type != NODE_MSG_ACK) {
                l->dropped++;
                return;
            }
            node_ack_t ack;
            if (node_decode_ack(&f, &ack) != AKN_OK) {
                l->dropped++;
                return;
            }
            if (ack.acked_type != (uint8_t)NODE_MSG_BLE_ADV_STOP) {
                finish_local_error(l, AKN_ERR_INVALID_ARG);
                return;
            }
            if (ack.status == (uint8_t)NODE_ERR_NONE) {
                node_link_stop_reason_t reason = l->ble_adv_stop_reason;
                if (reason == NODE_LINK_STOP_NONE) {
                    reason = NODE_LINK_STOP_DONE;
                }
                finish(l, NODE_LINK_DONE_OK, reason);
            } else if (ack.status == (uint8_t)NODE_ERR_NOT_RUNNING) {
                l->ble_adv_auto_stopped = true;
                finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_AUTO_STOP);
            } else {
                l->node_error = ack.status;
                l->last_err = node_link_error_to_err(ack.status);
                finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
            }
            return;
        }
        case NODE_LINK_STATE_PMKID_START: {
            if (f.type != NODE_MSG_ACK) {
                l->dropped++;
                return;
            }
            node_ack_t ack;
            if (node_decode_ack(&f, &ack) != AKN_OK) {
                l->dropped++;
                return;
            }
            if (ack.acked_type != (uint8_t)NODE_MSG_PMKID_START) {
                finish_local_error(l, AKN_ERR_INVALID_ARG);
                return;
            }
            if (ack.status != (uint8_t)NODE_ERR_NONE) {
                l->node_error = ack.status;
                l->last_err = node_link_error_to_err(ack.status);
                finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
                return;
            }
            l->done = NODE_LINK_DONE_NONE;
            l->stop_reason = NODE_LINK_STOP_NONE;
            l->last_err = AKN_OK;
            l->node_error = (uint16_t)NODE_ERR_NONE;
            l->state = NODE_LINK_STATE_PMKID_RUNNING;
            l->op_start_us = now_us;
            l->pending_len = 0u;
            l->pending_has_dst = false;
            l->attempt_deadline_us = 0u;
            l->deadline_us =
                now_us + ms_to_us((uint32_t)l->pmkid_cfg.duration_s * 1000u +
                                  NODE_LINK_PMKID_TIMEOUT_MARGIN_MS);
            return;
        }
        case NODE_LINK_STATE_PMKID_RUNNING:
            if (f.type == NODE_MSG_PMKID_RESULT) {
                handle_pmkid_result(l, &f, node, now_us);
                return;
            }
            if (f.type == NODE_MSG_PMKID_DONE) {
                handle_pmkid_done(l, &f, node, now_us);
                return;
            }
            l->dropped++;
            return;
        case NODE_LINK_STATE_PMKID_STOP:
            if (f.type == NODE_MSG_PMKID_DONE) {
                handle_pmkid_done(l, &f, node, now_us);
                return;
            }
            if (f.type != NODE_MSG_ACK) {
                l->dropped++;
                return;
            }
            node_ack_t ack;
            if (node_decode_ack(&f, &ack) != AKN_OK) {
                l->dropped++;
                return;
            }
            if (ack.acked_type != (uint8_t)NODE_MSG_PMKID_STOP) {
                finish_local_error(l, AKN_ERR_INVALID_ARG);
                return;
            }
            if (ack.status == (uint8_t)NODE_ERR_NONE) {
                node_link_stop_reason_t reason = l->pmkid_stop_reason;
                if (reason == NODE_LINK_STOP_NONE) {
                    reason = NODE_LINK_STOP_DONE;
                }
                finish(l, NODE_LINK_DONE_OK, reason);
            } else if (ack.status == (uint8_t)NODE_ERR_NOT_RUNNING) {
                l->pmkid_auto_stopped = true;
                finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_AUTO_STOP);
            } else {
                l->node_error = ack.status;
                l->last_err = node_link_error_to_err(ack.status);
                finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
            }
            return;
        case NODE_LINK_STATE_NFC:
            if (f.type != NODE_MSG_NFC_RESULT) {
                l->dropped++;
                return;
            }
            handle_nfc_result(l, &f, node, now_us);
            return;
        case NODE_LINK_STATE_IR_CAPTURE:
            if (f.type != NODE_MSG_IR_CAPTURE_RESULT) {
                l->dropped++;
                return;
            }
            handle_ir_capture_result(l, &f, node, now_us);
            return;
        case NODE_LINK_STATE_IR_SEND: {
            if (f.type != NODE_MSG_ACK) {
                l->dropped++;
                return;
            }
            node_ack_t ack_ir;
            if (node_decode_ack(&f, &ack_ir) != AKN_OK) {
                l->dropped++;
                return;
            }
            if (ack_ir.acked_type != (uint8_t)NODE_MSG_IR_SEND_REQ) {
                finish_local_error(l, AKN_ERR_INVALID_ARG);
                return;
            }
            if (ack_ir.status != (uint8_t)NODE_ERR_NONE) {
                l->node_error = ack_ir.status;
                l->last_err = node_link_error_to_err(ack_ir.status);
                finish(l, NODE_LINK_DONE_ERROR, NODE_LINK_STOP_ERROR);
                return;
            }
            l->ir_sent = true;
            if (node != NULL) {
                node->last_seen_us = now_us;
            }
            finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_DONE);
            return;
        }
        case NODE_LINK_STATE_IDLE:
        case NODE_LINK_STATE_DISCOVER:
        case NODE_LINK_STATE_BEACON_ACTIVE:
        case NODE_LINK_STATE_BLE_ADV_ACTIVE:
            l->dropped++;
            return;
    }
}

/* ---- tick ------------------------------------------------------------------------------ */

void node_link_tick(node_link_t *l, uint64_t now_us)
{
    if (l == NULL) {
        return;
    }
    tx_flush(l);
    if (l->state == NODE_LINK_STATE_IDLE) {
        return;
    }
    if (l->state == NODE_LINK_STATE_DISCOVER) {
        if (now_us >= l->deadline_us) {
            finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_DONE);
            return;
        }
        if (l->attempt_deadline_us != 0u && now_us >= l->attempt_deadline_us) {
            if (l->retries_left > 0u) {
                l->retries_left--;
                l->retries_sent++;
                l->attempts++;
                resend_pending(l);
                l->attempt_deadline_us = now_us + ms_to_us(l->attempt_timeout_ms);
            } else {
                l->attempt_deadline_us = 0u;
            }
        }
        return;
    }
    if (l->state == NODE_LINK_STATE_BEACON_ACTIVE) {
        if (now_us >= l->deadline_us) {
            l->beacon_auto_stopped = true;
            finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_AUTO_STOP);
            return;
        }
        if (l->beacon_cfg.duration_ms < NODE_LINK_BEACON_MAX_DURATION_MS &&
            now_us >= l->next_duration_us) {
            (void)start_beacon_stop(l, now_us, NODE_LINK_STOP_DURATION);
        }
        return;
    }
    if (l->state == NODE_LINK_STATE_BLE_ADV_ACTIVE) {
        if (now_us >= l->deadline_us) {
            l->ble_adv_auto_stopped = true;
            finish(l, NODE_LINK_DONE_OK, NODE_LINK_STOP_AUTO_STOP);
            return;
        }
        if (l->ble_adv_cfg.duration_s < NODE_LINK_BLE_ADV_MAX_DURATION_S &&
            now_us >= l->next_duration_us) {
            (void)start_ble_adv_stop(l, now_us, NODE_LINK_STOP_DURATION);
        }
        return;
    }
    if (l->state == NODE_LINK_STATE_PMKID_RUNNING) {
        if (now_us >= l->deadline_us) {
            l->last_err = AKN_ERR_TIMEOUT;
            finish(l, NODE_LINK_DONE_TIMEOUT, NODE_LINK_STOP_TIMEOUT);
        }
        return;
    }
    if (l->deadline_us != 0u && now_us >= l->deadline_us) {
        l->last_err = AKN_ERR_TIMEOUT;
        finish(l, NODE_LINK_DONE_TIMEOUT, NODE_LINK_STOP_TIMEOUT);
        return;
    }
    if (l->attempt_deadline_us != 0u && now_us >= l->attempt_deadline_us) {
        if (l->retries_left > 0u && l->state != NODE_LINK_STATE_DEAUTH) {
            l->retries_left--;
            l->retries_sent++;
            l->attempts++;
            resend_pending(l);
            l->attempt_deadline_us = now_us + ms_to_us(l->attempt_timeout_ms);
        } else {
            l->last_err = AKN_ERR_TIMEOUT;
            finish(l, NODE_LINK_DONE_TIMEOUT, NODE_LINK_STOP_TIMEOUT);
        }
    }
}

bool node_link_stop(node_link_t *l, uint64_t now_us)
{
    (void)now_us;
    if (l == NULL || l->state == NODE_LINK_STATE_IDLE) {
        return false;
    }
    clear_tx(l);
    finish(l, NODE_LINK_DONE_ABORTED, NODE_LINK_STOP_ABORTED);
    return true;
}

bool node_link_busy(const node_link_t *l)
{
    return l != NULL && l->state != NODE_LINK_STATE_IDLE;
}

const node_link_node_t *node_link_find(const node_link_t *l, uint16_t node_id)
{
    if (l == NULL) {
        return NULL;
    }
    for (size_t i = 0u; i < NODE_LINK_MAX_NODES; i++) {
        if (l->nodes[i].used && l->nodes[i].node_id == node_id) {
            return &l->nodes[i];
        }
    }
    return NULL;
}

/* ---- labels ---------------------------------------------------------------------------- */

const char *node_link_state_str(node_link_state_t state)
{
    switch (state) {
        case NODE_LINK_STATE_IDLE:
            return "idle";
        case NODE_LINK_STATE_DISCOVER:
            return "discover";
        case NODE_LINK_STATE_PING:
            return "ping";
        case NODE_LINK_STATE_STATUS:
            return "status";
        case NODE_LINK_STATE_SCAN:
            return "scan";
        case NODE_LINK_STATE_DEAUTH:
            return "deauth";
        case NODE_LINK_STATE_BEACON_START:
            return "beacon start";
        case NODE_LINK_STATE_BEACON_ACTIVE:
            return "beacon active";
        case NODE_LINK_STATE_BEACON_STOP:
            return "beacon stop";
        case NODE_LINK_STATE_BLE_SCAN:
            return "ble scan";
        case NODE_LINK_STATE_BLE_ADV_START:
            return "ble adv start";
        case NODE_LINK_STATE_BLE_ADV_ACTIVE:
            return "ble adv active";
        case NODE_LINK_STATE_BLE_ADV_STOP:
            return "ble adv stop";
        case NODE_LINK_STATE_PMKID_START:
            return "pmkid start";
        case NODE_LINK_STATE_PMKID_RUNNING:
            return "pmkid running";
        case NODE_LINK_STATE_PMKID_STOP:
            return "pmkid stop";
        case NODE_LINK_STATE_NFC:
            return "nfc";
        case NODE_LINK_STATE_IR_CAPTURE:
            return "ir capture";
        case NODE_LINK_STATE_IR_SEND:
            return "ir send";
    }
    return "unknown";
}

const char *node_link_done_str(node_link_done_t done)
{
    switch (done) {
        case NODE_LINK_DONE_NONE:
            return "none";
        case NODE_LINK_DONE_OK:
            return "ok";
        case NODE_LINK_DONE_TIMEOUT:
            return "timeout";
        case NODE_LINK_DONE_ERROR:
            return "error";
        case NODE_LINK_DONE_ABORTED:
            return "aborted";
    }
    return "unknown";
}

const char *node_link_stop_reason_str(node_link_stop_reason_t reason)
{
    switch (reason) {
        case NODE_LINK_STOP_NONE:
            return "none";
        case NODE_LINK_STOP_DONE:
            return "done";
        case NODE_LINK_STOP_TIMEOUT:
            return "timeout";
        case NODE_LINK_STOP_USER:
            return "user";
        case NODE_LINK_STOP_DURATION:
            return "duration";
        case NODE_LINK_STOP_AUTO_STOP:
            return "auto-stop";
        case NODE_LINK_STOP_ERROR:
            return "error";
        case NODE_LINK_STOP_ABORTED:
            return "aborted";
    }
    return "unknown";
}

const char *node_link_error_str(uint16_t code)
{
    switch (code) {
        case NODE_ERR_NONE:
            return "none";
        case NODE_ERR_BAD_FRAME:
            return "bad frame";
        case NODE_ERR_INVALID_ARG:
            return "invalid arg";
        case NODE_ERR_BUSY:
            return "busy";
        case NODE_ERR_RADIO:
            return "radio";
        case NODE_ERR_UNSUPPORTED:
            return "unsupported";
        case NODE_ERR_NOT_RUNNING:
            return "not running";
        default:
            return "unknown";
    }
}

akn_err_t node_link_error_to_err(uint16_t code)
{
    switch (code) {
        case NODE_ERR_NONE:
            return AKN_OK;
        case NODE_ERR_BAD_FRAME:
        case NODE_ERR_INVALID_ARG:
            return AKN_ERR_INVALID_ARG;
        case NODE_ERR_BUSY:
            return AKN_ERR_BUSY;
        case NODE_ERR_RADIO:
            return AKN_ERR_IO;
        case NODE_ERR_UNSUPPORTED:
            return AKN_ERR_NOT_SUPPORTED;
        case NODE_ERR_NOT_RUNNING:
            return AKN_ERR_STATE;
        default:
            return AKN_ERR_IO;
    }
}
