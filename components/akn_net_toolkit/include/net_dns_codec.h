/*
 * net_dns_codec.h — minimal DNS query builder and response parser for A,
 * AAAA and PTR (TASKS.md AKN-0016). No ESP-IDF or lwIP headers; host-tested
 * against spec-derived vectors. The port sends the built query over UDP/53
 * and parses the answer with this codec.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define NET_DNS_MAX_NAME    256u /* decoded name buffer, incl. NUL */
#define NET_DNS_MAX_ANSWERS 8u
#define NET_DNS_MAX_MSG     512u /* query/response bound */

typedef enum {
    NET_DNS_A = 1,
    NET_DNS_PTR = 12,
    NET_DNS_AAAA = 28,
} net_dns_type_t;

typedef enum {
    NET_DNS_RCODE_OK = 0,
    NET_DNS_RCODE_FORMAT = 1,
    NET_DNS_RCODE_SERVFAIL = 2,
    NET_DNS_RCODE_NXDOMAIN = 3,
    NET_DNS_RCODE_NOTIMP = 4,
    NET_DNS_RCODE_REFUSED = 5,
} net_dns_rcode_t;

typedef struct {
    uint16_t id;
    int16_t rcode;
    uint8_t answer_count;
    net_dns_type_t types[NET_DNS_MAX_ANSWERS];
    uint32_t ttl[NET_DNS_MAX_ANSWERS];
    union {
        uint32_t a;              /* host order */
        uint8_t aaaa[16];        /* network order bytes */
        char ptr[NET_DNS_MAX_NAME];
    } data[NET_DNS_MAX_ANSWERS];
    uint8_t data_len[NET_DNS_MAX_ANSWERS];
} net_dns_response_t;

/*
 * Build one query (RD set, one question, class IN) for `name` (dotted labels,
 * optional trailing dot; each label 1..63 bytes of [A-Za-z0-9_-], total
 * <= 253). Writes the message to out[0..*len). AKN_ERR_INVALID_ARG for bad
 * name/type/arguments or a too-small buffer.
 */
akn_err_t net_dns_build_query(const char *name, net_dns_type_t type, uint16_t id, uint8_t *out,
                              size_t cap, size_t *len);

/*
 * Parse a DNS response message. expect_id == 0 skips the transaction-ID
 * match; otherwise a mismatch is AKN_ERR_INVALID_ARG. Malformed or truncated
 * packets return AKN_ERR_INVALID_ARG; a valid response (including NXDOMAIN /
 * SERVFAIL) returns AKN_OK with rcode and up to NET_DNS_MAX_ANSWERS answers.
 * Only class-IN A, AAAA and PTR answers are stored.
 */
akn_err_t net_dns_parse_response(const uint8_t *msg, size_t len, uint16_t expect_id,
                                 net_dns_response_t *out);

/* "d.c.b.a.in-addr.arpa" for host-order IPv4. */
akn_err_t net_dns_ptr_name(uint32_t ip, char *out, size_t n);

const char *net_dns_type_name(net_dns_type_t type);
const char *net_dns_rcode_name(int rcode);
