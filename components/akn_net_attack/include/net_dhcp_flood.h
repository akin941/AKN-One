/*
 * net_dhcp_flood.h — pure DHCPDISCOVER builder, randomized local-admin MAC
 * generator and bounded DHCP starvation controller (TASKS.md AKN-0023,
 * ADR-0072).
 *
 * The discover payload is BOOTP fixed data (op=1, htype=1, hlen=6, random
 * xid, flags broadcast 0x8000, chaddr = the generated MAC), magic cookie
 * 63 82 53 63 and options 53=1, 55 parameter list, optional 12/60 and
 * optional requested-IP 50, padded to 300 octets. The full frame is a
 * broadcast 802.11 data frame (ToDS=0, addr1/addr3 broadcast, addr2 = the
 * random MAC), LLC/SNAP EtherType 0x0800, IP 0.0.0.0 -> 255.255.255.255,
 * UDP 68 -> 67. No ESP-IDF header, no clock, no radio call.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"

#define NET_DHCP_SERVER_PORT       67u
#define NET_DHCP_CLIENT_PORT       68u
#define NET_DHCP_FIXED_LEN         236u
#define NET_DHCP_MIN_LEN           300u
#define NET_DHCP_MAX_MSG           352u
#define NET_DHCP_FRAME_MAX         512u
#define NET_DHCP_FLAG_BROADCAST    0x8000u

#define NET_DHCP_MAC_HISTORY       32u
#define NET_DHCP_MIN_RATE_PPS      5u
#define NET_DHCP_MAX_RATE_PPS      50u
#define NET_DHCP_MIN_BURST_MS      100u
#define NET_DHCP_MAX_BURST_MS      1000u
#define NET_DHCP_MIN_DURATION_MS   1000u
#define NET_DHCP_MAX_DURATION_MS   60000u
#define NET_DHCP_TIMEOUT_GRACE_MS  1000u
#define NET_DHCP_MAX_CATCHUP_BURSTS 16u

typedef struct {
    uint8_t mac[6];
    uint32_t xid;
    uint16_t secs;
    uint16_t flags;        /* e.g. NET_DHCP_FLAG_BROADCAST */
    uint32_t requested_ip; /* host order; 0 omits option 50 */
    const char *hostname;  /* optional option 12 (1..63 octets); NULL/"" omits */
    const char *vendor;    /* optional option 60 (1..63 octets); NULL/"" omits */
} net_dhcp_discover_t;

/*
 * Build one DHCPDISCOVER payload into out[0..n-1] (BOOTP fixed 236 octets,
 * cookie 63 82 53 63, options, zero padding to at least 300 octets). Returns
 * the payload length, or 0 for a bad argument (NULL, hostname/vendor longer
 * than 63, or a buffer shorter than the padded payload).
 */
size_t net_dhcp_build_discover(const net_dhcp_discover_t *d, uint8_t *out, size_t cap);

/*
 * Build one complete broadcast 802.11 data frame carrying a DHCPDISCOVER:
 * flags = 0x8000 (broadcast), chaddr and 802.11 addr2 both = `mac`, addr1 =
 * addr3 = ff:ff:ff:ff:ff:ff, ToDS=FromDS=0, LLC/SNAP 0x0800, IPv4
 * 0.0.0.0 -> 255.255.255.255 (proto UDP, checksum computed), UDP 68 -> 67
 * (checksum computed). Returns the frame length, or 0 for a bad argument.
 */
size_t net_dhcp_build_frame(const uint8_t mac[6], uint32_t xid, uint16_t secs,
                            uint32_t requested_ip, const char *hostname, const char *vendor,
                            uint8_t *out, size_t cap);

/* xorshift32 step; a zero state is replaced by a fixed nonzero constant. */
uint32_t net_dhcp_xorshift32(uint32_t *state);

/* One randomized MAC generator: xorshift state plus the last 32 emitted MACs
 * to reject repeats (ring buffer). */
typedef struct {
    uint32_t rng;
    uint8_t ring[NET_DHCP_MAC_HISTORY][6];
    size_t ring_pos;
    size_t ring_count;
    uint32_t generated;
} net_dhcp_macgen_t;

void net_dhcp_macgen_init(net_dhcp_macgen_t *g, uint32_t seed);

/*
 * Emit the next random MAC: 6 xorshift octets with the first octet forced to
 * unicast + locally administered ((b & 0xFE) | 0x02), rejected if it equals
 * any of the last NET_DHCP_MAC_HISTORY emitted MACs. Deterministic for a
 * seed. Returns false only for NULL or an exhausted retry bound.
 */
bool net_dhcp_macgen_next(net_dhcp_macgen_t *g, uint8_t mac[6]);

typedef struct {
    uint8_t channel;      /* 1..14 */
    uint16_t rate_pps;    /* 5..50 packets/s */
    uint16_t burst_ms;    /* 100..1000 ms burst interval */
    uint32_t duration_ms; /* 1000..60000 ms */
    uint32_t seed;        /* 0 is allowed: a fixed seed is used */
} net_dhcp_cfg_t;

typedef enum {
    NET_DHCP_STATE_IDLE = 0,
    NET_DHCP_STATE_CONFIRMED,
    NET_DHCP_STATE_RUNNING,
    NET_DHCP_STATE_STOPPED,
} net_dhcp_state_t;

typedef enum {
    NET_DHCP_STOP_NONE = 0,
    NET_DHCP_STOP_DONE,    /* bounded duration elapsed normally */
    NET_DHCP_STOP_USER,    /* stop / stop_user while running */
    NET_DHCP_STOP_ERROR,   /* frame build or TX callback failed */
    NET_DHCP_STOP_TIMEOUT, /* deadline passed by more than the 1 s grace */
} net_dhcp_stop_reason_t;

typedef akn_err_t (*net_dhcp_tx_fn)(void *ctx, const uint8_t *frame, size_t len);

typedef struct {
    net_dhcp_state_t state;
    net_dhcp_stop_reason_t stop_reason;
    net_dhcp_cfg_t cfg;
    net_dhcp_macgen_t macgen;
    uint64_t started_us;
    uint64_t next_burst_us;
    uint64_t last_tick_us;
    uint32_t burst_accum; /* fractional packet remainder, /1000 */
    uint32_t bursts;      /* bursts emitted */
    uint32_t sent;        /* frames accepted by TX */
    uint32_t errors;      /* failed TX calls */
    uint32_t unique_macs; /* distinct MACs generated (ring-guarded) */
    uint32_t elapsed_ms;
    uint32_t remaining_ms;
} net_dhcp_ctrl_t;

/* Zero the controller into IDLE. */
void net_dhcp_ctrl_init(net_dhcp_ctrl_t *c);

/*
 * Validate cfg and arm a run: IDLE/STOPPED -> CONFIRMED, counters zeroed and
 * MAC generator seeded. AKN_ERR_INVALID_ARG for NULL or invalid fields
 * (channel outside 1..14, rate outside 5..50 pps, burst outside 100..1000 ms,
 * duration outside 1000..60000 ms); AKN_ERR_STATE while CONFIRMED/RUNNING.
 */
akn_err_t net_dhcp_ctrl_confirm(net_dhcp_ctrl_t *c, const net_dhcp_cfg_t *cfg);

/* CONFIRMED -> RUNNING at now_us; the first burst is due on the first tick
 * at or after now_us. AKN_ERR_STATE unless CONFIRMED. */
akn_err_t net_dhcp_ctrl_start(net_dhcp_ctrl_t *c, uint64_t now_us);

/*
 * Advance to now_us. When a burst is due, emits the scheduled number of
 * DHCPDISCOVER frames (rate_pps * burst_ms / 1000 with an exact fractional
 * carry, bounded catch-up of 16 bursts per tick), each with a fresh unique
 * MAC and xid, through tx(ctx, frame, len). Duration end stops with DONE
 * (TIMEOUT when late by more than 1 s); a TX failure stops with ERROR and
 * returns that error. Stop ends all traffic immediately. AKN_ERR_STATE when
 * not RUNNING; AKN_ERR_INVALID_ARG for NULL tx or a timestamp before start.
 */
akn_err_t net_dhcp_ctrl_tick(net_dhcp_ctrl_t *c, uint64_t now_us, net_dhcp_tx_fn tx, void *ctx);

/*
 * Stop at now_us with reason (NONE is treated as USER). RUNNING -> STOPPED;
 * CONFIRMED -> IDLE with no frame sent. Returns true when the state changed,
 * false otherwise. No frame is emitted after stop.
 */
bool net_dhcp_ctrl_stop(net_dhcp_ctrl_t *c, uint64_t now_us, net_dhcp_stop_reason_t reason);

/* net_dhcp_ctrl_stop(..., NET_DHCP_STOP_USER). */
bool net_dhcp_ctrl_stop_user(net_dhcp_ctrl_t *c, uint64_t now_us);

/* Back to IDLE with counters and configuration cleared. */
void net_dhcp_ctrl_reset(net_dhcp_ctrl_t *c);

/* Static labels, never NULL. */
const char *net_dhcp_state_str(net_dhcp_state_t state);
const char *net_dhcp_stop_reason_str(net_dhcp_stop_reason_t reason);
