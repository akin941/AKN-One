/*
 * net_tls_fmt.c — pure TLS certificate metadata formatting core
 * (TASKS.md AKN-0017, ADR-0066). No ESP-IDF, lwIP or mbedTLS headers.
 */
#include "net_tls_fmt.h"

#include <stdio.h>
#include <string.h>

#define TLS_CLOCK_FLOOR_UNIX 946684800ULL  /* 2000-01-01T00:00:00Z */
#define TLS_CLOCK_CEIL_UNIX  4102444800ULL /* 2100-01-01T00:00:00Z */

void net_tls_info_init(net_tls_info_t *info)
{
    if (info != NULL) {
        memset(info, 0, sizeof *info);
    }
}

static bool time_fields_valid(const net_tls_time_t *t)
{
    if (t == NULL || !t->present) {
        return false;
    }
    if (t->year < 1970 || t->year > 9999) {
        return false;
    }
    if (t->mon < 1 || t->mon > 12) {
        return false;
    }
    if (t->day < 1 || t->day > 31) {
        return false;
    }
    if (t->hour < 0 || t->hour > 23) {
        return false;
    }
    if (t->min < 0 || t->min > 59) {
        return false;
    }
    if (t->sec < 0 || t->sec > 59) {
        return false;
    }
    return true;
}

akn_err_t net_tls_format_time(const net_tls_time_t *t, char *out, size_t n)
{
    if (out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!time_fields_valid(t)) {
        return AKN_ERR_INVALID_ARG;
    }
    int w = snprintf(out, n, "%04d-%02d-%02d %02d:%02d:%02d UTC", t->year, t->mon, t->day,
                     t->hour, t->min, t->sec);
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

static void utc_from_unix(uint64_t t, int *year, int *mon, int *day, int *hour, int *min,
                          int *sec)
{
    uint64_t days = t / 86400ULL;
    uint32_t rem = (uint32_t)(t % 86400ULL);
    *hour = (int)(rem / 3600u);
    rem %= 3600u;
    *min = (int)(rem / 60u);
    *sec = (int)(rem % 60u);
    int64_t z = (int64_t)days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    int64_t y0 = (int64_t)yoe + era * 400;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp = (5u * doy + 2u) / 153u;
    uint32_t d0 = doy - (153u * mp + 2u) / 5u + 1u;
    uint32_t m0 = mp < 10u ? mp + 3u : mp - 9u;
    *year = (int)(y0 + (m0 <= 2u ? 1 : 0));
    *mon = (int)m0;
    *day = (int)d0;
}

static int cmp_fields(int y1, int m1, int d1, int h1, int mi1, int s1, int y2, int m2, int d2,
                      int h2, int mi2, int s2)
{
    int a[6] = {y1, m1, d1, h1, mi1, s1};
    int b[6] = {y2, m2, d2, h2, mi2, s2};
    for (size_t i = 0u; i < 6u; i++) {
        if (a[i] < b[i]) {
            return -1;
        }
        if (a[i] > b[i]) {
            return 1;
        }
    }
    return 0;
}

net_tls_validity_t net_tls_check_validity(const net_tls_cert_t *c, uint64_t now_unix)
{
    if (c == NULL || !time_fields_valid(&c->not_before) ||
        !time_fields_valid(&c->not_after)) {
        return NET_TLS_VALIDITY_UNKNOWN;
    }
    if (now_unix < TLS_CLOCK_FLOOR_UNIX || now_unix > TLS_CLOCK_CEIL_UNIX) {
        return NET_TLS_VALIDITY_CLOCK_UNKNOWN;
    }
    int ny = 0, nm = 0, nd = 0, nh = 0, nmi = 0, ns = 0;
    utc_from_unix(now_unix, &ny, &nm, &nd, &nh, &nmi, &ns);
    int before = cmp_fields(ny, nm, nd, nh, nmi, ns, c->not_before.year, c->not_before.mon,
                            c->not_before.day, c->not_before.hour, c->not_before.min,
                            c->not_before.sec);
    int after = cmp_fields(ny, nm, nd, nh, nmi, ns, c->not_after.year, c->not_after.mon,
                           c->not_after.day, c->not_after.hour, c->not_after.min,
                           c->not_after.sec);
    if (before < 0) {
        return NET_TLS_VALIDITY_NOT_YET_VALID;
    }
    if (after > 0) {
        return NET_TLS_VALIDITY_EXPIRED;
    }
    return NET_TLS_VALIDITY_VALID;
}

const char *net_tls_validity_str(net_tls_validity_t v)
{
    switch (v) {
        case NET_TLS_VALIDITY_UNKNOWN:
            return "unknown";
        case NET_TLS_VALIDITY_CLOCK_UNKNOWN:
            return "clock unknown";
        case NET_TLS_VALIDITY_VALID:
            return "valid";
        case NET_TLS_VALIDITY_NOT_YET_VALID:
            return "not yet valid";
        case NET_TLS_VALIDITY_EXPIRED:
            return "expired";
    }
    return "unknown";
}

const char *net_tls_key_type_str(net_tls_key_type_t t)
{
    switch (t) {
        case NET_TLS_KEY_UNKNOWN:
            return "unknown";
        case NET_TLS_KEY_RSA:
            return "RSA";
        case NET_TLS_KEY_EC:
            return "EC";
    }
    return "unknown";
}

static bool append_piece(char *out, size_t n, size_t *pos, const char *text)
{
    size_t len = strlen(text);
    if (*pos + len >= n) {
        return false;
    }
    memcpy(out + *pos, text, len);
    *pos += len;
    out[*pos] = '\0';
    return true;
}

static akn_err_t format_dn(const char *cn, const char *o, const char *ou, char *out,
                           size_t n)
{
    if (out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    size_t pos = 0u;
    bool any = false;
    bool ok = true;
    if (cn != NULL && cn[0] != '\0') {
        ok = append_piece(out, n, &pos, "CN=") && append_piece(out, n, &pos, cn);
        any = true;
    }
    if (ok && o != NULL && o[0] != '\0') {
        ok = append_piece(out, n, &pos, any ? ", O=" : "O=") && append_piece(out, n, &pos, o);
        any = true;
    }
    if (ok && ou != NULL && ou[0] != '\0') {
        ok = append_piece(out, n, &pos, any ? ", OU=" : "OU=") &&
             append_piece(out, n, &pos, ou);
        any = true;
    }
    if (!ok) {
        out[0] = '\0';
        return AKN_ERR_NO_SPACE;
    }
    if (!any) {
        if (!append_piece(out, n, &pos, "(empty)")) {
            out[0] = '\0';
            return AKN_ERR_NO_SPACE;
        }
    }
    return AKN_OK;
}

akn_err_t net_tls_format_subject(const net_tls_cert_t *c, char *out, size_t n)
{
    if (c == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    return format_dn(c->subject_cn, c->subject_o, c->subject_ou, out, n);
}

akn_err_t net_tls_format_issuer(const net_tls_cert_t *c, char *out, size_t n)
{
    if (c == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    return format_dn(c->issuer_cn, c->issuer_o, c->issuer_ou, out, n);
}

akn_err_t net_tls_format_san(const net_tls_cert_t *c, char *out, size_t n)
{
    if (c == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    size_t pos = 0u;
    if (c->san_count == 0u) {
        return append_piece(out, n, &pos, "none") ? AKN_OK : AKN_ERR_NO_SPACE;
    }
    bool ok = append_piece(out, n, &pos, "DNS:");
    for (uint8_t i = 0u; i < c->san_count && ok; i++) {
        if (i > 0u) {
            ok = append_piece(out, n, &pos, ", ");
        }
        if (ok) {
            ok = append_piece(out, n, &pos, c->san_dns[i]);
        }
    }
    if (ok && c->san_truncated) {
        ok = append_piece(out, n, &pos, "...");
    }
    if (!ok) {
        out[0] = '\0';
        return AKN_ERR_NO_SPACE;
    }
    return AKN_OK;
}

akn_err_t net_tls_format_key(const net_tls_cert_t *c, char *out, size_t n)
{
    if (c == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    int w;
    if (c->key_type == NET_TLS_KEY_UNKNOWN) {
        w = snprintf(out, n, "unknown key");
    } else {
        w = snprintf(out, n, "%s %u-bit", net_tls_key_type_str(c->key_type),
                     (unsigned)c->key_bits);
    }
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

akn_err_t net_tls_format_verify(bool verified, char *out, size_t n)
{
    if (out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    int w = snprintf(out, n, "%s", verified ? "verify: verified"
                                            : "verify: not verified (inspection)");
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

akn_err_t net_tls_format_summary(const net_tls_info_t *info, uint64_t now_unix, char *out,
                                 size_t n)
{
    if (info == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    const char *cn = info->leaf.subject_cn[0] != '\0' ? info->leaf.subject_cn : "(no CN)";
    char key[32];
    if (net_tls_format_key(&info->leaf, key, sizeof key) != AKN_OK) {
        return AKN_ERR_NO_SPACE;
    }
    net_tls_validity_t v = net_tls_check_validity(&info->leaf, now_unix);
    int w = snprintf(out, n, "CN=%s | %s | %s", cn, key, net_tls_validity_str(v));
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

size_t net_tls_chain_lines(const net_tls_info_t *info)
{
    if (info == NULL) {
        return 0u;
    }
    size_t n = 1u + (size_t)info->chain_count;
    size_t max = 1u + (size_t)NET_TLS_CHAIN_MAX;
    return n > max ? max : n;
}

akn_err_t net_tls_format_chain_line(const net_tls_info_t *info, size_t index, char *out,
                                    size_t n)
{
    if (info == NULL || out == NULL || n == 0u || index >= net_tls_chain_lines(info)) {
        return AKN_ERR_INVALID_ARG;
    }
    int w;
    if (index == 0u) {
        const char *cn = info->leaf.subject_cn[0] != '\0' ? info->leaf.subject_cn : "(empty)";
        w = snprintf(out, n, "0 leaf CN=%s", cn);
    } else {
        const net_tls_chain_entry_t *e = &info->chain[index - 1u];
        const char *cn = e->subject_cn[0] != '\0' ? e->subject_cn : "(empty)";
        w = snprintf(out, n, "%u issuer CN=%s", (unsigned)index, cn);
    }
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

akn_err_t net_tls_format_chain_summary(const net_tls_info_t *info, char *out, size_t n)
{
    if (info == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    size_t pos = 0u;
    bool ok = append_piece(out, n, &pos, "leaf CN=") &&
              append_piece(out, n, &pos,
                           info->leaf.subject_cn[0] != '\0' ? info->leaf.subject_cn
                                                           : "(empty)");
    for (uint8_t i = 0u; i < info->chain_count && ok; i++) {
        const char *cn = info->chain[i].subject_cn[0] != '\0' ? info->chain[i].subject_cn
                                                             : "(empty)";
        ok = append_piece(out, n, &pos, " <- issuer CN=") && append_piece(out, n, &pos, cn);
    }
    if (ok && info->chain_truncated) {
        ok = append_piece(out, n, &pos, " ...");
    }
    if (!ok) {
        out[0] = '\0';
        return AKN_ERR_NO_SPACE;
    }
    return AKN_OK;
}
