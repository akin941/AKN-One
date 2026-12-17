/*
 * net_arp.h — pure ARP codec and ARP poisoning/restore controller
 * (AKN-0022, ADR-0071).
 *
 * ARP over Ethernet/IPv4 (28 octets, op 1 request / 2 reply) build/parse,
 * extracted from a received 802.11 data frame's LLC/SNAP (EtherType 0x0806
 * only), and a deterministic poisoning controller: victim/gateway pair,
 * bounded interval (0.5-5 s) and duration (<=60 s), poison rounds through a
 * caller-supplied TX callback, restore frames on stop/duration/app exit
 * (real victim/gateway mappings, repeated), bounded forwarding of
 * victim->gateway frames with the attacker MAC, counters and a state machine.
 * No ESP-IDF header, no clock, no radio call; time comes from the caller
 * (now_us) so every transition and byte vector is host-testable.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"
#include "net_l2.h"

#define NET_ARP_PKT_LEN          28u
#define NET_ARP_HTYPE_ETH        1u
#define NET_ARP_PTYPE_IPV4       0x0800u
#define NET_ARP_HLEN             6u
#define NET_ARP_PLEN             4u
#define NET_ARP_OP_REQUEST       1u
#define NET_ARP_OP_REPLY         2u

#define NET_ARP_MIN_INTERVAL_MS  500u
#define NET_ARP_MAX_INTERVAL_MS  5000u
#define NET_ARP_MIN_DURATION_MS  1000u
#define NET_ARP_MAX_DURATION_MS  60000u
#define NET_ARP_TIMEOUT_GRACE_MS 1000u
#define NET_ARP_RESTORE_REPEATS  3u /* 3..5: each restore mapping is sent this many times */
#define NET_ARP_FRAME_MAX        256u

typedef struct {
    uint16_t htype;
    uint16_t ptype;
    uint8_t hlen;
    uint8_t plen;
    uint16_t op;
    uint8_t sha[NET_ARP_HLEN];
    uint32_t spa; /* host order */
    uint8_t tha[NET_ARP_HLEN];
    uint32_t tpa; /* host order */
} net_arp_msg_t;

/* Dotted-quad IPv4 parse/format (host order); parse accepts 0..255 octets,
 * no leading/trailing junk, no spaces. */
bool net_arp_ipv4_parse(const char *text, uint32_t *out);
void net_arp_ipv4_format(uint32_t ip, char *out, size_t n);

/* Lowercase colon-separated MAC parse (hex digits any case, exactly 6
 * octets) and format. */
bool net_arp_mac_parse(const char *text, uint8_t out[NET_L2_MAC_LEN]);
void net_arp_mac_format(const uint8_t mac[NET_L2_MAC_LEN], char *out, size_t n);

/*
 * Build one 28-octet ARP packet for Ethernet/IPv4: HTYPE=1, PTYPE=0x0800,
 * HLEN=6, PLEN=4, OPER=op (1 request / 2 reply), SHA, SPA, THA, TPA
 * (multi-byte fields big-endian). Returns 28, or 0 for a bad argument
 * (NULL buffers, op not 1/2, short cap).
 */
size_t net_arp_build(uint16_t op, const uint8_t sha[NET_ARP_HLEN], uint32_t spa,
                     const uint8_t tha[NET_ARP_HLEN], uint32_t tpa, uint8_t *out, size_t cap);

/* Parse one 28-octet ARP packet. Accepts only Ethernet/IPv4 (htype 1,
 * ptype 0x0800, hlen 6, plen 4) and op 1/2; len < 28 is refused. */
bool net_arp_parse(const uint8_t *buf, size_t len, net_arp_msg_t *out);

/*
 * Parse a received 802.11 frame as an ARP packet: data frame, non-protected,
 * LLC/SNAP EtherType exactly 0x0806, then a valid ARP packet. Returns false
 * for any other EtherType/frame or malformed input.
 */
bool net_arp_parse_frame(const uint8_t *frame, size_t len, net_arp_msg_t *out);

typedef enum {
    NET_ARP_MODE_POISON_ONLY = 0,
    NET_ARP_MODE_FORWARD,
} net_arp_mode_t;

typedef enum {
    NET_ARP_STATE_IDLE = 0,
    NET_ARP_STATE_CONFIRMED,
    NET_ARP_STATE_RUNNING,
    NET_ARP_STATE_STOPPED,
} net_arp_state_t;

typedef enum {
    NET_ARP_STOP_NONE = 0,
    NET_ARP_STOP_DONE,    /* bounded duration elapsed normally */
    NET_ARP_STOP_USER,    /* stop / stop_user while running */
    NET_ARP_STOP_ERROR,   /* frame build or TX callback failed */
    NET_ARP_STOP_TIMEOUT, /* deadline passed by more than NET_ARP_TIMEOUT_GRACE_MS */
} net_arp_stop_reason_t;

typedef struct {
    net_arp_mode_t mode;
    uint8_t victim_mac[NET_L2_MAC_LEN];
    uint32_t victim_ip; /* host order */
    uint8_t gateway_mac[NET_L2_MAC_LEN];
    uint32_t gateway_ip; /* host order */
    uint8_t attacker_mac[NET_L2_MAC_LEN];
    uint8_t channel;      /* 1..14 */
    uint16_t interval_ms; /* 500..5000 */
    uint32_t duration_ms; /* 1000..60000 */
} net_arp_cfg_t;

/* TX callback: builds/frames are passed synchronously; returns AKN_OK when
 * the frame was handed to the radio. */
typedef akn_err_t (*net_arp_tx_fn)(void *ctx, const uint8_t *frame, size_t len);

typedef struct {
    net_arp_state_t state;
    net_arp_stop_reason_t stop_reason;
    net_arp_cfg_t cfg;
    uint64_t started_us;
    uint64_t next_due_us;
    uint64_t last_tick_us;
    uint32_t poison_sent;    /* poison frames accepted by TX */
    uint32_t poison_errors;  /* poison frames whose TX failed */
    uint32_t restore_sent;   /* restore frames accepted by TX */
    uint32_t restore_errors; /* restore frames whose TX failed */
    bool restore_attempted;  /* restore phase ran (TX callback was present) */
    bool restore_ok;         /* every restore frame was sent without error */
    uint32_t rx_frames;      /* victim->gateway data frames seen while running */
    uint32_t forwarded;      /* frames re-transmitted to the gateway */
    uint32_t forward_errors; /* rewrite/TX failures while forwarding */
    uint32_t elapsed_ms;
    uint32_t remaining_ms;
} net_arp_ctrl_t;

/* Zero the controller into IDLE. */
void net_arp_ctrl_init(net_arp_ctrl_t *c);

/*
 * Validate cfg and arm a run: IDLE or STOPPED -> CONFIRMED, counters zeroed.
 * AKN_ERR_INVALID_ARG for NULL or invalid fields: unknown mode, channel
 * outside 1..14, interval outside 500..5000 ms, duration outside 1000..60000
 * ms, zero/multicast MACs, identical victim/gateway IP or MAC, or attacker
 * MAC equal to victim/gateway MAC; AKN_ERR_STATE while CONFIRMED/RUNNING.
 */
akn_err_t net_arp_ctrl_confirm(net_arp_ctrl_t *c, const net_arp_cfg_t *cfg);

/* CONFIRMED -> RUNNING at now_us; the first poison round is due on the first
 * tick at or after now_us. AKN_ERR_STATE unless CONFIRMED. */
akn_err_t net_arp_ctrl_start(net_arp_ctrl_t *c, uint64_t now_us);

/*
 * Advance the controller to now_us. When a poison round is due it sends the
 * two ARP reply frames (victim and gateway) through tx(ctx,...), counting
 * poison_sent/poison_errors and scheduling the next round at now+interval.
 * When the duration elapses it sends the restore rounds (both real mappings,
 * NET_ARP_RESTORE_REPEATS times each) and stops with DONE (or TIMEOUT when
 * the tick is later than duration + grace). A TX failure stops with ERROR
 * and attempts restore; returns that error. AKN_ERR_STATE when not RUNNING;
 * AKN_ERR_INVALID_ARG for NULL tx or a timestamp before started_us.
 */
akn_err_t net_arp_ctrl_tick(net_arp_ctrl_t *c, uint64_t now_us, net_arp_tx_fn tx, void *ctx);

/*
 * Stop at now_us with reason (NONE is treated as USER). RUNNING -> STOPPED
 * after sending the restore frames through tx (NULL tx leaves
 * restore_attempted/restore_ok false); CONFIRMED -> IDLE with no frame sent.
 * Returns true when the state changed, false otherwise.
 */
bool net_arp_ctrl_stop(net_arp_ctrl_t *c, uint64_t now_us, net_arp_stop_reason_t reason,
                       net_arp_tx_fn tx, void *ctx);

/* net_arp_ctrl_stop(..., NET_ARP_STOP_USER, ...). */
bool net_arp_ctrl_stop_user(net_arp_ctrl_t *c, uint64_t now_us, net_arp_tx_fn tx, void *ctx);

/* Back to IDLE with counters and configuration cleared. */
void net_arp_ctrl_reset(net_arp_ctrl_t *c);

/*
 * Process one received frame for RX/forwarding while RUNNING. A ToDS,
 * non-protected data frame whose addr2 is the victim MAC and addr3 is the
 * gateway MAC increments rx_frames. In FORWARD mode it is rebuilt as a ToDS
 * frame to the gateway with addr2 = attacker MAC (same LLC/SNAP payload and
 * sequence control) and sent through tx; counters forwarded/forward_errors.
 * Frames from the attacker MAC (loop guard), other MACs, FromDS/WDS frames or
 * non-data frames are ignored. Poison-only mode counts RX but forwards
 * nothing. Returns AKN_OK on ignore/success, the TX error on forward
 * failure, AKN_ERR_INVALID_ARG for NULL/malformed arguments, AKN_ERR_STATE
 * when not RUNNING.
 */
akn_err_t net_arp_ctrl_forward(net_arp_ctrl_t *c, const uint8_t *frame, size_t len,
                               net_arp_tx_fn tx, void *ctx);

/* Static labels, never NULL. */
const char *net_arp_state_str(net_arp_state_t state);
const char *net_arp_stop_reason_str(net_arp_stop_reason_t reason);
const char *net_arp_mode_str(net_arp_mode_t mode);
