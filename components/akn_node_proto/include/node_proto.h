/*
 * node_proto.h — AKN-0029 ESP-NOW helper-node wire protocol v1 (ADR-0076).
 * Pure: no ESP-IDF header, host-tested; shared by the ESP32-C3 node firmware
 * (node/) and the future AKN main-side Node Link port (AKN-0030).
 *
 * Frame layout (big-endian multi-byte fields, ESP-NOW payload <= 250 octets):
 *   octet  0..3   magic   "AKN2" (41 4B 4E 32)
 *   octet  4      version 1
 *   octet  5      type    node_msg_type_t (unknown types are refused)
 *   octet  6      flags   NODE_FLAG_* (informational)
 *   octet  7..8   node_id 0 = broadcast/any node, else the target node id
 *   octet  9..10  seq     request/response correlation
 *   octet 11..12  length  payload length, 0..NODE_PROTO_MAX_PAYLOAD (235)
 *   octet 13..    payload
 *   last 2        CRC16-CCITT (poly 0x1021, init 0xFFFF) over header+payload
 *
 * Message payloads:
 *   PING / STATUS_REQ / SCAN_REQ / BEACON_STOP   empty
 *   PONG          uptime_ms u32
 *   STATUS        uptime_ms u32, channel u8, last_error u8, tx_ok u32, tx_err u32
 *   SCAN_RESULT   chunk_idx u8, chunk_total u8, count u8, then count records:
 *                 bssid 6, channel u8, rssi i8, flags u8, ssid_len u8, ssid[ssid_len]
 *   DEAUTH_REQ    bssid 6, client 6, flags u8 (bit0 broadcast), channel u8,
 *                 reason u8, duration_ms u16, interval_ms u16
 *   DEAUTH_DONE   sent u32, tx_ok u32, tx_err u32, reason u8
 *   BEACON_START  channel u8, interval_ms u16, ssid_count u8, then ssid_count entries:
 *                 ssid_len u8, ssid[ssid_len]
 *   ACK           acked_type u8, status u8 (node_err_code_t)
 *   ERROR         code u16 (node_err_code_t)
 *
 * Limits: a scan chunk carries at most NODE_PROTO_SCAN_CHUNK_APS records and must
 * fit in NODE_PROTO_MAX_PAYLOAD (6 long SSIDs do not fit; the node packs greedily),
 * a beacon list at most NODE_PROTO_BEACON_MAX_SSIDS SSIDs of up to 32 bytes, and
 * the deauth/beacon parameters are bounded to the lab policy values below.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define NODE_PROTO_MAGIC_0                0x41u /* 'A' */
#define NODE_PROTO_MAGIC_1                0x4Bu /* 'K' */
#define NODE_PROTO_MAGIC_2                0x4Eu /* 'N' */
#define NODE_PROTO_MAGIC_3                0x32u /* '2' */
#define NODE_PROTO_VERSION                0x01u

/* ESP-NOW payload maximum (IDF esp_now max is 250 octets). */
#define NODE_PROTO_MAX_FRAME              250u
#define NODE_PROTO_HDR_LEN                13u
#define NODE_PROTO_CRC_LEN                2u
#define NODE_PROTO_MAX_PAYLOAD            (NODE_PROTO_MAX_FRAME - NODE_PROTO_HDR_LEN - NODE_PROTO_CRC_LEN)

#define NODE_PROTO_FLAG_NONE              0x00u
#define NODE_PROTO_FLAG_REPLY             0x01u

#define NODE_PROTO_SSID_MAX               32u
#define NODE_PROTO_SCAN_MAX_APS           32u
#define NODE_PROTO_SCAN_CHUNK_APS         6u
#define NODE_PROTO_BEACON_MAX_SSIDS       4u
#define NODE_PROTO_SCAN_TIMEOUT_MS        3000u
#define NODE_PROTO_BEACON_MAX_DURATION_MS 60000u

#define NODE_PROTO_DEAUTH_MIN_DURATION_MS 100u
#define NODE_PROTO_DEAUTH_MAX_DURATION_MS 3000u
#define NODE_PROTO_DEAUTH_MIN_INTERVAL_MS 20u
#define NODE_PROTO_DEAUTH_MAX_INTERVAL_MS 500u
#define NODE_PROTO_BEACON_MIN_INTERVAL_MS 20u
#define NODE_PROTO_BEACON_MAX_INTERVAL_MS 1000u

/* Scan record flags. */
#define NODE_SCAN_FLAG_PRIVACY            0x01u
#define NODE_SCAN_FLAG_MASK               0x01u

typedef enum {
    NODE_MSG_PING = 1,
    NODE_MSG_PONG = 2,
    NODE_MSG_STATUS_REQ = 3,
    NODE_MSG_STATUS = 4,
    NODE_MSG_SCAN_REQ = 5,
    NODE_MSG_SCAN_RESULT = 6,
    NODE_MSG_DEAUTH_REQ = 7,
    NODE_MSG_DEAUTH_DONE = 8,
    NODE_MSG_BEACON_START = 9,
    NODE_MSG_BEACON_STOP = 10,
    NODE_MSG_ACK = 11,
    NODE_MSG_ERROR = 12,
} node_msg_type_t;

typedef enum {
    NODE_ERR_NONE = 0,
    NODE_ERR_BAD_FRAME = 1,
    NODE_ERR_INVALID_ARG = 2,
    NODE_ERR_BUSY = 3,
    NODE_ERR_RADIO = 4,
    NODE_ERR_UNSUPPORTED = 5,
    NODE_ERR_NOT_RUNNING = 6,
} node_err_code_t;

typedef enum {
    NODE_DEAUTH_DONE_COMPLETED = 0,
    NODE_DEAUTH_DONE_ERROR = 1,
    NODE_DEAUTH_DONE_ABORTED = 2,
} node_deauth_done_reason_t;

typedef struct {
    uint8_t version;
    uint8_t type;
    uint8_t flags;
    uint16_t node_id;
    uint16_t seq;
    uint16_t payload_len;
    uint8_t payload[NODE_PROTO_MAX_PAYLOAD];
} node_frame_t;

typedef struct {
    uint32_t uptime_ms;
} node_pong_t;

typedef struct {
    uint32_t uptime_ms;
    uint8_t channel;
    uint8_t last_error;
    uint32_t tx_ok;
    uint32_t tx_err;
} node_status_t;

typedef struct {
    uint8_t bssid[6];
    uint8_t channel;
    int8_t rssi;
    uint8_t flags;
    uint8_t ssid_len;
    uint8_t ssid[NODE_PROTO_SSID_MAX];
} node_scan_ap_t;

typedef struct {
    uint8_t chunk_idx;
    uint8_t chunk_total;
    uint8_t count;
    node_scan_ap_t aps[NODE_PROTO_SCAN_CHUNK_APS];
} node_scan_result_t;

typedef struct {
    uint8_t bssid[6];
    uint8_t client[6];
    bool broadcast;
    uint8_t channel;
    uint8_t reason;
    uint16_t duration_ms;
    uint16_t interval_ms;
} node_deauth_req_t;

typedef struct {
    uint32_t sent;
    uint32_t tx_ok;
    uint32_t tx_err;
    uint8_t reason;
} node_deauth_done_t;

typedef struct {
    uint8_t channel;
    uint16_t interval_ms;
    uint8_t ssid_count;
    uint8_t ssid_len[NODE_PROTO_BEACON_MAX_SSIDS];
    uint8_t ssids[NODE_PROTO_BEACON_MAX_SSIDS][NODE_PROTO_SSID_MAX];
} node_beacon_start_t;

typedef struct {
    uint8_t acked_type;
    uint8_t status;
} node_ack_t;

typedef struct {
    uint16_t code;
} node_error_t;

/* CRC16-CCITT (poly 0x1021, init 0xFFFF) over data[0..len-1]; "123456789" = 0x29B1. */
uint16_t node_crc16_ccitt(const uint8_t *data, size_t len);

/* True for the twelve defined message types. */
bool node_msg_type_valid(uint8_t type);

/*
 * Encode a frame into out[0..total-1] and return its length (13 + payload + 2),
 * or 0 for a bad argument, an unknown type, a payload longer than 235 octets
 * or a buffer shorter than the frame. payload may be NULL only when len is 0.
 */
size_t node_frame_encode(uint8_t *out, size_t cap, uint8_t type, uint8_t flags, uint16_t node_id,
                         uint16_t seq, const uint8_t *payload, size_t payload_len);

/*
 * Decode and validate one frame. Returns AKN_OK, AKN_ERR_INVALID_ARG for a NULL
 * pointer, a truncated/oversized frame, bad magic/version or a length field that
 * does not match the buffer, AKN_ERR_NOT_SUPPORTED for an unknown type and
 * AKN_ERR_IO for a CRC mismatch.
 */
akn_err_t node_frame_decode(const uint8_t *in, size_t in_len, node_frame_t *out);

/* Empty-payload requests. */
size_t node_encode_ping(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq);
size_t node_encode_status_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                              uint16_t seq);
size_t node_encode_scan_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                            uint16_t seq);
size_t node_encode_beacon_stop(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                               uint16_t seq);

/* Typed encoders: return the frame length or 0 on invalid content/capacity. */
size_t node_encode_pong(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq,
                        const node_pong_t *msg);
size_t node_encode_status(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq,
                          const node_status_t *msg);
size_t node_encode_scan_result(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                               uint16_t seq, const node_scan_result_t *msg);
size_t node_encode_deauth_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                              uint16_t seq, const node_deauth_req_t *msg);
size_t node_encode_deauth_done(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                               uint16_t seq, const node_deauth_done_t *msg);
size_t node_encode_beacon_start(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                uint16_t seq, const node_beacon_start_t *msg);
size_t node_encode_ack(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq,
                       const node_ack_t *msg);
size_t node_encode_error(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq,
                         const node_error_t *msg);

/* Typed decoders over an already validated frame: AKN_ERR_INVALID_ARG when the
 * type does not match or the payload length/content is out of bounds. */
akn_err_t node_decode_pong(const node_frame_t *f, node_pong_t *out);
akn_err_t node_decode_status(const node_frame_t *f, node_status_t *out);
akn_err_t node_decode_scan_result(const node_frame_t *f, node_scan_result_t *out);
akn_err_t node_decode_deauth_req(const node_frame_t *f, node_deauth_req_t *out);
akn_err_t node_decode_deauth_done(const node_frame_t *f, node_deauth_done_t *out);
akn_err_t node_decode_beacon_start(const node_frame_t *f, node_beacon_start_t *out);
akn_err_t node_decode_ack(const node_frame_t *f, node_ack_t *out);
akn_err_t node_decode_error(const node_frame_t *f, node_error_t *out);

/* Static labels, never NULL. */
const char *node_msg_type_str(uint8_t type);
