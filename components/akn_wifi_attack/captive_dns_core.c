/*
 * captive_dns_core.c — pure captive DNS query parser and response builder
 * (TASKS.md AKN-0008, ADR-0059).
 */
#include "captive_dns_core.h"

#include <string.h>

static uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

akn_err_t captive_dns_parse_query(const uint8_t *pkt, size_t len, captive_dns_query_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (pkt == NULL || len < CAPTIVE_DNS_HDR_LEN || len > CAPTIVE_DNS_MAX_QUERY) {
        return AKN_ERR_INVALID_ARG;
    }

    uint16_t id = get_be16(&pkt[0]);
    uint16_t flags = get_be16(&pkt[2]);
    uint16_t qdcount = get_be16(&pkt[4]);

    if ((flags & 0x8000u) != 0u) {
        return AKN_ERR_INVALID_ARG; /* not a query */
    }
    if (((flags >> 11) & 0x000Fu) != 0u) {
        return AKN_ERR_INVALID_ARG; /* only standard query opcode 0 */
    }
    if (qdcount != 1u) {
        return AKN_ERR_INVALID_ARG;
    }

    size_t off = CAPTIVE_DNS_HDR_LEN;
    size_t name_len = 0u;
    for (;;) {
        if (off >= len) {
            return AKN_ERR_INVALID_ARG;
        }
        uint8_t label = pkt[off++];
        if ((label & 0xC0u) != 0u) {
            return AKN_ERR_INVALID_ARG; /* compression pointer or reserved label type */
        }
        if (label == 0u) {
            break;
        }
        if (off + label > len) {
            return AKN_ERR_INVALID_ARG;
        }
        if (name_len != 0u) {
            if (name_len + 1u > CAPTIVE_DNS_NAME_MAX) {
                return AKN_ERR_INVALID_ARG;
            }
            out->qname[name_len++] = '.';
        }
        if (name_len + label > CAPTIVE_DNS_NAME_MAX) {
            return AKN_ERR_INVALID_ARG;
        }
        for (size_t i = 0u; i < label; i++) {
            uint8_t c = pkt[off + i];
            if (c == 0u) {
                return AKN_ERR_INVALID_ARG; /* dotted form cannot carry NUL */
            }
            out->qname[name_len++] = (char)c;
        }
        off += label;
    }
    out->qname[name_len] = '\0';

    if (off + 4u > len) {
        return AKN_ERR_INVALID_ARG;
    }
    out->id = id;
    out->flags = flags;
    out->qtype = get_be16(&pkt[off]);
    out->qclass = get_be16(&pkt[off + 2u]);
    off += 4u;
    if (off > 0xFFFFu) {
        return AKN_ERR_INVALID_ARG;
    }
    out->question_end = (uint16_t)off;
    return AKN_OK;
}

size_t captive_dns_build_response(const captive_dns_query_t *q, const uint8_t *req,
                                  size_t req_len, const uint8_t portal_ip[4], uint8_t *out,
                                  size_t cap)
{
    if (q == NULL || req == NULL || portal_ip == NULL || out == NULL) {
        return 0u;
    }
    if (q->question_end < CAPTIVE_DNS_HDR_LEN || (size_t)q->question_end > req_len ||
        q->question_end > CAPTIVE_DNS_MAX_QUERY) {
        return 0u;
    }
    bool answer = (q->qtype == CAPTIVE_DNS_TYPE_A && q->qclass == CAPTIVE_DNS_CLASS_IN);
    size_t qlen = (size_t)q->question_end - CAPTIVE_DNS_HDR_LEN;
    size_t total = CAPTIVE_DNS_HDR_LEN + qlen + (answer ? CAPTIVE_DNS_ANSWER_LEN : 0u);
    if (total > cap || total > CAPTIVE_DNS_MAX_RESPONSE) {
        return 0u;
    }

    memset(out, 0, total);
    /* Header. */
    put_be16(&out[0], q->id);
    uint16_t rflags = 0x8080u; /* QR=1, RA=1, RCODE=0 */
    rflags |= (uint16_t)(q->flags & 0x0100u); /* copy RD */
    put_be16(&out[2], rflags);
    put_be16(&out[4], 1u); /* QDCOUNT */
    put_be16(&out[6], answer ? 1u : 0u);
    put_be16(&out[8], 0u);  /* NSCOUNT */
    put_be16(&out[10], 0u); /* ARCOUNT */

    /* Original question name plus type/class. */
    memcpy(&out[CAPTIVE_DNS_HDR_LEN], &req[CAPTIVE_DNS_HDR_LEN], qlen);

    if (answer) {
        uint8_t *a = &out[CAPTIVE_DNS_HDR_LEN + qlen];
        put_be16(&a[0], 0xC00Cu); /* pointer to QNAME at offset 12 */
        put_be16(&a[2], CAPTIVE_DNS_TYPE_A);
        put_be16(&a[4], CAPTIVE_DNS_CLASS_IN);
        put_be32(&a[6], CAPTIVE_DNS_TTL_S);
        put_be16(&a[10], 4u);
        a[12] = portal_ip[0];
        a[13] = portal_ip[1];
        a[14] = portal_ip[2];
        a[15] = portal_ip[3];
    }
    return total;
}

size_t captive_dns_respond(const uint8_t *req, size_t req_len, const uint8_t portal_ip[4],
                           uint8_t *out, size_t cap)
{
    if (req == NULL || portal_ip == NULL || out == NULL) {
        return 0u;
    }
    captive_dns_query_t q;
    if (captive_dns_parse_query(req, req_len, &q) != AKN_OK) {
        return 0u;
    }
    return captive_dns_build_response(&q, req, req_len, portal_ip, out, cap);
}
