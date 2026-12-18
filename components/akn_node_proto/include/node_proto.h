/*
 * node_proto.h — ESP-NOW helper-node wire protocol v2 (AKN-0029/AKN-0031,
 * ADR-0076/ADR-0078). Pure: no ESP-IDF header, host-tested; shared by the
 * ESP32-C3 node firmware (node/) and the AKN main-side Node Link port
 * (components/akn_node_link).
 *
 * Frame layout (big-endian multi-byte fields, ESP-NOW payload <= 250 octets):
 *   octet  0..3   magic   "AKN2" (41 4B 4E 32)
 *   octet  4      version 1 for the original Wi-Fi message types (1..12),
 *                 2 for the BLE/PMKID message types (13..20), 3 for the
 *                 optional NFC/IR types (21..25); the decoder accepts
 *                 versions 1..3 and refuses a version older than the type's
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
 *   BLE_SCAN_REQ  duration_s u8 (1..5 s)
 *   BLE_SCAN_RESULT chunk_idx u8, chunk_total u8, count u8, then count records:
 *                 addr 6, addr_type u8 (0..3), rssi i8, adv_len u8 (0..31),
 *                 adv[adv_len] (raw AD bytes; name parsing is on the main side)
 *   BLE_ADV_START channel u8 (0 = all, 37/38/39), mode u8 (node_ble_adv_mode_t),
 *                 interval_ms u16 (100..1000), duration_s u8 (5..60; the node
 *                 stops itself at 60 s at the latest)
 *   BLE_ADV_STOP  empty
 *   PMKID_START   channel u8 (1..14), duration_s u8 (5..60; passive, no TX)
 *   PMKID_RESULT  chunk_idx u8, chunk_total u8, total_len u16, kind u8
 *                 (node_pmkid_kind_t), ssid_len u8, ssid[ssid_len], bssid 6,
 *                 then that chunk's bytes of the hashcat 22000 line
 *   PMKID_STOP    empty
 *   PMKID_DONE    rx_frames u32, eapol_frames u32, pmkid_count u8, hs_count u8,
 *                 tx_err u32, rx_err u32, stop_reason u8
 *   NFC_REQ       timeout_s u8 (1..5 s)
 *   NFC_RESULT    chunk_idx u8, chunk_total u8 (1..4), total_len u16 (6..16),
 *                 data_len u8, chunk bytes of the tag record: found u8,
 *                 uid_len u8 (0..10), uid[uid_len], atqa u16, sak u8,
 *                 type u8 (node_nfc_type_t)
 *   IR_CAPTURE_REQ duration_s u8 (2..10 s)
 *   IR_CAPTURE_RESULT protocol u8, flags u8 (repeat/toggle), addr_bits u8,
 *                 cmd_bits u8, address u16, command u16, raw_count u16
 *                 (0..256), line_len u8, line[line_len] (printable summary)
 *   IR_SEND_REQ   protocol u8 (1..7), flags u8 (bit0 toggle), address u16,
 *                 command u16, repeats u8 (1..3)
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
#define NODE_PROTO_VERSION                0x03u /* current protocol version */
#define NODE_PROTO_VERSION_V1             0x01u /* original 12 Wi-Fi types */
#define NODE_PROTO_VERSION_V2             0x02u /* BLE + PMKID types 13..20 */
#define NODE_PROTO_VERSION_MIN            NODE_PROTO_VERSION_V1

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

/* BLE second-radio bounds (AKN-0031, ADR-0078). */
#define NODE_PROTO_BLE_ADDR_LEN           6u
#define NODE_PROTO_BLE_ADDR_TYPE_MAX      3u
#define NODE_PROTO_BLE_ADV_DATA_MAX       31u /* legacy advertising payload */
#define NODE_PROTO_BLE_SCAN_MAX_DEVICES   24u
#define NODE_PROTO_BLE_SCAN_CHUNK_RECORDS 6u
#define NODE_PROTO_BLE_SCAN_MAX_CHUNKS    24u
#define NODE_PROTO_BLE_SCAN_MIN_DURATION_S 1u
#define NODE_PROTO_BLE_SCAN_MAX_DURATION_S 5u
#define NODE_PROTO_BLE_ADV_MIN_INTERVAL_MS 100u
#define NODE_PROTO_BLE_ADV_MAX_INTERVAL_MS 1000u
#define NODE_PROTO_BLE_ADV_MIN_DURATION_S 5u
#define NODE_PROTO_BLE_ADV_MAX_DURATION_S 60u
#define NODE_PROTO_BLE_CHANNEL_ALL        0u
#define NODE_PROTO_BLE_CHANNEL_37         37u
#define NODE_PROTO_BLE_CHANNEL_38         38u
#define NODE_PROTO_BLE_CHANNEL_39         39u
#define NODE_PROTO_BLE_ADV_MAX_DURATION_MS 60000u

/* Passive PMKID / 4-way handshake capture over 802.11 RX (AKN-0032, ADR-0079).
 * No deauth/trigger is sent by the node in this message set. */
#define NODE_PROTO_PMKID_MIN_DURATION_S  5u
#define NODE_PROTO_PMKID_MAX_DURATION_S  60u
#define NODE_PROTO_PMKID_MAX_FINDINGS    16u
#define NODE_PROTO_PMKID_MAX_CHUNKS      16u
#define NODE_PROTO_PMKID_LINE_MAX        1400u /* WPA22000_LINE_MAX */
#define NODE_PROTO_PMKID_HDR_LEN         12u   /* fixed result header without SSID */
#define NODE_PROTO_PMKID_CHUNK_DATA_MAX  (NODE_PROTO_MAX_PAYLOAD - NODE_PROTO_PMKID_HDR_LEN)

/* Optional C3 backup peripherals: RC522 NFC read + IR capture/transmit
 * (AKN-0036, ADR-0084). Neither uses the 2.4 GHz radio; the node serialises
 * them with radio commands because the command loop is single-threaded. */
#define NODE_PROTO_NFC_UID_MAX            10u
#define NODE_PROTO_NFC_MIN_TIMEOUT_S      1u
#define NODE_PROTO_NFC_MAX_TIMEOUT_S      5u
#define NODE_PROTO_NFC_MAX_CHUNKS         4u
#define NODE_PROTO_NFC_RECORD_HDR_LEN     6u
#define NODE_PROTO_NFC_RECORD_MAX         (NODE_PROTO_NFC_RECORD_HDR_LEN + NODE_PROTO_NFC_UID_MAX)
#define NODE_PROTO_NFC_CHUNK_HDR_LEN      5u
#define NODE_PROTO_NFC_CHUNK_DATA_MAX     (NODE_PROTO_MAX_PAYLOAD - NODE_PROTO_NFC_CHUNK_HDR_LEN)

#define NODE_PROTO_IR_PROTO_RAW           0u
#define NODE_PROTO_IR_PROTO_NEC           1u
#define NODE_PROTO_IR_PROTO_NECX          2u
#define NODE_PROTO_IR_PROTO_RC5           3u
#define NODE_PROTO_IR_PROTO_RC6           4u
#define NODE_PROTO_IR_PROTO_SIRC12        5u
#define NODE_PROTO_IR_PROTO_SIRC15        6u
#define NODE_PROTO_IR_PROTO_SIRC20        7u
#define NODE_PROTO_IR_PROTO_MAX           NODE_PROTO_IR_PROTO_SIRC20
#define NODE_PROTO_IR_MIN_DURATION_S      2u
#define NODE_PROTO_IR_MAX_DURATION_S      10u
#define NODE_PROTO_IR_FLAG_REPEAT         0x01u
#define NODE_PROTO_IR_FLAG_TOGGLE         0x02u
#define NODE_PROTO_IR_FLAG_MASK           0x03u
#define NODE_PROTO_IR_SEND_FLAG_TOGGLE    0x01u
#define NODE_PROTO_IR_SEND_FLAG_MASK      0x01u
#define NODE_PROTO_IR_RAW_COUNT_MAX       256u /* IR_MAX_DURATIONS */
#define NODE_PROTO_IR_LINE_MAX            64u
#define NODE_PROTO_IR_HDR_LEN             11u
#define NODE_PROTO_IR_SEND_LEN            7u
#define NODE_PROTO_IR_MIN_REPEATS         1u
#define NODE_PROTO_IR_MAX_REPEATS         3u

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
    /* Version 2 (AKN-0031): BLE second radio on the C3 helper node. */
    NODE_MSG_BLE_SCAN_REQ = 13,
    NODE_MSG_BLE_SCAN_RESULT = 14,
    NODE_MSG_BLE_ADV_START = 15,
    NODE_MSG_BLE_ADV_STOP = 16,
    /* Version 2 (AKN-0032): passive PMKID/handshake capture on the C3 node. */
    NODE_MSG_PMKID_START = 17,
    NODE_MSG_PMKID_RESULT = 18,
    NODE_MSG_PMKID_STOP = 19,
    NODE_MSG_PMKID_DONE = 20,
    /* Version 3 (AKN-0036, ADR-0084): optional RC522 NFC read + IR on the C3. */
    NODE_MSG_NFC_REQ = 21,
    NODE_MSG_NFC_RESULT = 22,
    NODE_MSG_IR_CAPTURE_REQ = 23,
    NODE_MSG_IR_CAPTURE_RESULT = 24,
    NODE_MSG_IR_SEND_REQ = 25,
} node_msg_type_t;

/* Card type code in NFC_RESULT (numerically equal to nfc_tech_t, so the pure
 * nfc_ident() result maps without a table). */
typedef enum {
    NODE_NFC_TYPE_UNKNOWN = 0,
    NODE_NFC_TYPE_NTAG213 = 1,
    NODE_NFC_TYPE_NTAG215 = 2,
    NODE_NFC_TYPE_NTAG216 = 3,
    NODE_NFC_TYPE_ULTRALIGHT = 4,
    NODE_NFC_TYPE_TYPE2 = 5,
    NODE_NFC_TYPE_CLASSIC_MINI = 6,
    NODE_NFC_TYPE_CLASSIC_1K = 7,
    NODE_NFC_TYPE_CLASSIC_4K = 8,
    NODE_NFC_TYPE_ISO_DEP = 9,
} node_nfc_type_t;

/* BLE advertising modes (wire values match the BLE spam presets). */
typedef enum {
    NODE_BLE_ADV_FLOOD = 1,
    NODE_BLE_ADV_UUID_SPAM = 2,
    NODE_BLE_ADV_NAME_SPOOF = 3,
    NODE_BLE_ADV_IBEACON = 4,
    NODE_BLE_ADV_EDDYSTONE = 5,
} node_ble_adv_mode_t;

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

typedef enum {
    NODE_PMKID_KIND_PMKID = 1,
    NODE_PMKID_KIND_HS = 2,
} node_pmkid_kind_t;

typedef enum {
    NODE_PMKID_DONE_COMPLETED = 0,
    NODE_PMKID_DONE_STOPPED = 1,
    NODE_PMKID_DONE_ERROR = 2,
    NODE_PMKID_DONE_ABORTED = 3,
} node_pmkid_done_reason_t;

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

typedef struct {
    uint8_t duration_s;
} node_ble_scan_req_t;

typedef struct {
    uint8_t addr[NODE_PROTO_BLE_ADDR_LEN];
    uint8_t addr_type;
    int8_t rssi;
    uint8_t adv_len;
    uint8_t adv[NODE_PROTO_BLE_ADV_DATA_MAX];
} node_ble_device_t;

typedef struct {
    uint8_t chunk_idx;
    uint8_t chunk_total;
    uint8_t count;
    node_ble_device_t devices[NODE_PROTO_BLE_SCAN_CHUNK_RECORDS];
} node_ble_scan_result_t;

typedef struct {
    uint8_t channel; /* 0 all, 37/38/39 */
    uint8_t mode;    /* node_ble_adv_mode_t */
    uint16_t interval_ms;
    uint8_t duration_s;
} node_ble_adv_start_t;

typedef struct {
    uint8_t channel;    /* 1..14 */
    uint8_t duration_s; /* 5..60 */
} node_pmkid_start_t;

typedef struct {
    uint8_t chunk_idx;  /* 0-based */
    uint8_t chunk_total; /* 1..16 */
    uint16_t total_len; /* full 22000 line length, 1..1400 */
    uint8_t kind;       /* node_pmkid_kind_t */
    uint8_t ssid_len;
    uint8_t ssid[NODE_PROTO_SSID_MAX];
    uint8_t bssid[6];
    uint8_t data_len;
    uint8_t data[NODE_PROTO_PMKID_CHUNK_DATA_MAX];
} node_pmkid_result_t;

typedef struct {
    uint32_t rx_frames;
    uint32_t eapol_frames;
    uint8_t pmkid_count;
    uint8_t hs_count;
    uint32_t tx_err;
    uint32_t rx_err;
    uint8_t stop_reason; /* node_pmkid_done_reason_t */
} node_pmkid_done_t;

typedef struct {
    uint8_t timeout_s; /* 1..5 */
} node_nfc_req_t;

typedef struct {
    uint8_t found; /* 0 no tag, 1 a tag answered */
    uint8_t uid_len;
    uint8_t uid[NODE_PROTO_NFC_UID_MAX];
    uint16_t atqa; /* SENS_RES, MSB first as in nfc_tag_t */
    uint8_t sak;
    uint8_t type; /* node_nfc_type_t */
} node_nfc_tag_t;

typedef struct {
    uint8_t chunk_idx;   /* 0-based */
    uint8_t chunk_total; /* 1..4 */
    uint16_t total_len;  /* tag record length, 6..16 */
    uint8_t data_len;
    uint8_t data[NODE_PROTO_NFC_CHUNK_DATA_MAX];
} node_nfc_result_t;

typedef struct {
    uint8_t duration_s; /* 2..10 */
} node_ir_capture_req_t;

typedef struct {
    uint8_t protocol;  /* node_ir_protocol_t */
    uint8_t flags;     /* NODE_PROTO_IR_FLAG_REPEAT | TOGGLE */
    uint8_t addr_bits;
    uint8_t cmd_bits;
    uint16_t address;
    uint16_t command;
    uint16_t raw_count; /* 0..256 */
    uint8_t line_len;
    uint8_t line[NODE_PROTO_IR_LINE_MAX]; /* printable summary, not NUL-terminated */
} node_ir_capture_result_t;

typedef struct {
    uint8_t protocol; /* 1..7 (a known protocol; raw has no timings to send) */
    uint8_t flags;    /* bit0 toggle */
    uint16_t address;
    uint16_t command;
    uint8_t repeats; /* total frames, 1..3 */
} node_ir_send_req_t;

/* CRC16-CCITT (poly 0x1021, init 0xFFFF) over data[0..len-1]; "123456789" = 0x29B1. */
uint16_t node_crc16_ccitt(const uint8_t *data, size_t len);

/* True for the defined message types (v1: 1..12, v2: 13..20). */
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
size_t node_encode_ble_adv_stop(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                uint16_t seq);
size_t node_encode_pmkid_stop(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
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
size_t node_encode_ble_scan_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                uint16_t seq, const node_ble_scan_req_t *msg);
size_t node_encode_ble_scan_result(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                   uint16_t seq, const node_ble_scan_result_t *msg);
size_t node_encode_ble_adv_start(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                 uint16_t seq, const node_ble_adv_start_t *msg);
size_t node_encode_pmkid_start(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                               uint16_t seq, const node_pmkid_start_t *msg);
size_t node_encode_pmkid_result(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                uint16_t seq, const node_pmkid_result_t *msg);
size_t node_encode_pmkid_done(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                              uint16_t seq, const node_pmkid_done_t *msg);
size_t node_encode_nfc_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id, uint16_t seq,
                           const node_nfc_req_t *msg);
size_t node_encode_nfc_result(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                              uint16_t seq, const node_nfc_result_t *msg);
size_t node_encode_ir_capture_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                  uint16_t seq, const node_ir_capture_req_t *msg);
size_t node_encode_ir_capture_result(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                                     uint16_t seq, const node_ir_capture_result_t *msg);
size_t node_encode_ir_send_req(uint8_t *out, size_t cap, uint8_t flags, uint16_t node_id,
                               uint16_t seq, const node_ir_send_req_t *msg);

/* NFC tag record (the reassembled NFC_RESULT bytes): found, uid_len, uid,
 * atqa (big-endian), sak, type. encode returns the record length (6..16) or
 * 0 when the tag is invalid. */
size_t node_nfc_record_encode(const node_nfc_tag_t *tag, uint8_t out[NODE_PROTO_NFC_RECORD_MAX]);
akn_err_t node_nfc_record_decode(const uint8_t *data, size_t len, node_nfc_tag_t *out);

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
akn_err_t node_decode_ble_scan_req(const node_frame_t *f, node_ble_scan_req_t *out);
akn_err_t node_decode_ble_scan_result(const node_frame_t *f, node_ble_scan_result_t *out);
akn_err_t node_decode_ble_adv_start(const node_frame_t *f, node_ble_adv_start_t *out);
akn_err_t node_decode_pmkid_start(const node_frame_t *f, node_pmkid_start_t *out);
akn_err_t node_decode_pmkid_result(const node_frame_t *f, node_pmkid_result_t *out);
akn_err_t node_decode_pmkid_done(const node_frame_t *f, node_pmkid_done_t *out);
akn_err_t node_decode_nfc_req(const node_frame_t *f, node_nfc_req_t *out);
akn_err_t node_decode_nfc_result(const node_frame_t *f, node_nfc_result_t *out);
akn_err_t node_decode_ir_capture_req(const node_frame_t *f, node_ir_capture_req_t *out);
akn_err_t node_decode_ir_capture_result(const node_frame_t *f, node_ir_capture_result_t *out);
akn_err_t node_decode_ir_send_req(const node_frame_t *f, node_ir_send_req_t *out);

/* Static labels, never NULL. */
const char *node_msg_type_str(uint8_t type);
const char *node_nfc_type_str(uint8_t type);
