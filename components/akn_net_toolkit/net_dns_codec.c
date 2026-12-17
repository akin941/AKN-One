/*
 * net_dns_codec.c — minimal DNS query builder and response parser for A,
 * AAAA and PTR (TASKS.md AKN-0016). Host-testable; no ESP-IDF/lwIP headers.
 */
#include "net_dns_codec.h"

#include <stdio.h>
#include <string.h>

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

static bool label_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_';
}

static bool encode_name(const char *name, uint8_t *out, size_t cap, size_t *pos)
{
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    size_t len = strlen(name);
    if (len > 253u) {
        return false;
    }
    if (name[len - 1u] == '.') {
        len--;
    }
    if (len == 0u) {
        return false;
    }
    size_t o = *pos;
    size_t label_start = 0u;
    size_t labels = 0u;
    for (size_t i = 0u; i <= len; i++) {
        if (i == len || name[i] == '.') {
            size_t ll = i - label_start;
            if (ll == 0u || ll > 63u) {
                return false;
            }
            if (o + 1u + ll >= cap) {
                return false;
            }
            out[o++] = (uint8_t)ll;
            memcpy(out + o, name + label_start, ll);
            for (size_t k = 0u; k < ll; k++) {
                if (!label_char(name[label_start + k])) {
                    return false;
                }
            }
            o += ll;
            labels++;
            label_start = i + 1u;
        }
    }
    if (labels == 0u || o + 1u > cap) {
        return false;
    }
    out[o++] = 0u;
    *pos = o;
    return true;
}

akn_err_t net_dns_build_query(const char *name, net_dns_type_t type, uint16_t id, uint8_t *out,
                              size_t cap, size_t *len)
{
    if (name == NULL || out == NULL || len == NULL || cap < 12u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (type != NET_DNS_A && type != NET_DNS_AAAA && type != NET_DNS_PTR) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, 12u);
    put_u16(out + 0, id);
    put_u16(out + 2, 0x0100u); /* RD */
    put_u16(out + 4, 1u);      /* QDCOUNT */
    size_t pos = 12u;
    if (!encode_name(name, out, cap, &pos)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (pos + 4u > cap) {
        return AKN_ERR_INVALID_ARG;
    }
    put_u16(out + pos, (uint16_t)type);
    put_u16(out + pos + 2u, 1u); /* QCLASS IN */
    *len = pos + 4u;
    return AKN_OK;
}

static akn_err_t skip_name(const uint8_t *msg, size_t len, size_t pos, size_t *next)
{
    size_t p = pos;
    bool jumped = false;
    size_t end = pos;
    unsigned jumps = 0u;
    bool seen[NET_DNS_MAX_MSG];
    memset(seen, 0, sizeof(seen));
    for (;;) {
        if (p >= len) {
            return AKN_ERR_INVALID_ARG;
        }
        uint8_t b = msg[p];
        if (b == 0u) {
            p++;
            if (!jumped) {
                end = p;
            }
            *next = end;
            return AKN_OK;
        }
        if ((b & 0xC0u) == 0xC0u) {
            if (p + 1u >= len) {
                return AKN_ERR_INVALID_ARG;
            }
            size_t ptr = (size_t)(((size_t)(b & 0x3Fu) << 8) | msg[p + 1u]);
            if (ptr >= len || ptr >= NET_DNS_MAX_MSG) {
                return AKN_ERR_INVALID_ARG;
            }
            if (++jumps > 32u || seen[ptr]) {
                return AKN_ERR_INVALID_ARG;
            }
            seen[ptr] = true;
            if (!jumped) {
                end = p + 2u;
                jumped = true;
            }
            p = ptr;
            continue;
        }
        if ((b & 0xC0u) != 0u) {
            return AKN_ERR_INVALID_ARG;
        }
        size_t ll = (size_t)b;
        if (ll > 63u || p + 1u + ll > len) {
            return AKN_ERR_INVALID_ARG;
        }
        p += 1u + ll;
        if (!jumped) {
            end = p;
        }
    }
}

static akn_err_t decode_name(const uint8_t *msg, size_t len, size_t pos, char *out, size_t cap)
{
    if (out == NULL || cap == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t p = pos;
    size_t o = 0u;
    unsigned jumps = 0u;
    bool seen[NET_DNS_MAX_MSG];
    memset(seen, 0, sizeof(seen));
    for (;;) {
        if (p >= len) {
            return AKN_ERR_INVALID_ARG;
        }
        uint8_t b = msg[p];
        if (b == 0u) {
            break;
        }
        if ((b & 0xC0u) == 0xC0u) {
            if (p + 1u >= len) {
                return AKN_ERR_INVALID_ARG;
            }
            size_t ptr = (size_t)(((size_t)(b & 0x3Fu) << 8) | msg[p + 1u]);
            if (ptr >= len || ptr >= NET_DNS_MAX_MSG) {
                return AKN_ERR_INVALID_ARG;
            }
            if (++jumps > 32u || seen[ptr]) {
                return AKN_ERR_INVALID_ARG;
            }
            seen[ptr] = true;
            p = ptr;
            continue;
        }
        if ((b & 0xC0u) != 0u) {
            return AKN_ERR_INVALID_ARG;
        }
        size_t ll = (size_t)b;
        if (ll > 63u || p + 1u + ll > len) {
            return AKN_ERR_INVALID_ARG;
        }
        if (o > 0u) {
            if (o + 1u >= cap) {
                return AKN_ERR_NO_SPACE;
            }
            out[o++] = '.';
        }
        if (o + ll >= cap) {
            return AKN_ERR_NO_SPACE;
        }
        for (size_t i = 0u; i < ll; i++) {
            char c = (char)msg[p + 1u + i];
            if (c == '\0' || c == '.') {
                return AKN_ERR_INVALID_ARG;
            }
            out[o++] = c;
        }
        p += 1u + ll;
    }
    out[o] = '\0';
    return AKN_OK;
}

akn_err_t net_dns_parse_response(const uint8_t *msg, size_t len, uint16_t expect_id,
                                 net_dns_response_t *out)
{
    if (msg == NULL || out == NULL || len < 12u || len > 4096u) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    uint16_t id = get_u16(msg + 0);
    if (expect_id != 0u && id != expect_id) {
        return AKN_ERR_INVALID_ARG;
    }
    uint16_t flags = get_u16(msg + 2);
    uint16_t qd = get_u16(msg + 4);
    uint16_t an = get_u16(msg + 6);
    out->id = id;
    out->rcode = (int16_t)(flags & 0x000Fu);
    size_t pos = 12u;
    for (uint16_t i = 0u; i < qd; i++) {
        size_t next = 0u;
        AKN_CHECK_RET(skip_name(msg, len, pos, &next));
        if (next + 4u > len) {
            return AKN_ERR_INVALID_ARG;
        }
        pos = next + 4u;
    }
    for (uint16_t i = 0u; i < an && out->answer_count < NET_DNS_MAX_ANSWERS; i++) {
        size_t next = 0u;
        AKN_CHECK_RET(skip_name(msg, len, pos, &next));
        pos = next;
        if (pos + 10u > len) {
            return AKN_ERR_INVALID_ARG;
        }
        uint16_t rtype = get_u16(msg + pos);
        uint16_t rclass = get_u16(msg + pos + 2u);
        uint32_t ttl = ((uint32_t)get_u16(msg + pos + 4u) << 16) | get_u16(msg + pos + 6u);
        uint16_t rdlen = get_u16(msg + pos + 8u);
        pos += 10u;
        if (pos + rdlen > len) {
            return AKN_ERR_INVALID_ARG;
        }
        if (rclass == 1u && rtype == NET_DNS_A && rdlen == 4u) {
            uint8_t idx = out->answer_count++;
            out->types[idx] = NET_DNS_A;
            out->ttl[idx] = ttl;
            out->data[idx].a = ((uint32_t)msg[pos] << 24) | ((uint32_t)msg[pos + 1u] << 16) |
                               ((uint32_t)msg[pos + 2u] << 8) | (uint32_t)msg[pos + 3u];
            out->data_len[idx] = 4u;
        } else if (rclass == 1u && rtype == NET_DNS_AAAA && rdlen == 16u) {
            uint8_t idx = out->answer_count++;
            out->types[idx] = NET_DNS_AAAA;
            out->ttl[idx] = ttl;
            memcpy(out->data[idx].aaaa, msg + pos, 16u);
            out->data_len[idx] = 16u;
        } else if (rclass == 1u && rtype == NET_DNS_PTR) {
            char name[NET_DNS_MAX_NAME];
            akn_err_t e = decode_name(msg, len, pos, name, sizeof name);
            if (e == AKN_OK) {
                uint8_t idx = out->answer_count++;
                out->types[idx] = NET_DNS_PTR;
                out->ttl[idx] = ttl;
                size_t nl = strlen(name);
                if (nl >= sizeof out->data[idx].ptr) {
                    return AKN_ERR_NO_SPACE;
                }
                memcpy(out->data[idx].ptr, name, nl + 1u);
                out->data_len[idx] = (uint8_t)nl;
            } else if (e == AKN_ERR_NO_SPACE) {
                return e;
            } else {
                return e;
            }
        }
        pos += rdlen;
    }
    return AKN_OK;
}

akn_err_t net_dns_ptr_name(uint32_t ip, char *out, size_t n)
{
    if (out == NULL || n < 20u) {
        return AKN_ERR_INVALID_ARG;
    }
    unsigned a = (unsigned)((ip >> 24) & 0xFFu);
    unsigned b = (unsigned)((ip >> 16) & 0xFFu);
    unsigned c = (unsigned)((ip >> 8) & 0xFFu);
    unsigned d = (unsigned)(ip & 0xFFu);
    int w = snprintf(out, n, "%u.%u.%u.%u.in-addr.arpa", d, c, b, a);
    if (w < 0 || (size_t)w >= n) {
        return AKN_ERR_NO_SPACE;
    }
    return AKN_OK;
}

const char *net_dns_type_name(net_dns_type_t type)
{
    switch (type) {
        case NET_DNS_A:
            return "A";
        case NET_DNS_AAAA:
            return "AAAA";
        case NET_DNS_PTR:
            return "PTR";
    }
    return "?";
}

const char *net_dns_rcode_name(int rcode)
{
    switch (rcode) {
        case NET_DNS_RCODE_OK:
            return "OK";
        case NET_DNS_RCODE_FORMAT:
            return "FORMERR";
        case NET_DNS_RCODE_SERVFAIL:
            return "SERVFAIL";
        case NET_DNS_RCODE_NXDOMAIN:
            return "NXDOMAIN";
        case NET_DNS_RCODE_NOTIMP:
            return "NOTIMP";
        case NET_DNS_RCODE_REFUSED:
            return "REFUSED";
    }
    return "?";
}
