/*
 * captive_dns_core.h — pure captive DNS query parser and response builder
 * (TASKS.md AKN-0008, ADR-0059). No ESP-IDF header, no socket and no clock:
 * the UDP port hands received datagrams to captive_dns_respond() and sends
 * the buffer it built.
 *
 * Supported subset (bounded, reflection-safe):
 *  - one question, standard query (QR=0, opcode=0), labels without
 *    compression pointers, name <= 255 bytes;
 *  - A / IN questions get one A answer pointing at the portal IPv4 address
 *    with TTL 0 (captive portal redirect, never cached);
 *  - any other qtype/qclass gets NOERROR with ancount 0 (empty answer);
 *  - malformed packets are rejected and never answered.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define CAPTIVE_DNS_MAX_QUERY      512u
#define CAPTIVE_DNS_MAX_RESPONSE   512u
#define CAPTIVE_DNS_NAME_MAX       255u
#define CAPTIVE_DNS_TYPE_A         1u
#define CAPTIVE_DNS_TYPE_AAAA      28u
#define CAPTIVE_DNS_CLASS_IN       1u
#define CAPTIVE_DNS_TTL_S          0u
#define CAPTIVE_DNS_HDR_LEN        12u
#define CAPTIVE_DNS_ANSWER_LEN     16u /* pointer(2) type(2) class(2) ttl(4) rdlen(2) rdata(4) */

/* Parsed question of a single-question standard query. All scalar fields are
 * host order; qname is the dotted presentation form ("" for the root). */
typedef struct {
    uint16_t id;
    uint16_t flags;        /* raw 16-bit flags word from the query */
    uint16_t qtype;
    uint16_t qclass;
    uint8_t qname[CAPTIVE_DNS_NAME_MAX + 1u];
    uint16_t question_end; /* absolute offset just past QCLASS in the query */
} captive_dns_query_t;

/*
 * Parse a received DNS datagram. Requires len >= 12 and <= 512, QR=0, opcode
 * 0, QDCOUNT=1, and exactly one uncompressed question name ending with the
 * root label at or before len. Trailing bytes (e.g. EDNS OPT in ARCOUNT) are
 * tolerated. Returns AKN_OK and fills out; AKN_ERR_INVALID_ARG for
 * NULL/short/oversized/malformed input (out zeroed).
 */
akn_err_t captive_dns_parse_query(const uint8_t *pkt, size_t len, captive_dns_query_t *out);

/*
 * Build the response for a parsed query. `req`/`req_len` are the original
 * request bytes; CAPTIVE_DNS_HDR_LEN + (question_end - 12) bytes are copied
 * as the question section. Output:
 *  - header: same id, QR=1, AA=0, TC=0, RD copied from the query, RA=1,
 *    RCODE=0, QDCOUNT=1, ANCOUNT=1 for A/IN else 0;
 *  - the original question name and type/class bytes;
 *  - for A/IN: one answer at name pointer 0xC00C, type A, class IN, TTL 0,
 *    RDLENGTH 4 and portal_ip[0..3].
 * Returns the response length or 0 for invalid arguments (NULL, q->question_end
 * outside req_len, portal_ip NULL) or when cap is too small.
 */
size_t captive_dns_build_response(const captive_dns_query_t *q, const uint8_t *req,
                                  size_t req_len, const uint8_t portal_ip[4], uint8_t *out,
                                  size_t cap);

/*
 * Convenience wrapper: parses the packet and, when it is a valid query, builds
 * the redirect response. Returns the response length or 0 (invalid packet,
 * NULL arguments, or insufficient cap).
 */
size_t captive_dns_respond(const uint8_t *req, size_t req_len, const uint8_t portal_ip[4],
                           uint8_t *out, size_t cap);
