/*
 * node_link.h — pure AKN main-side Node Link core (TASKS.md AKN-0030,
 * ADR-0077): ESP-NOW helper-node discovery, request/response matching and
 * command state machines over the pure node_proto codec.
 *
 * No ESP-IDF header, no clock, no radio call: timestamps come from the caller
 * (now_us), outbound frames go through a caller-supplied send callback and
 * received frames are fed in through node_link_on_frame(). Every transition,
 * retry and counter is host-testable.
 *
 * State model (one operation at a time):
 *   IDLE --discover()--> DISCOVER --window elapsed--> IDLE(ok, nodes)
 *   IDLE --ping()------> PING ----PONG--> IDLE(ok)
 *   IDLE --status()----> STATUS --STATUS--> IDLE(ok)
 *   IDLE --scan()------> SCAN ----all chunks--> IDLE(ok, scan)
 *   IDLE --deauth()----> DEAUTH --DEAUTH_DONE--> IDLE(ok, counters)
 *   IDLE --beacon_start()--> BEACON_START --ACK--> BEACON_ACTIVE
 *   BEACON_ACTIVE --duration elapsed--> BEACON_STOP (auto BEACON_STOP) --> IDLE
 *   BEACON_ACTIVE --beacon_stop()--> BEACON_STOP --> IDLE
 *   BEACON_ACTIVE --(node 60 s auto-stop)--> IDLE(ok, auto-stop)
 *   IDLE --ble_scan()--> BLE_SCAN --all chunks--> IDLE(ok, ble_scan)
 *   IDLE --ble_adv_start()--> BLE_ADV_START --ACK--> BLE_ADV_ACTIVE
 *   BLE_ADV_ACTIVE --duration elapsed--> BLE_ADV_STOP (auto BLE_ADV_STOP) --> IDLE
 *   BLE_ADV_ACTIVE --ble_adv_stop()--> BLE_ADV_STOP --> IDLE
 *   BLE_ADV_ACTIVE --(node 60 s auto-stop)--> IDLE(ok, auto-stop)
 *   IDLE --pmkid_start()--> PMKID_START --ACK--> PMKID_RUNNING
 *   PMKID_RUNNING --PMKID_RESULT chunks--> collect (<=16 findings, ordered)
 *   PMKID_RUNNING --PMKID_DONE--> IDLE(ok/error, counters)
 *   PMKID_RUNNING --pmkid_stop()--> PMKID_STOP --PMKID_DONE/ACK--> IDLE
 *   PMKID_RUNNING --duration+margin elapsed--> IDLE(timeout)
 *   IDLE --nfc_read()--> NFC --NFC_RESULT chunks (<=1 record)--> IDLE(ok, tag)
 *   IDLE --ir_capture()--> IR_CAPTURE --IR_CAPTURE_RESULT--> IDLE(ok, capture)
 *   IDLE --ir_send()--> IR_SEND --ACK(IR_SEND_REQ,NONE)--> IDLE(ok)
 *   any state --stop()--> IDLE(aborted)  (local cancel, sends nothing)
 * Requests that expect one reply retry up to NODE_LINK_MAX_RETRIES times at
 * NODE_LINK_REPLY_TIMEOUT_MS with the same seq; deauth does not retry (the
 * node is running the bounded operation); scan waits NODE_LINK_SCAN_WINDOW_MS
 * for all chunks. Late/duplicate replies (wrong seq or nothing pending) are
 * rejected and counted, never mutate state.
 *
 * Node table: at most NODE_LINK_MAX_NODES (8) entries keyed by node_id, with
 * source MAC (when the radio provides it), last-seen, last PONG uptime and
 * last STATUS (uptime/channel/tx_ok/tx_err/last_error); optional RSSI when
 * the receive callback supplies it.
 *
 * Security: ESP-NOW is unencrypted; this is lab-only. Logs never carry
 * SSIDs or MACs (the panel shows them from the returned structs).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"
#include "node_proto.h"

#define NODE_LINK_MAX_NODES                8u
#define NODE_LINK_TX_QUEUE_LEN             4u
#define NODE_LINK_MAX_RETRIES              2u
#define NODE_LINK_REPLY_TIMEOUT_MS         1000u
#define NODE_LINK_SCAN_REPLY_TIMEOUT_MS    4000u
#define NODE_LINK_SCAN_WINDOW_MS           5000u
#define NODE_LINK_DISCOVER_MIN_WINDOW_MS   2000u
#define NODE_LINK_DISCOVER_MAX_WINDOW_MS   5000u
#define NODE_LINK_DISCOVER_WINDOW_MS       3000u
#define NODE_LINK_DEAUTH_TIMEOUT_MARGIN_MS 2000u
#define NODE_LINK_BEACON_MIN_DURATION_MS   5000u
#define NODE_LINK_BEACON_MAX_DURATION_MS   60000u
#define NODE_LINK_DEAUTH_INTERVAL_DEFAULT_MS 100u
#define NODE_LINK_BLE_SCAN_WINDOW_MS       6000u
#define NODE_LINK_BLE_SCAN_DEFAULT_DURATION_S 3u
#define NODE_LINK_BLE_SCAN_MIN_DURATION_S  1u
#define NODE_LINK_BLE_SCAN_MAX_DURATION_S  5u
#define NODE_LINK_BLE_ADV_MIN_INTERVAL_MS  100u
#define NODE_LINK_BLE_ADV_MAX_INTERVAL_MS  1000u
#define NODE_LINK_BLE_ADV_MIN_DURATION_S   5u
#define NODE_LINK_BLE_ADV_MAX_DURATION_S   60u
#define NODE_LINK_BLE_ADV_DEFAULT_INTERVAL_MS 250u
#define NODE_LINK_BLE_ADV_DEFAULT_DURATION_S  10u
#define NODE_LINK_DEAUTH_REASON_DEFAULT    7u
#define NODE_LINK_PMKID_MAX_FINDINGS       NODE_PROTO_PMKID_MAX_FINDINGS
#define NODE_LINK_PMKID_STOP_TIMEOUT_MS    2000u
#define NODE_LINK_PMKID_TIMEOUT_MARGIN_MS  3000u
#define NODE_LINK_NFC_MAX_RECORDS          1u
#define NODE_LINK_NFC_WINDOW_MS            5000u
#define NODE_LINK_NFC_TIMEOUT_MARGIN_MS    1000u
#define NODE_LINK_IR_CAPTURE_WINDOW_MS     10000u
#define NODE_LINK_IR_CAPTURE_TIMEOUT_MARGIN_MS 1500u
#define NODE_LINK_IR_SEND_TIMEOUT_MS       2000u
#define NODE_LINK_IR_CAPTURE_DEFAULT_DURATION_S 2u

/* Outbound frame callback: dst_mac NULL means broadcast, otherwise a
 * six-octet unicast destination. Returns AKN_OK when handed to the radio. */
typedef akn_err_t (*node_link_send_fn)(void *ctx, const uint8_t *dst_mac, const uint8_t *frame,
                                       size_t len);

typedef enum {
    NODE_LINK_STATE_IDLE = 0,
    NODE_LINK_STATE_DISCOVER,
    NODE_LINK_STATE_PING,
    NODE_LINK_STATE_STATUS,
    NODE_LINK_STATE_SCAN,
    NODE_LINK_STATE_DEAUTH,
    NODE_LINK_STATE_BEACON_START,
    NODE_LINK_STATE_BEACON_ACTIVE,
    NODE_LINK_STATE_BEACON_STOP,
    NODE_LINK_STATE_BLE_SCAN,
    NODE_LINK_STATE_BLE_ADV_START,
    NODE_LINK_STATE_BLE_ADV_ACTIVE,
    NODE_LINK_STATE_BLE_ADV_STOP,
    NODE_LINK_STATE_PMKID_START,
    NODE_LINK_STATE_PMKID_RUNNING,
    NODE_LINK_STATE_PMKID_STOP,
    NODE_LINK_STATE_NFC,
    NODE_LINK_STATE_IR_CAPTURE,
    NODE_LINK_STATE_IR_SEND,
} node_link_state_t;

typedef enum {
    NODE_LINK_DONE_NONE = 0,
    NODE_LINK_DONE_OK,
    NODE_LINK_DONE_TIMEOUT,
    NODE_LINK_DONE_ERROR,
    NODE_LINK_DONE_ABORTED,
} node_link_done_t;

typedef enum {
    NODE_LINK_STOP_NONE = 0,
    NODE_LINK_STOP_DONE,      /* reply received / collection window elapsed */
    NODE_LINK_STOP_TIMEOUT,   /* no final reply inside the window */
    NODE_LINK_STOP_USER,      /* user stop (or DEAUTH_DONE aborted) */
    NODE_LINK_STOP_DURATION,  /* requested beacon duration elapsed */
    NODE_LINK_STOP_AUTO_STOP, /* node auto-stopped at 60 s */
    NODE_LINK_STOP_ERROR,     /* node ERROR, bad reply or chunk error */
    NODE_LINK_STOP_ABORTED,   /* local stop() */
} node_link_stop_reason_t;

typedef struct {
    bool used;
    uint16_t node_id;
    uint8_t mac[6];
    bool has_mac;
    uint64_t last_seen_us;
    bool has_uptime;
    uint32_t uptime_ms;
    bool has_status;
    node_status_t status;
    bool has_rssi;
    int8_t rssi;
} node_link_node_t;

typedef struct {
    node_scan_ap_t aps[NODE_PROTO_SCAN_MAX_APS];
    uint8_t count;
    uint8_t chunks_total;
    uint8_t chunks_received;
    bool complete;
    uint32_t chunk_mask;
} node_link_scan_t;

typedef struct {
    uint8_t bssid[6];
    uint8_t client[6];
    bool broadcast;
    uint8_t channel;
    uint8_t reason;
    uint16_t duration_ms;
    uint16_t interval_ms;
} node_link_deauth_cfg_t;

typedef struct {
    node_ble_device_t devices[NODE_PROTO_BLE_SCAN_MAX_DEVICES];
    uint8_t count;
    uint8_t chunks_total;
    uint8_t chunks_received;
    bool complete;
    uint32_t chunk_mask;
} node_link_ble_scan_t;

typedef struct {
    uint8_t channel;      /* 0 = all, 37/38/39 */
    uint8_t mode;         /* node_ble_adv_mode_t */
    uint16_t interval_ms; /* 100..1000 */
    uint8_t duration_s;  /* 5..60; node auto-stops at 60 s */
} node_link_ble_adv_cfg_t;

typedef struct {
    uint8_t channel;
    uint8_t ssid_len;
    uint8_t ssid[NODE_PROTO_SSID_MAX];
    uint16_t interval_ms;
    uint32_t duration_ms;
} node_link_beacon_cfg_t;

typedef struct {
    uint8_t channel;    /* 1..14 */
    uint8_t duration_s; /* 5..60 */
} node_link_pmkid_cfg_t;

typedef struct {
    uint8_t kind; /* node_pmkid_kind_t */
    uint8_t bssid[6];
    uint8_t ssid_len;
    uint8_t ssid[NODE_PROTO_SSID_MAX];
    uint16_t line_len;
    char line[NODE_PROTO_PMKID_LINE_MAX + 1u]; /* NUL-terminated 22000 line */
} node_link_pmkid_finding_t;

typedef struct {
    node_link_pmkid_finding_t findings[NODE_LINK_PMKID_MAX_FINDINGS];
    uint8_t count;
    /* Ordered chunk assembly state for the finding currently arriving. */
    bool assembling;
    uint8_t chunk_total;
    uint8_t chunks_received;
    uint16_t total_len;
    uint16_t pos;
    uint8_t kind;
    uint8_t ssid_len;
    uint8_t ssid[NODE_PROTO_SSID_MAX];
    uint8_t bssid[6];
} node_link_pmkid_t;

typedef struct {
    uint8_t protocol; /* node_ir_protocol_t */
    uint8_t flags;    /* NODE_PROTO_IR_SEND_FLAG_TOGGLE */
    uint16_t address;
    uint16_t command;
    uint8_t repeats; /* total frames, 1..3 */
} node_link_ir_send_cfg_t;

typedef struct {
    uint8_t timeout_s; /* 1..5 */
} node_link_nfc_cfg_t;

typedef struct {
    uint8_t duration_s; /* 2..10 */
} node_link_ir_capture_cfg_t;

typedef struct {
    uint8_t dst[6];
    bool has_dst;
    size_t len;
    uint8_t data[NODE_PROTO_MAX_FRAME];
} node_link_tx_item_t;

typedef struct {
    node_link_send_fn send;
    void *send_ctx;
    node_link_state_t state;
    node_link_done_t done;
    node_link_stop_reason_t stop_reason;
    akn_err_t last_err;
    uint16_t node_error; /* node_err_code_t from ERROR / ACK */

    uint16_t seq;
    uint16_t target_node;
    uint8_t target_mac[6];
    bool has_target_mac;

    /* Outbound queue and the request kept for retries. */
    node_link_tx_item_t txq[NODE_LINK_TX_QUEUE_LEN];
    size_t tx_head;
    size_t tx_count;
    uint8_t pending_dst[6];
    bool pending_has_dst;
    uint8_t pending_frame[NODE_PROTO_MAX_FRAME];
    size_t pending_len;

    uint64_t op_start_us;
    uint64_t deadline_us;
    uint64_t attempt_deadline_us;
    uint64_t next_duration_us;
    uint32_t attempt_timeout_ms;
    uint8_t retries_left;
    uint16_t attempts;

    /* Discovery. */
    uint32_t window_ms;

    /* Scan assembly. */
    node_link_scan_t scan;

    /* Deauth. */
    node_link_deauth_cfg_t deauth_cfg;
    node_deauth_done_t deauth_done;
    bool has_deauth_done;

    /* Beacon. */
    node_link_beacon_cfg_t beacon_cfg;
    node_link_stop_reason_t beacon_stop_reason;
    bool beacon_auto_stopped;

    /* BLE (v2). */
    node_link_ble_scan_t ble_scan;
    node_link_ble_adv_cfg_t ble_adv_cfg;
    node_link_stop_reason_t ble_adv_stop_reason;
    bool ble_adv_auto_stopped;

    /* PMKID / handshake capture (v2, AKN-0032). */
    node_link_pmkid_t pmkid;
    node_link_pmkid_cfg_t pmkid_cfg;
    node_pmkid_done_t pmkid_done;
    bool has_pmkid_done;
    node_link_stop_reason_t pmkid_stop_reason;
    bool pmkid_auto_stopped;

    /* Optional C3 backup peripherals (v3, AKN-0036). */
    node_nfc_tag_t nfc_tag;
    bool has_nfc_tag;
    bool nfc_assembling;
    uint8_t nfc_chunk_total;
    uint8_t nfc_chunks_received;
    uint16_t nfc_total_len;
    uint16_t nfc_pos;
    uint8_t nfc_record[NODE_PROTO_NFC_RECORD_MAX];
    uint8_t nfc_records;
    node_ir_capture_result_t ir_capture;
    bool has_ir_capture;
    node_link_ir_send_cfg_t ir_send_cfg;
    bool ir_sent;

    /* Last single-reply results. */
    node_pong_t last_pong;
    bool has_pong;
    node_status_t last_status;
    bool has_status;

    /* Node table and counters. */
    node_link_node_t nodes[NODE_LINK_MAX_NODES];
    size_t node_count;
    uint32_t tx_frames;
    uint32_t send_errors;
    uint32_t rx_frames;
    uint32_t late_replies;
    uint32_t dropped;
    uint32_t retries_sent;
    uint16_t next_seq;
} node_link_t;

/* Zero the link and store the send callback/context (may be NULL). */
void node_link_init(node_link_t *l, node_link_send_fn send, void *ctx);

/* Launch operations; each is refused with AKN_ERR_BUSY while another is
 * active or AKN_ERR_INVALID_ARG for a bad argument/window/target. */
akn_err_t node_link_discover(node_link_t *l, uint64_t now_us, uint32_t window_ms);
akn_err_t node_link_ping(node_link_t *l, uint64_t now_us, uint16_t node_id);
akn_err_t node_link_status(node_link_t *l, uint64_t now_us, uint16_t node_id);
akn_err_t node_link_scan(node_link_t *l, uint64_t now_us, uint16_t node_id);
akn_err_t node_link_deauth(node_link_t *l, uint64_t now_us, uint16_t node_id,
                           const node_link_deauth_cfg_t *cfg);
akn_err_t node_link_beacon_start(node_link_t *l, uint64_t now_us, uint16_t node_id,
                                 const node_link_beacon_cfg_t *cfg);
/* Ask the node to stop a running beacon (BEACON_STOP + ACK). */
akn_err_t node_link_beacon_stop(node_link_t *l, uint64_t now_us);

/* v2 BLE second radio (AKN-0031): passive scan (duration_s 1..5, 6 s window,
 * <= 24 devices) and bounded adv spam (BLE_ADV_START/STOP ACK, node auto-stop
 * at 60 s reported through ble_adv_auto_stopped). */
akn_err_t node_link_ble_scan(node_link_t *l, uint64_t now_us, uint16_t node_id,
                             uint8_t duration_s);
akn_err_t node_link_ble_adv_start(node_link_t *l, uint64_t now_us, uint16_t node_id,
                                  const node_link_ble_adv_cfg_t *cfg);
akn_err_t node_link_ble_adv_stop(node_link_t *l, uint64_t now_us);
akn_err_t node_link_validate_ble_adv(const node_link_ble_adv_cfg_t *cfg);

/* v2 passive PMKID / handshake capture (AKN-0032): START ACK -> RUNNING with
 * ordered PMKID_RESULT chunk assembly (<= 16 findings, missing/overlapping or
 * mismatched chunks are an error), PMKID_DONE counters, user STOP. */
akn_err_t node_link_pmkid_start(node_link_t *l, uint64_t now_us, uint16_t node_id,
                                const node_link_pmkid_cfg_t *cfg);
akn_err_t node_link_pmkid_stop(node_link_t *l, uint64_t now_us);
akn_err_t node_link_validate_pmkid(const node_link_pmkid_cfg_t *cfg);

/* v3 optional C3 RC522/NFC read and IR capture/send (AKN-0036): one bounded
 * request each, no retry; NFC_RESULT chunks are assembled strictly in order
 * (<= 1 record, 5 s window + margin), a no-tag result is DONE_OK with
 * nfc_tag.found = 0, IR_CAPTURE_RESULT carries the decoded protocol/flags/
 * address/command/raw count/line, IR_SEND_REQ is acknowledged with ACK. */
akn_err_t node_link_nfc_read(node_link_t *l, uint64_t now_us, uint16_t node_id, uint8_t timeout_s);
akn_err_t node_link_ir_capture(node_link_t *l, uint64_t now_us, uint16_t node_id,
                               uint8_t duration_s);
akn_err_t node_link_ir_send(node_link_t *l, uint64_t now_us, uint16_t node_id,
                            const node_link_ir_send_cfg_t *cfg);
akn_err_t node_link_validate_ir_send(const node_link_ir_send_cfg_t *cfg);

/* Pure config validation (also used by the app before confirmation). */
akn_err_t node_link_validate_deauth(const node_link_deauth_cfg_t *cfg);
akn_err_t node_link_validate_beacon(const node_link_beacon_cfg_t *cfg);

/* Feed one received ESP-NOW frame (src_mac/rssi optional). */
void node_link_on_frame(node_link_t *l, const uint8_t *data, size_t len, uint64_t now_us,
                        const uint8_t *src_mac, int8_t rssi, bool has_rssi);

/* Advance timers and drain the send queue. Call from the app tick. */
void node_link_tick(node_link_t *l, uint64_t now_us);

/* Local abort from any state: back to IDLE with DONE_ABORTED. Sends nothing
 * (a node beacon/deauth already running keeps running to its own bound). */
bool node_link_stop(node_link_t *l, uint64_t now_us);

/* True while an operation owns the link. */
bool node_link_busy(const node_link_t *l);

/* Node table lookup by node_id (NULL when unknown); node_count valid after
 * discovery. */
const node_link_node_t *node_link_find(const node_link_t *l, uint16_t node_id);

/* Static labels, never NULL. */
const char *node_link_state_str(node_link_state_t state);
const char *node_link_done_str(node_link_done_t done);
const char *node_link_stop_reason_str(node_link_stop_reason_t reason);
const char *node_link_error_str(uint16_t code); /* node_err_code_t */
akn_err_t node_link_error_to_err(uint16_t code);
