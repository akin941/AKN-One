/*
 * node_proto.c — pure ESP-NOW helper-node wire protocol v2 (AKN-0029/AKN-0031,
 * ADR-0076/ADR-0078). No ESP-IDF header: header/frame codec, typed payloads
 * and strict bounds. The original Wi-Fi types keep wire version 1 so a v1 node
 * stays compatible; the BLE types are version 2 and the decoder accepts both.
 */
#include "node_proto.h"

#include <string.h>

static const uint8_t k_magic[4] = {NODE_PROTO_MAGIC_0, NODE_PROTO_MAGIC_1, NODE_PROTO_MAGIC_2,
                                   NODE_PROTO_MAGIC_3};

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t get_u32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static bool mac_is_zero(const uint8_t m[6])
{
    for (size_t i = 0; i < 6u; i++) {
        if (m[i] != 0x00u) {
            return false;
        }
    }
    return true;
}

static bool mac_is_broadcast(const uint8_t m[6])
{
    for (size_t i = 0; i < 6u; i++) {
        if (m[i] != 0xFFu) {
            return false;
        }
    }
    return true;
}

/* Non-zero unicast: not all-zero, not multicast (least significant bit of octet 0 clear). */
static bool mac_is_unicast(const uint8_t m[6])
{
    return !mac_is_zero(m) && (m[0] & 0x01u) == 0u;
}

static bool ble_scan_duration_valid(uint8_t duration_s)
{
    return duration_s >= NODE_PROTO_BLE_SCAN_MIN_DURATION_S &&
           duration_s <= NODE_PROTO_BLE_SCAN_MAX_DURATION_S;
}

static bool ble_adv_channel_valid(uint8_t channel)
{
    return channel == NODE_PROTO_BLE_CHANNEL_ALL || channel == NODE_PROTO_BLE_CHANNEL_37 ||
           channel == NODE_PROTO_BLE_CHANNEL_38 || channel == NODE_PROTO_BLE_CHANNEL_39;
}

static bool ble_adv_mode_valid(uint8_t mode)
{
    return mode >= (uint8_t)NODE_BLE_ADV_FLOOD && mode <= (uint8_t)NODE_BLE_ADV_EDDYSTONE;
}

static bool ble_adv_start_valid(const node_ble_adv_start_t *m)
{
    if (m == NULL) {
        return false;
    }
    if (!ble_adv_channel_valid(m->channel) || !ble_adv_mode_valid(m->mode)) {
        return false;
    }
    if (m->interval_ms < NODE_PROTO_BLE_ADV_MIN_INTERVAL_MS ||
        m->interval_ms > NODE_PROTO_BLE_ADV_MAX_INTERVAL_MS) {
        return false;
    }
    if (m->duration_s < NODE_PROTO_BLE_ADV_MIN_DURATION_S ||
        m->duration_s > NODE_PROTO_BLE_ADV_MAX_DURATION_S) {
        return false;
    }
    return true;
}

static bool ble_device_valid(const node_ble_device_t *d)
{
    if (d == NULL) {
        return false;
    }
    return d->addr_type <= NODE_PROTO_BLE_ADDR_TYPE_MAX &&
           d->adv_len <= NODE_PROTO_BLE_ADV_DATA_MAX;
}

/* Minimum wire version for a type: v1 Wi-Fi, v2 BLE/PMKID, v3 NFC/IR. */
static uint8_t type_min_version(uint8_t type)
{
    if (type <= (uint8_t)NODE_MSG_ERROR) {
        return (uint8_t)NODE_PROTO_VERSION_V1;
    }
    if (type <= (uint8_t)NODE_MSG_PMKID_DONE) {
        return (uint8_t)NODE_PROTO_VERSION_V2;
    }
    return (uint8_t)NODE_PROTO_VERSION;
}

static bool nfc_req_valid(const node_nfc_req_t *m)
{
    return m != NULL && m->timeout_s >= NODE_PROTO_NFC_MIN_TIMEOUT_S &&
           m->timeout_s <= NODE_PROTO_NFC_MAX_TIMEOUT_S;
}

static bool nfc_type_valid(uint8_t type)
{
    return type <= (uint8_t)NODE_NFC_TYPE_ISO_DEP;
}

static bool nfc_result_valid(const node_nfc_result_t *m)
{
    if (m == NULL) {
        return false;
    }
    if (m->chunk_total < 1u || m->chunk_total > NODE_PROTO_NFC_MAX_CHUNKS ||
        m->chunk_idx >= m->chunk_total) {
        return false;
    }
    if (m->total_len < NODE_PROTO_NFC_RECORD_HDR_LEN ||
        m->total_len > NODE_PROTO_NFC_RECORD_MAX) {
        return false;
    }
    if (m->data_len < 1u || m->data_len > NODE_PROTO_NFC_CHUNK_DATA_MAX) {
        return false;
    }
    if (m->chunk_total > m->total_len) {
        return false;
    }
    if ((uint32_t)m->chunk_idx + (uint32_t)m->data_len > (uint32_t)m->total_len) {
        return false;
    }
    if (NODE_PROTO_NFC_CHUNK_HDR_LEN + (size_t)m->data_len > NODE_PROTO_MAX_PAYLOAD) {
        return false;
    }
    return true;
}

static bool ir_protocol_valid(uint8_t protocol)
{
    return protocol <= (uint8_t)NODE_PROTO_IR_PROTO_MAX;
}

static bool ir_field_fits(uint16_t value, uint8_t bits)
{
    if (bits == 0u) {
        return value == 0u;
    }
    if (bits >= 16u) {
        return true;
    }
    return (uint32_t)value < ((uint32_t)1u << bits);
}

/* bit widths of the supported protocol codes: address / command. */
static void ir_protocol_bits(uint8_t protocol, uint8_t *addr_bits, uint8_t *cmd_bits)
{
    switch (protocol) {
        case NODE_PROTO_IR_PROTO_NEC:
            *addr_bits = 8u;
            *cmd_bits = 8u;
            break;
        case NODE_PROTO_IR_PROTO_NECX:
            *addr_bits = 16u;
            *cmd_bits = 8u;
            break;
        case NODE_PROTO_IR_PROTO_RC5:
            *addr_bits = 5u;
            *cmd_bits = 7u;
            break;
        case NODE_PROTO_IR_PROTO_RC6:
            *addr_bits = 8u;
            *cmd_bits = 8u;
            break;
        case NODE_PROTO_IR_PROTO_SIRC12:
            *addr_bits = 5u;
            *cmd_bits = 7u;
            break;
        case NODE_PROTO_IR_PROTO_SIRC15:
            *addr_bits = 8u;
            *cmd_bits = 7u;
            break;
        case NODE_PROTO_IR_PROTO_SIRC20:
            *addr_bits = 13u;
            *cmd_bits = 7u;
            break;
        default:
            *addr_bits = 0u;
            *cmd_bits = 0u;
            break;
    }
}

static bool ir_capture_req_valid(const node_ir_capture_req_t *m)
{
    return m != NULL && m->duration_s >= NODE_PROTO_IR_MIN_DURATION_S &&
           m->duration_s <= NODE_PROTO_IR_MAX_DURATION_S;
}

static bool ir_capture_result_valid(const node_ir_capture_result_t *m)
{
    if (m == NULL) {
        return false;
    }
    if (!ir_protocol_valid(m->protocol) ||
        (m->flags & (uint8_t)~NODE_PROTO_IR_FLAG_MASK) != 0u) {
        return false;
    }
    if (m->addr_bits > 16u || m->cmd_bits > 16u) {
        return false;
    }
    if (!ir_field_fits(m->address, m->addr_bits) || !ir_field_fits(m->command, m->cmd_bits)) {
        return false;
    }
    if (m->raw_count > NODE_PROTO_IR_RAW_COUNT_MAX) {
        return false;
    }
    if (m->line_len > NODE_PROTO_IR_LINE_MAX) {
        return false;
    }
    for (size_t i = 0u; i < (size_t)m->line_len; i++) {
        if (m->line[i] < 0x20u || m->line[i] > 0x7Eu) {
            return false;
        }
    }
    if (NODE_PROTO_IR_HDR_LEN + (size_t)m->line_len > NODE_PROTO_MAX_PAYLOAD) {
        return false;
    }
    return true;
}

static bool ir_send_req_valid(const node_ir_send_req_t *m)
{
    if (m == NULL) {
        return false;
    }
    if (m->protocol < (uint8_t)NODE_PROTO_IR_PROTO_NEC ||
        m->protocol > (uint8_t)NODE_PROTO_IR_PROTO_MAX) {
        return false;
    }
    if ((m->flags & (uint8_t)~NODE_PROTO_IR_SEND_FLAG_MASK) != 0u) {
        return false;
    }
    uint8_t addr_bits = 0u;
    uint8_t cmd_bits = 0u;
    ir_protocol_bits(m->protocol, &addr_bits, &cmd_bits);
    if (!ir_field_fits(m->address, addr_bits) || !ir_field_fits(m->command, cmd_bits)) {
        return false;
    }
    if (m->repeats < NODE_PROTO_IR_MIN_REPEATS || m->repeats > NODE_PROTO_IR_MAX_REPEATS) {
        return false;
    }
    return true;
}

static bool deauth_req_valid(const node_deauth_req_t *m)
{
    if (m == NULL) {
        return false;
    }
    if (!mac_is_unicast(m->bssid) || mac_is_broadcast(m->bssid)) {
        return false;
    }
    if (!m->broadcast) {
        if (!mac_is_unicast(m->client)) {
            return false;
        }
        if (memcmp(m->client, m->bssid, 6u) == 0) {
            return false;
        }
    }
    if (m->channel < 1u || m->channel > 14u) {
        return false;
    }
    if (m->reason == 0u) {
        return false;
    }
    if (m->duration_ms < NODE_PROTO_DEAUTH_MIN_DURATION_MS ||
        m->duration_ms > NODE_PROTO_DEAUTH_MAX_DURATION_MS) {
        return false;
    }
    if (m->interval_ms < NODE_PROTO_DEAUTH_MIN_INTERVAL_MS ||
        m->interval_ms > NODE_PROTO_DEAUTH_MAX_INTERVAL_MS) {
        return false;
    }
    return true;
}

static bool beacon_start_valid(const node_beacon_start_t *m)
{
    if (m == NULL) {
        return false;
    }
    if (m->channel < 1u || m->channel > 14u) {
        return false;
    }
    if (m->interval_ms < NODE_PROTO_BEACON_MIN_INTERVAL_MS ||
        m->interval_ms > NODE_PROTO_BEACON_MAX_INTERVAL_MS) {
        return false;
    }
    if (m->ssid_count < 1u || m->ssid_count > NODE_PROTO_BEACON_MAX_SSIDS) {
        return false;
    }
    for (size_t i = 0; i < (size_t)m->ssid_count; i++) {
        if (m->ssid_len[i] > NODE_PROTO_SSID_MAX) {
            return false;
        }
    }
    return true;
}

static bool pmkid_start_valid(const node_pmkid_start_t *m)
{
    if (m == NULL) {
        return false;
    }
    if (m->channel < 1u || m->channel > 14u) {
        return false;
    }
    if (m->duration_s < NODE_PROTO_PMKID_MIN_DURATION_S ||
        m->duration_s > NODE_PROTO_PMKID_MAX_DURATION_S) {
        return false;
    }
    return true;
}

static bool pmkid_result_valid(const node_pmkid_result_t *m)
{
    if (m == NULL) {
        return false;
    }
    if (m->chunk_total < 1u || m->chunk_total > NODE_PROTO_PMKID_MAX_CHUNKS ||
        m->chunk_idx >= m->chunk_total) {
        return false;
    }
    if (m->total_len < 1u || m->total_len > NODE_PROTO_PMKID_LINE_MAX) {
        return false;
    }
    if (m->kind != (uint8_t)NODE_PMKID_KIND_PMKID && m->kind != (uint8_t)NODE_PMKID_KIND_HS) {
        return false;
    }
    if (m->ssid_len > NODE_PROTO_SSID_MAX) {
        return false;
    }
    if (m->data_len < 1u || m->data_len > NODE_PROTO_PMKID_CHUNK_DATA_MAX) {
        return false;
    }
    if (m->chunk_total > m->total_len) {
        return false;
    }
    if ((uint32_t)m->chunk_idx + (uint32_t)m->data_len > (uint32_t)m->total_len) {
        return false;
    }
    size_t payload = NODE_PROTO_PMKID_HDR_LEN + (size_t)m->ssid_len + (size_t)m->data_len;
    if (payload > NODE_PROTO_MAX_PAYLOAD) {
        return false;
    }
    return true;
}

static bool pmkid_done_valid(const node_pmkid_done_t *m)
{
    if (m == NULL) {
        return false;
    }
    if (m->pmkid_count > NODE_PROTO_PMKID_MAX_FINDINGS ||
        m->hs_count > NODE_PROTO_PMKID_MAX_FINDINGS) {
        return false;
    }
    if (m->stop_reason > (uint8_t)NODE_PMKID_DONE_ABORTED) {
        return false;
    }
    return true;
}

uint16_t node_crc16_ccitt(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    if (data == NULL) {
        return crc;
    }
    for (size_t i = 0; i < len; i++) {
        crc = (uint16_t)(crc ^ ((uint16_t)data[i] << 8));
        for (int bit = 0; bit < 8; bit++) {
            if ((crc & 0x8000u) != 0u) {
                crc = (uint16_t)((uint16_t)(crc << 1) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

bool node_msg_type_valid(uint8_t type)
{
    return type >= (uint8_t)NODE_MSG_PING && type <= (uint8_t)NODE_MSG_IR_SEND_REQ;
}

size_t node_frame_encode(uint8_t *out, size_t cap, uint8_t type, uint8_t flags, uint16_t node_id,
                         uint16_t seq, const uint8_t *payload, size_t payload_len)
{
    if (out == NULL || !node_msg_type_valid(type)) {
        return 0u;
    }
    if (payload_len > NODE_PROTO_MAX_PAYLOAD) {
        return 0u;
    }
    if (payload_len > 0u && payload == NULL) {
        return 0u;
    }
    size_t total = NODE_PROTO_HDR_LEN + payload_len + NODE_PROTO_CRC_LEN;
    if (cap < total) {
        return 0u;
    }
    memcpy(out, k_magic, sizeof(k_magic));
    out[4] = type_min_version(type);
    out[5] = type;
    out[6] = flags;
    put_u16(&out[7], node_id);
    put_u16(&out[9], seq);
    put_u16(&out[11], (uint16_t)payload_len);
    if (payload_len > 0u) {
        memcpy(&out[NODE_PROTO_HDR_LEN], payload, payload_len);
    }
    uint16_t crc = node_crc16_ccitt(out, NODE_PROTO_HDR_LEN + payload_len);
    put_u16(&out[NODE_PROTO_HDR_LEN + payload_len], crc);
    return total;
}

akn_err_t node_frame_decode(const uint8_t *in, size_t in_len, node_frame_t *out)
{
    if (in == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (in_len < NODE_PROTO_HDR_LEN + NODE_PROTO_CRC_LEN || in_len > NODE_PROTO_MAX_FRAME) {
        return AKN_ERR_INVALID_ARG;
    }
    if (memcmp(in, k_magic, sizeof(k_magic)) != 0) {
        return AKN_ERR_INVALID_ARG;
    }
    if (in[4] < (uint8_t)NODE_PROTO_VERSION_MIN || in[4] > (uint8_t)NODE_PROTO_VERSION) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!node_msg_type_valid(in[5])) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (in[4] < type_min_version(in[5])) {
        return AKN_ERR_INVALID_ARG; /* a v1 frame cannot carry a v2-only type */
    }
    uint16_t payload_len = get_u16(&in[11]);
    if ((size_t)payload_len != in_len - NODE_PROTO_HDR_LEN - NODE_PROTO_CRC_LEN) {
        return AKN_ERR_INVALID_ARG;
    }
    uint16_t stored = get_u16(&in[in_len - NODE_PROTO_CRC_LEN]);
    uint16_t actual = node_crc16_ccitt(in, in_len - NODE_PROTO_CRC_LEN);
    if (stored != actual) {
        return AKN_ERR_IO;
    }
    out->version = in[4];
    out->type = in[5];
    out->flags = in[6];
    out->node_id = get_u16(&in[7]);
    out->seq = get_u16(&in[9]);
    out->payload_len = payload_len;
    memset(out->payload, 0, sizeof(out->payload));
    if (payload_len > 0u) {
        memcpy(out->payload, &in[NODE_PROTO_HDR_LEN], (size_t)payload_len);
    }
    return AKN_OK;
}

static size_t encode_empty(uint8_t *out, size_t cap, uint8_t type, uint8_t flags, uint16_t node_id,
                           uint16_t seq)
{
    return node_frame_encode(out, cap, type, flags, node_id, seq, NULL, 0u);
}

size_t node_encode_ping(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq)
{
    return encode_empty(out, cap, (uint8_t)NODE_MSG_PING, flags, node_id, seq);
}

size_t node_encode_status_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                              uint16_t seq)
{
    return encode_empty(out, cap, (uint8_t)NODE_MSG_STATUS_REQ, flags, node_id, seq);
}

size_t node_encode_scan_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq)
{
    return encode_empty(out, cap, (uint8_t)NODE_MSG_SCAN_REQ, flags, node_id, seq);
}

size_t node_encode_beacon_stop(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                               uint16_t seq)
{
    return encode_empty(out, cap, (uint8_t)NODE_MSG_BEACON_STOP, flags, node_id, seq);
}

size_t node_encode_ble_adv_stop(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                uint16_t seq)
{
    return encode_empty(out, cap, (uint8_t)NODE_MSG_BLE_ADV_STOP, flags, node_id, seq);
}

size_t node_encode_pmkid_stop(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                              uint16_t seq)
{
    return encode_empty(out, cap, (uint8_t)NODE_MSG_PMKID_STOP, flags, node_id, seq);
}

size_t node_encode_pong(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq,
                        const node_pong_t *msg)
{
    if (msg == NULL) {
        return 0u;
    }
    uint8_t p[4];
    put_u32(p, msg->uptime_ms);
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_PONG, flags, node_id, seq, p, sizeof(p));
}

akn_err_t node_decode_pong(const node_frame_t *f, node_pong_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_PONG || f->payload_len != 4u) {
        return AKN_ERR_INVALID_ARG;
    }
    out->uptime_ms = get_u32(f->payload);
    return AKN_OK;
}

size_t node_encode_status(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq,
                          const node_status_t *msg)
{
    if (msg == NULL || msg->channel > 14u) {
        return 0u;
    }
    uint8_t p[14];
    put_u32(&p[0], msg->uptime_ms);
    p[4] = msg->channel;
    p[5] = msg->last_error;
    put_u32(&p[6], msg->tx_ok);
    put_u32(&p[10], msg->tx_err);
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_STATUS, flags, node_id, seq, p, sizeof(p));
}

akn_err_t node_decode_status(const node_frame_t *f, node_status_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_STATUS || f->payload_len != 14u) {
        return AKN_ERR_INVALID_ARG;
    }
    out->uptime_ms = get_u32(&f->payload[0]);
    out->channel = f->payload[4];
    out->last_error = f->payload[5];
    out->tx_ok = get_u32(&f->payload[6]);
    out->tx_err = get_u32(&f->payload[10]);
    if (out->channel > 14u) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

size_t node_encode_scan_result(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                               uint16_t seq, const node_scan_result_t *msg)
{
    if (msg == NULL || msg->chunk_total < 1u || msg->chunk_idx >= msg->chunk_total ||
        msg->count > NODE_PROTO_SCAN_CHUNK_APS) {
        return 0u;
    }
    uint8_t p[NODE_PROTO_MAX_PAYLOAD];
    p[0] = msg->chunk_idx;
    p[1] = msg->chunk_total;
    p[2] = msg->count;
    size_t p_len = 3u;
    for (size_t i = 0; i < (size_t)msg->count; i++) {
        const node_scan_ap_t *ap = &msg->aps[i];
        if (ap->ssid_len > NODE_PROTO_SSID_MAX || ap->channel < 1u || ap->channel > 14u ||
            (ap->flags & (uint8_t)~NODE_SCAN_FLAG_MASK) != 0u) {
            return 0u;
        }
        size_t rec = 10u + (size_t)ap->ssid_len;
        if (p_len + rec > NODE_PROTO_MAX_PAYLOAD) {
            return 0u;
        }
        memcpy(&p[p_len], ap->bssid, 6u);
        p[p_len + 6u] = ap->channel;
        p[p_len + 7u] = (uint8_t)ap->rssi;
        p[p_len + 8u] = ap->flags;
        p[p_len + 9u] = ap->ssid_len;
        if (ap->ssid_len > 0u) {
            memcpy(&p[p_len + 10u], ap->ssid, (size_t)ap->ssid_len);
        }
        p_len += rec;
    }
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_SCAN_RESULT, flags, node_id, seq, p,
                             p_len);
}

akn_err_t node_decode_scan_result(const node_frame_t *f, node_scan_result_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_SCAN_RESULT ||
        f->payload_len < 3u) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t idx = f->payload[0];
    uint8_t total = f->payload[1];
    uint8_t count = f->payload[2];
    if (total < 1u || idx >= total || count > NODE_PROTO_SCAN_CHUNK_APS) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->chunk_idx = idx;
    out->chunk_total = total;
    out->count = count;
    size_t pos = 3u;
    for (size_t i = 0; i < (size_t)count; i++) {
        if (pos + 10u > (size_t)f->payload_len) {
            return AKN_ERR_INVALID_ARG;
        }
        node_scan_ap_t *ap = &out->aps[i];
        memcpy(ap->bssid, &f->payload[pos], 6u);
        ap->channel = f->payload[pos + 6u];
        ap->rssi = (int8_t)f->payload[pos + 7u];
        ap->flags = f->payload[pos + 8u];
        ap->ssid_len = f->payload[pos + 9u];
        if (ap->channel < 1u || ap->channel > 14u ||
            (ap->flags & (uint8_t)~NODE_SCAN_FLAG_MASK) != 0u ||
            ap->ssid_len > NODE_PROTO_SSID_MAX) {
            return AKN_ERR_INVALID_ARG;
        }
        pos += 10u;
        if (pos + (size_t)ap->ssid_len > (size_t)f->payload_len) {
            return AKN_ERR_INVALID_ARG;
        }
        if (ap->ssid_len > 0u) {
            memcpy(ap->ssid, &f->payload[pos], (size_t)ap->ssid_len);
        }
        pos += (size_t)ap->ssid_len;
    }
    if (pos != (size_t)f->payload_len) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

size_t node_encode_deauth_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                              uint16_t seq, const node_deauth_req_t *msg)
{
    if (!deauth_req_valid(msg)) {
        return 0u;
    }
    uint8_t p[19];
    memcpy(&p[0], msg->bssid, 6u);
    memcpy(&p[6], msg->client, 6u);
    p[12] = msg->broadcast ? 0x01u : 0x00u;
    p[13] = msg->channel;
    p[14] = msg->reason;
    put_u16(&p[15], msg->duration_ms);
    put_u16(&p[17], msg->interval_ms);
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_DEAUTH_REQ, flags, node_id, seq, p,
                             sizeof(p));
}

akn_err_t node_decode_deauth_req(const node_frame_t *f, node_deauth_req_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_DEAUTH_REQ ||
        f->payload_len != 19u) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    memcpy(out->bssid, &f->payload[0], 6u);
    memcpy(out->client, &f->payload[6], 6u);
    uint8_t flags = f->payload[12];
    if ((flags & (uint8_t)~0x01u) != 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out->broadcast = (flags & 0x01u) != 0u;
    out->channel = f->payload[13];
    out->reason = f->payload[14];
    out->duration_ms = get_u16(&f->payload[15]);
    out->interval_ms = get_u16(&f->payload[17]);
    if (!deauth_req_valid(out)) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

size_t node_encode_deauth_done(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                               uint16_t seq, const node_deauth_done_t *msg)
{
    if (msg == NULL || msg->reason > (uint8_t)NODE_DEAUTH_DONE_ABORTED) {
        return 0u;
    }
    uint8_t p[13];
    put_u32(&p[0], msg->sent);
    put_u32(&p[4], msg->tx_ok);
    put_u32(&p[8], msg->tx_err);
    p[12] = msg->reason;
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_DEAUTH_DONE, flags, node_id, seq, p,
                             sizeof(p));
}

akn_err_t node_decode_deauth_done(const node_frame_t *f, node_deauth_done_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_DEAUTH_DONE ||
        f->payload_len != 13u) {
        return AKN_ERR_INVALID_ARG;
    }
    out->sent = get_u32(&f->payload[0]);
    out->tx_ok = get_u32(&f->payload[4]);
    out->tx_err = get_u32(&f->payload[8]);
    out->reason = f->payload[12];
    if (out->reason > (uint8_t)NODE_DEAUTH_DONE_ABORTED) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

size_t node_encode_beacon_start(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                uint16_t seq, const node_beacon_start_t *msg)
{
    if (!beacon_start_valid(msg)) {
        return 0u;
    }
    uint8_t p[NODE_PROTO_MAX_PAYLOAD];
    p[0] = msg->channel;
    put_u16(&p[1], msg->interval_ms);
    p[3] = msg->ssid_count;
    size_t pos = 4u;
    for (size_t i = 0; i < (size_t)msg->ssid_count; i++) {
        uint8_t len = msg->ssid_len[i];
        if (pos + 1u + (size_t)len > NODE_PROTO_MAX_PAYLOAD) {
            return 0u;
        }
        p[pos] = len;
        pos++;
        if (len > 0u) {
            memcpy(&p[pos], msg->ssids[i], (size_t)len);
            pos += (size_t)len;
        }
    }
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_BEACON_START, flags, node_id, seq, p, pos);
}

akn_err_t node_decode_beacon_start(const node_frame_t *f, node_beacon_start_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_BEACON_START ||
        f->payload_len < 4u) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->channel = f->payload[0];
    out->interval_ms = get_u16(&f->payload[1]);
    out->ssid_count = f->payload[3];
    if (out->channel < 1u || out->channel > 14u ||
        out->interval_ms < NODE_PROTO_BEACON_MIN_INTERVAL_MS ||
        out->interval_ms > NODE_PROTO_BEACON_MAX_INTERVAL_MS || out->ssid_count < 1u ||
        out->ssid_count > NODE_PROTO_BEACON_MAX_SSIDS) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t pos = 4u;
    for (size_t i = 0; i < (size_t)out->ssid_count; i++) {
        if (pos + 1u > (size_t)f->payload_len) {
            return AKN_ERR_INVALID_ARG;
        }
        uint8_t len = f->payload[pos];
        pos++;
        if (len > NODE_PROTO_SSID_MAX || pos + (size_t)len > (size_t)f->payload_len) {
            return AKN_ERR_INVALID_ARG;
        }
        out->ssid_len[i] = len;
        if (len > 0u) {
            memcpy(out->ssids[i], &f->payload[pos], (size_t)len);
            pos += (size_t)len;
        }
    }
    if (pos != (size_t)f->payload_len) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

size_t node_encode_ack(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq,
                       const node_ack_t *msg)
{
    if (msg == NULL || !node_msg_type_valid(msg->acked_type) ||
        msg->status > (uint8_t)NODE_ERR_NOT_RUNNING) {
        return 0u;
    }
    uint8_t p[2] = {msg->acked_type, msg->status};
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_ACK, flags, node_id, seq, p, sizeof(p));
}

akn_err_t node_decode_ack(const node_frame_t *f, node_ack_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_ACK || f->payload_len != 2u) {
        return AKN_ERR_INVALID_ARG;
    }
    out->acked_type = f->payload[0];
    out->status = f->payload[1];
    if (!node_msg_type_valid(out->acked_type) || out->status > (uint8_t)NODE_ERR_NOT_RUNNING) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

size_t node_encode_error(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq,
                         const node_error_t *msg)
{
    if (msg == NULL) {
        return 0u;
    }
    uint8_t p[2];
    put_u16(p, msg->code);
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_ERROR, flags, node_id, seq, p, sizeof(p));
}

akn_err_t node_decode_error(const node_frame_t *f, node_error_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_ERROR || f->payload_len != 2u) {
        return AKN_ERR_INVALID_ARG;
    }
    out->code = get_u16(f->payload);
    return AKN_OK;
}

size_t node_encode_ble_scan_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                uint16_t seq, const node_ble_scan_req_t *msg)
{
    if (msg == NULL || !ble_scan_duration_valid(msg->duration_s)) {
        return 0u;
    }
    uint8_t p[1] = {msg->duration_s};
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_BLE_SCAN_REQ, flags, node_id, seq, p,
                             sizeof(p));
}

akn_err_t node_decode_ble_scan_req(const node_frame_t *f, node_ble_scan_req_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_BLE_SCAN_REQ ||
        f->payload_len != 1u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!ble_scan_duration_valid(f->payload[0])) {
        return AKN_ERR_INVALID_ARG;
    }
    out->duration_s = f->payload[0];
    return AKN_OK;
}

size_t node_encode_ble_scan_result(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                   uint16_t seq, const node_ble_scan_result_t *msg)
{
    if (msg == NULL || msg->chunk_total < 1u ||
        msg->chunk_total > NODE_PROTO_BLE_SCAN_MAX_CHUNKS ||
        msg->chunk_idx >= msg->chunk_total || msg->count > NODE_PROTO_BLE_SCAN_CHUNK_RECORDS) {
        return 0u;
    }
    uint8_t p[NODE_PROTO_MAX_PAYLOAD];
    p[0] = msg->chunk_idx;
    p[1] = msg->chunk_total;
    p[2] = msg->count;
    size_t p_len = 3u;
    for (size_t i = 0u; i < (size_t)msg->count; i++) {
        const node_ble_device_t *d = &msg->devices[i];
        if (!ble_device_valid(d)) {
            return 0u;
        }
        size_t rec = 9u + (size_t)d->adv_len;
        if (p_len + rec > NODE_PROTO_MAX_PAYLOAD) {
            return 0u;
        }
        memcpy(&p[p_len], d->addr, NODE_PROTO_BLE_ADDR_LEN);
        p[p_len + 6u] = d->addr_type;
        p[p_len + 7u] = (uint8_t)d->rssi;
        p[p_len + 8u] = d->adv_len;
        if (d->adv_len > 0u) {
            memcpy(&p[p_len + 9u], d->adv, (size_t)d->adv_len);
        }
        p_len += rec;
    }
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_BLE_SCAN_RESULT, flags, node_id, seq, p,
                             p_len);
}

akn_err_t node_decode_ble_scan_result(const node_frame_t *f, node_ble_scan_result_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_BLE_SCAN_RESULT ||
        f->payload_len < 3u) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t idx = f->payload[0];
    uint8_t total = f->payload[1];
    uint8_t count = f->payload[2];
    if (total < 1u || total > NODE_PROTO_BLE_SCAN_MAX_CHUNKS || idx >= total ||
        count > NODE_PROTO_BLE_SCAN_CHUNK_RECORDS) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->chunk_idx = idx;
    out->chunk_total = total;
    out->count = count;
    size_t pos = 3u;
    for (size_t i = 0u; i < (size_t)count; i++) {
        if (pos + 9u > (size_t)f->payload_len) {
            return AKN_ERR_INVALID_ARG;
        }
        node_ble_device_t *d = &out->devices[i];
        memcpy(d->addr, &f->payload[pos], NODE_PROTO_BLE_ADDR_LEN);
        d->addr_type = f->payload[pos + 6u];
        d->rssi = (int8_t)f->payload[pos + 7u];
        d->adv_len = f->payload[pos + 8u];
        if (!ble_device_valid(d)) {
            return AKN_ERR_INVALID_ARG;
        }
        pos += 9u;
        if (pos + (size_t)d->adv_len > (size_t)f->payload_len) {
            return AKN_ERR_INVALID_ARG;
        }
        if (d->adv_len > 0u) {
            memcpy(d->adv, &f->payload[pos], (size_t)d->adv_len);
        }
        pos += (size_t)d->adv_len;
    }
    if (pos != (size_t)f->payload_len) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

size_t node_encode_ble_adv_start(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                 uint16_t seq, const node_ble_adv_start_t *msg)
{
    if (!ble_adv_start_valid(msg)) {
        return 0u;
    }
    uint8_t p[5];
    p[0] = msg->channel;
    p[1] = msg->mode;
    put_u16(&p[2], msg->interval_ms);
    p[4] = msg->duration_s;
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_BLE_ADV_START, flags, node_id, seq, p,
                             sizeof(p));
}

akn_err_t node_decode_ble_adv_start(const node_frame_t *f, node_ble_adv_start_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_BLE_ADV_START ||
        f->payload_len != 5u) {
        return AKN_ERR_INVALID_ARG;
    }
    node_ble_adv_start_t m;
    m.channel = f->payload[0];
    m.mode = f->payload[1];
    m.interval_ms = get_u16(&f->payload[2]);
    m.duration_s = f->payload[4];
    if (!ble_adv_start_valid(&m)) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = m;
    return AKN_OK;
}

size_t node_encode_pmkid_start(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                               uint16_t seq, const node_pmkid_start_t *msg)
{
    if (!pmkid_start_valid(msg)) {
        return 0u;
    }
    uint8_t p[2] = {msg->channel, msg->duration_s};
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_PMKID_START, flags, node_id, seq, p,
                             sizeof(p));
}

akn_err_t node_decode_pmkid_start(const node_frame_t *f, node_pmkid_start_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_PMKID_START ||
        f->payload_len != 2u) {
        return AKN_ERR_INVALID_ARG;
    }
    node_pmkid_start_t m = {.channel = f->payload[0], .duration_s = f->payload[1]};
    if (!pmkid_start_valid(&m)) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = m;
    return AKN_OK;
}

size_t node_encode_pmkid_result(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                uint16_t seq, const node_pmkid_result_t *msg)
{
    if (!pmkid_result_valid(msg)) {
        return 0u;
    }
    uint8_t p[NODE_PROTO_MAX_PAYLOAD];
    p[0] = msg->chunk_idx;
    p[1] = msg->chunk_total;
    put_u16(&p[2], msg->total_len);
    p[4] = msg->kind;
    p[5] = msg->ssid_len;
    size_t pos = 6u;
    if (msg->ssid_len > 0u) {
        memcpy(&p[pos], msg->ssid, (size_t)msg->ssid_len);
        pos += (size_t)msg->ssid_len;
    }
    memcpy(&p[pos], msg->bssid, 6u);
    pos += 6u;
    memcpy(&p[pos], msg->data, (size_t)msg->data_len);
    pos += (size_t)msg->data_len;
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_PMKID_RESULT, flags, node_id, seq, p, pos);
}

akn_err_t node_decode_pmkid_result(const node_frame_t *f, node_pmkid_result_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_PMKID_RESULT ||
        f->payload_len < NODE_PROTO_PMKID_HDR_LEN + 1u) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->chunk_idx = f->payload[0];
    out->chunk_total = f->payload[1];
    out->total_len = get_u16(&f->payload[2]);
    out->kind = f->payload[4];
    out->ssid_len = f->payload[5];
    if (out->ssid_len > NODE_PROTO_SSID_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t pos = 6u;
    if (pos + (size_t)out->ssid_len + 6u >= (size_t)f->payload_len) {
        return AKN_ERR_INVALID_ARG;
    }
    if (out->ssid_len > 0u) {
        memcpy(out->ssid, &f->payload[pos], (size_t)out->ssid_len);
        pos += (size_t)out->ssid_len;
    }
    memcpy(out->bssid, &f->payload[pos], 6u);
    pos += 6u;
    size_t data_len = (size_t)f->payload_len - pos;
    if (data_len < 1u || data_len > NODE_PROTO_PMKID_CHUNK_DATA_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    out->data_len = (uint8_t)data_len;
    memcpy(out->data, &f->payload[pos], data_len);
    if (!pmkid_result_valid(out)) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

size_t node_encode_pmkid_done(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                              uint16_t seq, const node_pmkid_done_t *msg)
{
    if (!pmkid_done_valid(msg)) {
        return 0u;
    }
    uint8_t p[19];
    put_u32(&p[0], msg->rx_frames);
    put_u32(&p[4], msg->eapol_frames);
    p[8] = msg->pmkid_count;
    p[9] = msg->hs_count;
    put_u32(&p[10], msg->tx_err);
    put_u32(&p[14], msg->rx_err);
    p[18] = msg->stop_reason;
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_PMKID_DONE, flags, node_id, seq, p,
                             sizeof(p));
}

akn_err_t node_decode_pmkid_done(const node_frame_t *f, node_pmkid_done_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_PMKID_DONE ||
        f->payload_len != 19u) {
        return AKN_ERR_INVALID_ARG;
    }
    node_pmkid_done_t m;
    m.rx_frames = get_u32(&f->payload[0]);
    m.eapol_frames = get_u32(&f->payload[4]);
    m.pmkid_count = f->payload[8];
    m.hs_count = f->payload[9];
    m.tx_err = get_u32(&f->payload[10]);
    m.rx_err = get_u32(&f->payload[14]);
    m.stop_reason = f->payload[18];
    if (!pmkid_done_valid(&m)) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = m;
    return AKN_OK;
}

size_t node_encode_nfc_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq,
                           const node_nfc_req_t *msg)
{
    if (!nfc_req_valid(msg)) {
        return 0u;
    }
    uint8_t p[1] = {msg->timeout_s};
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_NFC_REQ, flags, node_id, seq, p,
                             sizeof(p));
}

akn_err_t node_decode_nfc_req(const node_frame_t *f, node_nfc_req_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_NFC_REQ ||
        f->payload_len != 1u) {
        return AKN_ERR_INVALID_ARG;
    }
    node_nfc_req_t m = {.timeout_s = f->payload[0]};
    if (!nfc_req_valid(&m)) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = m;
    return AKN_OK;
}

size_t node_nfc_record_encode(const node_nfc_tag_t *tag, uint8_t out[NODE_PROTO_NFC_RECORD_MAX])
{
    if (tag == NULL || out == NULL || tag->found > 1u ||
        tag->uid_len > NODE_PROTO_NFC_UID_MAX || !nfc_type_valid(tag->type)) {
        return 0u;
    }
    if (tag->found == 0u && (tag->uid_len != 0u || tag->atqa != 0u || tag->sak != 0u ||
                             tag->type != 0u)) {
        return 0u;
    }
    size_t len = NODE_PROTO_NFC_RECORD_HDR_LEN + (size_t)tag->uid_len;
    out[0] = tag->found;
    out[1] = tag->uid_len;
    if (tag->uid_len > 0u) {
        memcpy(&out[2], tag->uid, (size_t)tag->uid_len);
    }
    put_u16(&out[2u + tag->uid_len], tag->atqa);
    out[4u + tag->uid_len] = tag->sak;
    out[5u + tag->uid_len] = tag->type;
    return len;
}

akn_err_t node_nfc_record_decode(const uint8_t *data, size_t len, node_nfc_tag_t *out)
{
    if (data == NULL || out == NULL || len < NODE_PROTO_NFC_RECORD_HDR_LEN ||
        len > NODE_PROTO_NFC_RECORD_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    node_nfc_tag_t m;
    memset(&m, 0, sizeof(m));
    m.found = data[0];
    m.uid_len = data[1];
    if (m.found > 1u || m.uid_len > NODE_PROTO_NFC_UID_MAX ||
        len != NODE_PROTO_NFC_RECORD_HDR_LEN + (size_t)m.uid_len) {
        return AKN_ERR_INVALID_ARG;
    }
    if (m.uid_len > 0u) {
        memcpy(m.uid, &data[2], (size_t)m.uid_len);
    }
    m.atqa = get_u16(&data[2u + m.uid_len]);
    m.sak = data[4u + m.uid_len];
    m.type = data[5u + m.uid_len];
    if (!nfc_type_valid(m.type)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (m.found == 0u && (m.uid_len != 0u || m.atqa != 0u || m.sak != 0u || m.type != 0u)) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = m;
    return AKN_OK;
}

size_t node_encode_nfc_result(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                              uint16_t seq, const node_nfc_result_t *msg)
{
    if (!nfc_result_valid(msg)) {
        return 0u;
    }
    uint8_t p[NODE_PROTO_MAX_PAYLOAD];
    p[0] = msg->chunk_idx;
    p[1] = msg->chunk_total;
    put_u16(&p[2], msg->total_len);
    p[4] = msg->data_len;
    memcpy(&p[5], msg->data, (size_t)msg->data_len);
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_NFC_RESULT, flags, node_id, seq, p,
                             5u + (size_t)msg->data_len);
}

akn_err_t node_decode_nfc_result(const node_frame_t *f, node_nfc_result_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_NFC_RESULT ||
        f->payload_len < NODE_PROTO_NFC_CHUNK_HDR_LEN + 1u) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->chunk_idx = f->payload[0];
    out->chunk_total = f->payload[1];
    out->total_len = get_u16(&f->payload[2]);
    uint8_t data_len = f->payload[4];
    if (NODE_PROTO_NFC_CHUNK_HDR_LEN + (size_t)data_len != (size_t)f->payload_len) {
        return AKN_ERR_INVALID_ARG;
    }
    out->data_len = data_len;
    memcpy(out->data, &f->payload[5], (size_t)data_len);
    if (!nfc_result_valid(out)) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

size_t node_encode_ir_capture_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                  uint16_t seq, const node_ir_capture_req_t *msg)
{
    if (!ir_capture_req_valid(msg)) {
        return 0u;
    }
    uint8_t p[1] = {msg->duration_s};
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_IR_CAPTURE_REQ, flags, node_id, seq, p,
                             sizeof(p));
}

akn_err_t node_decode_ir_capture_req(const node_frame_t *f, node_ir_capture_req_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_IR_CAPTURE_REQ ||
        f->payload_len != 1u) {
        return AKN_ERR_INVALID_ARG;
    }
    node_ir_capture_req_t m = {.duration_s = f->payload[0]};
    if (!ir_capture_req_valid(&m)) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = m;
    return AKN_OK;
}

size_t node_encode_ir_capture_result(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                     uint16_t seq, const node_ir_capture_result_t *msg)
{
    if (!ir_capture_result_valid(msg)) {
        return 0u;
    }
    uint8_t p[NODE_PROTO_MAX_PAYLOAD];
    p[0] = msg->protocol;
    p[1] = msg->flags;
    p[2] = msg->addr_bits;
    p[3] = msg->cmd_bits;
    put_u16(&p[4], msg->address);
    put_u16(&p[6], msg->command);
    put_u16(&p[8], msg->raw_count);
    p[10] = msg->line_len;
    if (msg->line_len > 0u) {
        memcpy(&p[NODE_PROTO_IR_HDR_LEN], msg->line, (size_t)msg->line_len);
    }
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_IR_CAPTURE_RESULT, flags, node_id, seq, p,
                             NODE_PROTO_IR_HDR_LEN + (size_t)msg->line_len);
}

akn_err_t node_decode_ir_capture_result(const node_frame_t *f, node_ir_capture_result_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_IR_CAPTURE_RESULT ||
        f->payload_len < NODE_PROTO_IR_HDR_LEN) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->protocol = f->payload[0];
    out->flags = f->payload[1];
    out->addr_bits = f->payload[2];
    out->cmd_bits = f->payload[3];
    out->address = get_u16(&f->payload[4]);
    out->command = get_u16(&f->payload[6]);
    out->raw_count = get_u16(&f->payload[8]);
    out->line_len = f->payload[10];
    if ((size_t)NODE_PROTO_IR_HDR_LEN + (size_t)out->line_len != (size_t)f->payload_len) {
        return AKN_ERR_INVALID_ARG;
    }
    if (out->line_len > 0u) {
        memcpy(out->line, &f->payload[NODE_PROTO_IR_HDR_LEN], (size_t)out->line_len);
    }
    if (!ir_capture_result_valid(out)) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

size_t node_encode_ir_send_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                               uint16_t seq, const node_ir_send_req_t *msg)
{
    if (!ir_send_req_valid(msg)) {
        return 0u;
    }
    uint8_t p[NODE_PROTO_IR_SEND_LEN];
    p[0] = msg->protocol;
    p[1] = msg->flags;
    put_u16(&p[2], msg->address);
    put_u16(&p[4], msg->command);
    p[6] = msg->repeats;
    return node_frame_encode(out, cap, (uint8_t)NODE_MSG_IR_SEND_REQ, flags, node_id, seq, p,
                             sizeof(p));
}

akn_err_t node_decode_ir_send_req(const node_frame_t *f, node_ir_send_req_t *out)
{
    if (f == NULL || out == NULL || f->type != (uint8_t)NODE_MSG_IR_SEND_REQ ||
        f->payload_len != NODE_PROTO_IR_SEND_LEN) {
        return AKN_ERR_INVALID_ARG;
    }
    node_ir_send_req_t m = {
        .protocol = f->payload[0],
        .flags = f->payload[1],
        .address = get_u16(&f->payload[2]),
        .command = get_u16(&f->payload[4]),
        .repeats = f->payload[6],
    };
    if (!ir_send_req_valid(&m)) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = m;
    return AKN_OK;
}

const char *node_nfc_type_str(uint8_t type)
{
    switch (type) {
        case NODE_NFC_TYPE_NTAG213:
            return "NTAG213";
        case NODE_NFC_TYPE_NTAG215:
            return "NTAG215";
        case NODE_NFC_TYPE_NTAG216:
            return "NTAG216";
        case NODE_NFC_TYPE_ULTRALIGHT:
            return "Ultralight";
        case NODE_NFC_TYPE_TYPE2:
            return "Type 2";
        case NODE_NFC_TYPE_CLASSIC_MINI:
            return "Classic Mini";
        case NODE_NFC_TYPE_CLASSIC_1K:
            return "Classic 1K";
        case NODE_NFC_TYPE_CLASSIC_4K:
            return "Classic 4K";
        case NODE_NFC_TYPE_ISO_DEP:
            return "ISO-DEP";
        default:
            return "unknown";
    }
}

const char *node_msg_type_str(uint8_t type)
{
    switch (type) {
        case NODE_MSG_PING:
            return "ping";
        case NODE_MSG_PONG:
            return "pong";
        case NODE_MSG_STATUS_REQ:
            return "status_req";
        case NODE_MSG_STATUS:
            return "status";
        case NODE_MSG_SCAN_REQ:
            return "scan_req";
        case NODE_MSG_SCAN_RESULT:
            return "scan_result";
        case NODE_MSG_DEAUTH_REQ:
            return "deauth_req";
        case NODE_MSG_DEAUTH_DONE:
            return "deauth_done";
        case NODE_MSG_BEACON_START:
            return "beacon_start";
        case NODE_MSG_BEACON_STOP:
            return "beacon_stop";
        case NODE_MSG_ACK:
            return "ack";
        case NODE_MSG_ERROR:
            return "error";
        case NODE_MSG_BLE_SCAN_REQ:
            return "ble_scan_req";
        case NODE_MSG_BLE_SCAN_RESULT:
            return "ble_scan_result";
        case NODE_MSG_BLE_ADV_START:
            return "ble_adv_start";
        case NODE_MSG_BLE_ADV_STOP:
            return "ble_adv_stop";
        case NODE_MSG_PMKID_START:
            return "pmkid_start";
        case NODE_MSG_PMKID_RESULT:
            return "pmkid_result";
        case NODE_MSG_PMKID_STOP:
            return "pmkid_stop";
        case NODE_MSG_PMKID_DONE:
            return "pmkid_done";
        case NODE_MSG_NFC_REQ:
            return "nfc_req";
        case NODE_MSG_NFC_RESULT:
            return "nfc_result";
        case NODE_MSG_IR_CAPTURE_REQ:
            return "ir_capture_req";
        case NODE_MSG_IR_CAPTURE_RESULT:
            return "ir_capture_result";
        case NODE_MSG_IR_SEND_REQ:
            return "ir_send_req";
        default:
            return "unknown";
    }
}
