/*
 * net_dns_spoof.h — pure DNS spoof codec and wrapper controller (TASKS.md
 * AKN-0023, ADR-0072).
 *
 * Parses a DNS query (12-octet header, one uncompressed question; compression
 * pointers are refused in the question section), matches the exact QNAME
 * case-insensitively against up to 8 configured A records (domain -> IPv4,
 * exact match, no wildcard/suffix) and builds a response with the same ID,
 * QR=1, AA=1, RD copied, RA=0, RCODE=0, the original question section
 * byte-for-byte and one A answer at TTL 60. An unmatched query (or a non-A /
 * non-IN query) produces no packet and is left for normal forwarding.
 *
 * `net_dns_ctrl_*` wraps the ARP poisoning controller: it keeps the
 * poison/restore state machine, answers matching victim->gateway UDP/53 DNS
 * queries with a FromDS frame from the gateway MAC to the victim, forwards
 * every other frame through net_arp_ctrl_forward() and keeps counters. No
 * ESP-IDF header, no clock, no radio call; external `now_us` and a TX callback
 * make every byte vector and transition host-testable.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"
#include "net_arp.h"

#define NET_DNS_SPOOF_PORT         53u
#define NET_DNS_SPOOF_TTL          60u /* seconds, inside 30..300 */
#define NET_DNS_SPOOF_MAX_RULES    8u
#define NET_DNS_SPOOF_DOMAIN_MAX   128u
#define NET_DNS_SPOOF_NAME_MAX     256u
#define NET_DNS_SPOOF_MSG_MAX      512u
#define NET_DNS_SPOOF_TYPE_A       1u
#define NET_DNS_SPOOF_CLASS_IN     1u

typedef struct {
    char domain[NET_DNS_SPOOF_DOMAIN_MAX]; /* stored lowercase */
    uint32_t ip;                            /* host order */
} net_dns_spoof_rule_t;

typedef struct {
    size_t count;
    net_dns_spoof_rule_t rules[NET_DNS_SPOOF_MAX_RULES];
} net_dns_spoof_rules_t;

/* Parsed DNS query; pointers into the query message are borrowed. */
typedef struct {
    uint16_t id;
    bool rd;
    uint16_t qtype;
    uint16_t qclass;
    char qname[NET_DNS_SPOOF_NAME_MAX]; /* lowercase dotted, no trailing dot */
    const uint8_t *msg;                 /* query message bytes */
    size_t msg_len;
    size_t question_end; /* offset after QTYPE/QCLASS */
    uint16_t udp_sport;  /* set by net_dns_spoof_parse_frame, 0 otherwise */
} net_dns_query_t;

/* Empty the ruleset. */
void net_dns_spoof_rules_init(net_dns_spoof_rules_t *r);

/*
 * Validate `domain` (labels 1..63 of [A-Za-z0-9_-], total <= 253, no
 * leading/trailing dot) and IPv4, normalize to lowercase and append.
 * AKN_ERR_INVALID_ARG for NULL/bad domain or a duplicate domain;
 * AKN_ERR_NO_MEM when all 8 slots are used.
 */
akn_err_t net_dns_spoof_rule_add(net_dns_spoof_rules_t *r, const char *domain, uint32_t ip);

/*
 * Parse a rule list: entries separated by '\n' or ';' (surrounding spaces
 * and tabs ignored), each "domain=ipv4" (dotted quad, no spaces inside).
 * All-or-nothing: on any malformed line or an empty result the ruleset is
 * left unchanged and AKN_ERR_INVALID_ARG is returned.
 */
akn_err_t net_dns_spoof_rules_parse(net_dns_spoof_rules_t *r, const char *text);

/* Exact, case-insensitive QNAME lookup (no suffix or wildcard matching). */
bool net_dns_spoof_lookup(const net_dns_spoof_rules_t *r, const char *qname, uint32_t *ip_out);

/*
 * Parse a DNS query message: len >= 12, QR=0, opcode 0, QDCOUNT=1 and one
 * bounds-checked, uncompressed question (no 0xC0 pointer or reserved label
 * bits, labels 1..63, name <= 253 octets). Trailing bytes after the question
 * are tolerated. Returns false on any malformed/truncated input or NULL.
 */
bool net_dns_spoof_parse_query(const uint8_t *msg, size_t len, net_dns_query_t *out);

/*
 * Parse one received 802.11 data frame as a victim->gateway UDP/53 DNS query:
 * non-protected ToDS data frame, addr2 = victim MAC, addr3 = gateway MAC,
 * LLC/SNAP EtherType 0x0800, IPv4 (non-fragmented, protocol 17, valid header
 * checksum), UDP (valid checksum or 0, destination port 53, payload fits) and
 * a valid DNS query. On success `out` gets the query fields and udp_sport.
 * Returns false for any other frame or malformed packet.
 */
bool net_dns_spoof_parse_frame(const uint8_t *frame, size_t len,
                               const uint8_t victim_mac[NET_L2_MAC_LEN],
                               const uint8_t gateway_mac[NET_L2_MAC_LEN], net_dns_query_t *out);

/*
 * Build one DNS A response for a query message: same ID, QR=1, AA=1, RD
 * copied, RA=0, RCODE=0, QDCOUNT=1, ANCOUNT=1, the original question section
 * copied byte-for-byte, one answer (name pointer to offset 12, type A, class
 * IN, TTL 60, RDLENGTH 4, IPv4 in network order). Requires an A/IN query and
 * cap >= question_end + 16; returns AKN_ERR_INVALID_ARG otherwise.
 */
akn_err_t net_dns_spoof_build_answer(const uint8_t *query, size_t query_len, uint32_t ip,
                                     uint8_t *out, size_t cap, size_t *out_len);

/*
 * Match a query against the ruleset and build its answer. Always AKN_OK for
 * a valid query: *answered is true and the response is written when the
 * QNAME matches an A/IN query; *answered is false and *out_len is 0 (no
 * packet) for an unmatched domain or a non-A/non-IN query. Malformed input
 * returns AKN_ERR_INVALID_ARG.
 */
akn_err_t net_dns_spoof_answer(const net_dns_spoof_rules_t *rules, const uint8_t *query,
                               size_t query_len, uint8_t *out, size_t cap, size_t *out_len,
                               bool *answered);

/* DNS spoof controller wrapping the ARP poison/restore/forward controller. */
typedef struct {
    net_arp_ctrl_t arp;
    net_dns_spoof_rules_t rules;
    uint32_t dns_queries; /* UDP/53 DNS queries parsed from the victim */
    uint32_t dns_answers; /* spoofed responses accepted by TX */
    uint32_t dns_errors;  /* response build/TX failures */
} net_dns_ctrl_t;

void net_dns_ctrl_init(net_dns_ctrl_t *c);

/*
 * Validate and arm: cfg->mode must be NET_ARP_MODE_FORWARD, rules must hold
 * 1..8 valid entries and the ARP config must pass net_arp_ctrl_confirm().
 * IDLE/STOPPED -> CONFIRMED with counters zeroed.
 */
akn_err_t net_dns_ctrl_confirm(net_dns_ctrl_t *c, const net_arp_cfg_t *cfg,
                               const net_dns_spoof_rules_t *rules);

/* CONFIRMED -> RUNNING; counters zeroed. */
akn_err_t net_dns_ctrl_start(net_dns_ctrl_t *c, uint64_t now_us);

/* Advance the ARP poison/restore controller (see net_arp_ctrl_tick). */
akn_err_t net_dns_ctrl_tick(net_dns_ctrl_t *c, uint64_t now_us, net_arp_tx_fn tx, void *ctx);

/*
 * Handle one received frame while RUNNING. A matching victim->gateway UDP/53
 * DNS A query is answered with a FromDS frame (addr1 = victim MAC, addr2 =
 * addr3 = gateway MAC, IPv4 gateway_ip:53 -> victim_ip:query sport, UDP
 * checksum computed) and not forwarded; the RX counter advances. Every other
 * frame (including unmatched or non-A queries) goes through
 * net_arp_ctrl_forward(). Returns AKN_OK on ignore/success, the TX error on
 * answer/forward failure, AKN_ERR_INVALID_ARG on NULL/malformed arguments,
 * AKN_ERR_STATE when not RUNNING.
 */
akn_err_t net_dns_ctrl_rx(net_dns_ctrl_t *c, const uint8_t *frame, size_t len,
                          net_arp_tx_fn tx, void *ctx);

/* Stop at now_us (restore frames via ARP controller); see net_arp_ctrl_stop. */
bool net_dns_ctrl_stop(net_dns_ctrl_t *c, uint64_t now_us, net_arp_stop_reason_t reason,
                       net_arp_tx_fn tx, void *ctx);
bool net_dns_ctrl_stop_user(net_dns_ctrl_t *c, uint64_t now_us, net_arp_tx_fn tx, void *ctx);
