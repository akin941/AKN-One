/*
 * net_http.c — pure bounded HTTP client core (TASKS.md AKN-0017,
 * ADR-0066). Host-testable: no ESP-IDF, lwIP or mbedTLS headers.
 */
#include "net_http.h"

#include <stdio.h>
#include <string.h>

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool is_host_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '.' || c == '-' || c == '_';
}

static bool valid_host(const char *h, size_t len)
{
    if (h == NULL || len == 0u || len >= NET_HTTP_HOST_MAX) {
        return false;
    }
    size_t label = 0u;
    for (size_t i = 0u; i < len; i++) {
        char c = h[i];
        if (c == '.') {
            if (label == 0u || label > 63u) {
                return false;
            }
            label = 0u;
            continue;
        }
        if (!is_host_char(c)) {
            return false;
        }
        label++;
        if (label > 63u) {
            return false;
        }
    }
    return label > 0u;
}

static bool valid_path(const char *p, size_t len)
{
    if (p == NULL || len == 0u || len >= NET_HTTP_PATH_MAX || p[0] != '/') {
        return false;
    }
    for (size_t i = 0u; i < len; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c < 0x21u || c > 0x7Eu) {
            return false;
        }
    }
    return true;
}

static bool parse_port(const char *s, size_t len, uint16_t *out)
{
    if (s == NULL || out == NULL || len == 0u || len > 5u) {
        return false;
    }
    uint32_t v = 0u;
    for (size_t i = 0u; i < len; i++) {
        if (!is_digit(s[i])) {
            return false;
        }
        v = v * 10u + (uint32_t)(s[i] - '0');
    }
    if (v == 0u || v > 65535u) {
        return false;
    }
    *out = (uint16_t)v;
    return true;
}

akn_err_t net_http_parse_host_port(const char *input, char *host, size_t host_cap,
                                   uint16_t default_port, uint16_t *port)
{
    if (input == NULL || host == NULL || host_cap == 0u || port == NULL ||
        default_port == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t len = strlen(input);
    if (len == 0u || len > NET_HTTP_HOST_MAX + 7u) {
        return AKN_ERR_INVALID_ARG;
    }
    const char *colon = strchr(input, ':');
    size_t hlen = len;
    uint16_t p = default_port;
    if (colon != NULL) {
        if (strchr(colon + 1, ':') != NULL) {
            return AKN_ERR_INVALID_ARG;
        }
        hlen = (size_t)(colon - input);
        if (!parse_port(colon + 1, len - hlen - 1u, &p)) {
            return AKN_ERR_INVALID_ARG;
        }
    }
    if (!valid_host(input, hlen)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (hlen + 1u > host_cap) {
        return AKN_ERR_NO_SPACE;
    }
    memcpy(host, input, hlen);
    host[hlen] = '\0';
    *port = p;
    return AKN_OK;
}

akn_err_t net_http_parse_url(const char *input, net_http_request_t *out)
{
    if (input == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    out->method = NET_HTTP_METHOD_GET;
    size_t len = strlen(input);
    if (len == 0u || len > NET_HTTP_HOST_MAX + NET_HTTP_PATH_MAX + 16u) {
        return AKN_ERR_INVALID_ARG;
    }
    const char *p = input;
    bool tls = false;
    if (strncmp(p, "http://", 7u) == 0) {
        p += 7;
    } else if (strncmp(p, "https://", 8u) == 0) {
        p += 8;
        tls = true;
    } else if (strstr(p, "://") != NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    for (const char *q = p; *q != '\0'; q++) {
        unsigned char c = (unsigned char)*q;
        if (c <= 0x20u || c > 0x7Eu) {
            return AKN_ERR_INVALID_ARG;
        }
    }
    const char *slash = strchr(p, '/');
    size_t hostlen = slash != NULL ? (size_t)(slash - p) : strlen(p);
    if (hostlen == 0u || hostlen >= NET_HTTP_HOST_MAX + 7u) {
        return AKN_ERR_INVALID_ARG;
    }
    char hostport[NET_HTTP_HOST_MAX + 7u];
    memcpy(hostport, p, hostlen);
    hostport[hostlen] = '\0';
    uint16_t port = 0u;
    akn_err_t e = net_http_parse_host_port(hostport, out->host, sizeof out->host,
                                           tls ? 443u : 80u, &port);
    if (e != AKN_OK) {
        return e;
    }
    out->port = port;
    out->tls = tls;
    const char *path = slash != NULL ? slash : "/";
    size_t plen = strlen(path);
    if (!valid_path(path, plen)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (plen + 1u > sizeof out->path) {
        return AKN_ERR_NO_SPACE;
    }
    memcpy(out->path, path, plen + 1u);
    return AKN_OK;
}

static bool append_str(char *out, size_t cap, size_t *pos, const char *s)
{
    size_t n = strlen(s);
    if (*pos + n + 1u > cap) {
        return false;
    }
    memcpy(out + *pos, s, n);
    *pos += n;
    out[*pos] = '\0';
    return true;
}

akn_err_t net_http_build_request(const net_http_request_t *req, char *out, size_t cap,
                                 size_t *len)
{
    if (len != NULL) {
        *len = 0u;
    }
    if (req == NULL || out == NULL || cap == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!valid_host(req->host, strlen(req->host)) || req->port == 0u ||
        !valid_path(req->path, strlen(req->path))) {
        return AKN_ERR_INVALID_ARG;
    }
    const char *method = NULL;
    switch (req->method) {
        case NET_HTTP_METHOD_GET:
            method = "GET";
            break;
        case NET_HTTP_METHOD_HEAD:
            method = "HEAD";
            break;
    }
    if (method == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    size_t pos = 0u;
    bool ok = append_str(out, cap, &pos, method) && append_str(out, cap, &pos, " ") &&
              append_str(out, cap, &pos, req->path) &&
              append_str(out, cap, &pos, " HTTP/1.1\r\nHost: ") &&
              append_str(out, cap, &pos, req->host);
    bool default_port = (req->tls && req->port == 443u) || (!req->tls && req->port == 80u);
    if (ok && !default_port) {
        char portbuf[8];
        int w = snprintf(portbuf, sizeof portbuf, ":%u", (unsigned)req->port);
        ok = w > 0 && (size_t)w < sizeof portbuf && append_str(out, cap, &pos, portbuf);
    }
    ok = ok && append_str(out, cap, &pos, "\r\nUser-Agent: AKN-ONE/1\r\n"
                                         "Accept: */*\r\nConnection: close\r\n\r\n");
    if (!ok) {
        out[0] = '\0';
        return AKN_ERR_NO_SPACE;
    }
    if (len != NULL) {
        *len = pos;
    }
    return AKN_OK;
}

static bool ci_equal(const uint8_t *a, size_t alen, const char *b)
{
    size_t blen = strlen(b);
    if (alen != blen) {
        return false;
    }
    for (size_t i = 0u; i < alen; i++) {
        unsigned char ca = a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') {
            ca = (unsigned char)(ca + ('a' - 'A'));
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (unsigned char)(cb + ('a' - 'A'));
        }
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

static bool value_has_chunked(const uint8_t *v, size_t vlen)
{
    size_t i = 0u;
    while (i < vlen) {
        while (i < vlen && (v[i] == ' ' || v[i] == '\t' || v[i] == ',')) {
            i++;
        }
        size_t start = i;
        while (i < vlen && v[i] != ',') {
            i++;
        }
        size_t end = i;
        while (end > start && (v[end - 1u] == ' ' || v[end - 1u] == '\t')) {
            end--;
        }
        if (ci_equal(v + start, end - start, "chunked")) {
            return true;
        }
    }
    return false;
}

static bool parse_content_length(const uint8_t *v, size_t vlen, uint32_t *out)
{
    if (vlen == 0u) {
        return false;
    }
    uint64_t acc = 0u;
    for (size_t i = 0u; i < vlen; i++) {
        if (!is_digit((char)v[i])) {
            return false;
        }
        acc = acc * 10u + (uint64_t)(v[i] - '0');
        if (acc > 0xFFFFFFFFULL) {
            return false;
        }
    }
    *out = (uint32_t)acc;
    return true;
}

static void scan_binary(bool *binary, const uint8_t *data, size_t n)
{
    for (size_t i = 0u; i < n; i++) {
        uint8_t c = data[i];
        if (c == 0u || (c < 0x20u && c != '\t' && c != '\r' && c != '\n') || c == 0x7Fu) {
            *binary = true;
        }
    }
}

static void append_body(net_http_response_t *out, const uint8_t *data, size_t n)
{
    size_t room = (size_t)NET_HTTP_PREVIEW_MAX - (size_t)out->body_len;
    size_t take = n < room ? n : room;
    if (take > 0u) {
        memcpy(out->body + out->body_len, data, take);
        out->body_len += (uint32_t)take;
        scan_binary(&out->body_binary, out->body + out->body_len - (uint32_t)take, take);
    }
}

static bool parse_status_line(const uint8_t *line, size_t len, net_http_response_t *out)
{
    if (len < 12u || memcmp(line, "HTTP/1.", 7u) != 0) {
        return false;
    }
    if (line[7] != '0' && line[7] != '1') {
        return false;
    }
    if (line[8] != ' ') {
        return false;
    }
    if (!is_digit((char)line[9]) || !is_digit((char)line[10]) ||
        !is_digit((char)line[11])) {
        return false;
    }
    uint16_t status = (uint16_t)((line[9] - '0') * 100u + (line[10] - '0') * 10u +
                                  (line[11] - '0'));
    if (status < 100u || status > 599u) {
        return false;
    }
    if (len > 12u && line[12] != ' ') {
        return false;
    }
    for (size_t i = 13u; i < len; i++) {
        if (line[i] < 0x20u || line[i] > 0x7Eu) {
            return false;
        }
    }
    out->status = status;
    out->http10 = line[7] == '0';
    size_t rstart = len > 12u ? 13u : len;
    while (rstart < len && line[rstart] == ' ') {
        rstart++;
    }
    size_t rlen = len > rstart ? len - rstart : 0u;
    if (rlen >= sizeof out->reason) {
        rlen = sizeof out->reason - 1u;
    }
    if (rlen > 0u) {
        memcpy(out->reason, line + rstart, rlen);
    }
    out->reason[rlen] = '\0';
    return true;
}

static bool parse_header_line(const uint8_t *line, size_t len, net_http_response_t *out,
                              bool *bad)
{
    *bad = false;
    for (size_t i = 0u; i < len; i++) {
        if (line[i] == 0u || (line[i] < 0x20u && line[i] != '\t') || line[i] == 0x7Fu) {
            *bad = true;
            return false;
        }
    }
    const uint8_t *colon = memchr(line, ':', len);
    if (colon == NULL || colon == line) {
        *bad = true;
        return false;
    }
    size_t name_len = (size_t)(colon - line);
    for (size_t i = 0u; i < name_len; i++) {
        if (line[i] == ' ' || line[i] == '\t') {
            *bad = true;
            return false;
        }
    }
    const uint8_t *v = colon + 1;
    size_t vlen = len - name_len - 1u;
    while (vlen > 0u && (*v == ' ' || *v == '\t')) {
        v++;
        vlen--;
    }
    while (vlen > 0u && (v[vlen - 1u] == ' ' || v[vlen - 1u] == '\t')) {
        vlen--;
    }
    if (ci_equal(line, name_len, "content-length")) {
        uint32_t cl = 0u;
        if (!parse_content_length(v, vlen, &cl)) {
            *bad = true;
            return false;
        }
        if (out->has_content_length && out->content_length != cl) {
            *bad = true;
            return false;
        }
        out->has_content_length = true;
        out->content_length = cl;
    } else if (ci_equal(line, name_len, "transfer-encoding")) {
        if (value_has_chunked(v, vlen)) {
            out->chunked = true;
        }
    }
    if (out->header_count < NET_HTTP_MAX_HEADERS) {
        size_t copy_len = len < NET_HTTP_HEADER_LINE_MAX - 1u ? len
                                                               : NET_HTTP_HEADER_LINE_MAX - 1u;
        memcpy(out->headers[out->header_count], line, copy_len);
        out->headers[out->header_count][copy_len] = '\0';
        out->header_count++;
    } else {
        out->headers_truncated = true;
    }
    return true;
}

static akn_err_t parse_chunked(const uint8_t *data, size_t len, size_t start, bool eof,
                               net_http_response_t *out)
{
    size_t pos = start;
    uint32_t chunks = 0u;
    uint64_t decoded = 0u;
    bool terminated = false;
    while (pos < len) {
        if (++chunks > NET_HTTP_MAX_CHUNKS) {
            break;
        }
        size_t nl = pos;
        while (nl < len && data[nl] != '\n') {
            nl++;
        }
        if (nl >= len) {
            break;
        }
        size_t line_end = nl;
        if (line_end > pos && data[line_end - 1u] == '\r') {
            line_end--;
        }
        size_t i = pos;
        uint64_t size = 0u;
        size_t digits = 0u;
        while (i < line_end && data[i] != ';') {
            uint8_t c = data[i];
            uint32_t d;
            if (c >= '0' && c <= '9') {
                d = (uint32_t)(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                d = (uint32_t)(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                d = (uint32_t)(c - 'A' + 10);
            } else if (c == ' ' || c == '\t') {
                i++;
                continue;
            } else {
                return AKN_ERR_INVALID_ARG;
            }
            size = size * 16u + d;
            if (size > 0x7FFFFFFFULL) {
                return AKN_ERR_INVALID_ARG;
            }
            digits++;
            i++;
        }
        if (digits == 0u) {
            return AKN_ERR_INVALID_ARG;
        }
        pos = nl + 1u;
        if (size == 0u) {
            terminated = true;
            break;
        }
        size_t avail = len - pos;
        size_t take = (size_t)size < avail ? (size_t)size : avail;
        append_body(out, data + pos, take);
        decoded += (uint64_t)take;
        pos += take;
        if ((size_t)size > take) {
            break; /* partial chunk at buffer end */
        }
        if (pos + 1u < len && data[pos] == '\r' && data[pos + 1u] == '\n') {
            pos += 2u;
        } else if (pos < len && data[pos] == '\n') {
            pos += 1u;
        } else if (pos >= len || (pos + 1u == len && data[pos] == '\r')) {
            break;
        } else {
            return AKN_ERR_INVALID_ARG;
        }
    }
    (void)eof;
    out->chunked = true;
    out->body_complete = terminated;
    out->body_bytes = decoded > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (uint32_t)decoded;
    out->body_preview_only = !terminated || decoded > (uint64_t)out->body_len;
    out->chunked_preview_only = out->body_preview_only;
    return AKN_OK;
}

akn_err_t net_http_parse_response(const uint8_t *data, size_t len, bool head_request, bool eof,
                                  net_http_response_t *out)
{
    if (data == NULL || out == NULL || len == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    size_t pos = 0u;
    size_t nl = 0u;
    while (nl < len && data[nl] != '\n') {
        nl++;
    }
    if (nl >= len) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t end = nl;
    if (end > 0u && data[end - 1u] == '\r') {
        end--;
    }
    if (!parse_status_line(data, end, out)) {
        return AKN_ERR_INVALID_ARG;
    }
    pos = nl + 1u;
    bool header_done = false;
    while (pos < len) {
        nl = pos;
        while (nl < len && data[nl] != '\n') {
            nl++;
        }
        if (nl >= len) {
            return AKN_ERR_INVALID_ARG;
        }
        end = nl;
        if (end > pos && data[end - 1u] == '\r') {
            end--;
        }
        size_t line_len = end - pos;
        pos = nl + 1u;
        if (line_len == 0u) {
            header_done = true;
            break;
        }
        bool bad = false;
        if (!parse_header_line(data + end - line_len, line_len, out, &bad) || bad) {
            return AKN_ERR_INVALID_ARG;
        }
    }
    if (!header_done) {
        return AKN_ERR_INVALID_ARG;
    }
    if (head_request) {
        out->body_complete = true;
        out->body_bytes = 0u;
        out->body_len = 0u;
        out->body_preview_only = false;
        out->chunked_preview_only = false;
        return AKN_OK;
    }
    if (out->chunked) {
        return parse_chunked(data, len, pos, eof, out);
    }
    size_t avail = len - pos;
    if (avail > 0xFFFFFFFFu) {
        return AKN_ERR_INVALID_ARG;
    }
    if (out->has_content_length) {
        size_t take = avail < (size_t)out->content_length ? avail
                                                          : (size_t)out->content_length;
        out->body_bytes = (uint32_t)take;
        append_body(out, data + pos, take);
        out->body_complete = avail >= (size_t)out->content_length;
        out->body_preview_only = (size_t)out->content_length > (size_t)out->body_len;
    } else {
        out->body_bytes = (uint32_t)avail;
        append_body(out, data + pos, avail);
        out->body_complete = eof;
        out->body_preview_only = avail > (size_t)NET_HTTP_PREVIEW_MAX;
    }
    return AKN_OK;
}

akn_err_t net_http_format_status(const net_http_response_t *r, char *out, size_t n)
{
    if (r == NULL || out == NULL || n == 0u || r->status == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    int w;
    if (r->reason[0] != '\0') {
        w = snprintf(out, n, "HTTP %u %s", (unsigned)r->status, r->reason);
    } else {
        w = snprintf(out, n, "HTTP %u", (unsigned)r->status);
    }
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

akn_err_t net_http_format_header(const net_http_response_t *r, size_t index, char *out,
                                 size_t n)
{
    if (r == NULL || out == NULL || n == 0u || index >= r->header_count) {
        return AKN_ERR_INVALID_ARG;
    }
    int w = snprintf(out, n, "%s", r->headers[index]);
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

akn_err_t net_http_format_body_summary(const net_http_response_t *r, bool head_request,
                                       char *out, size_t n)
{
    if (r == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    const char *kind = r->body_binary ? "binary body" : "body";
    int w;
    if (head_request) {
        w = snprintf(out, n, "body 0 B (HEAD)");
    } else if (r->chunked_preview_only) {
        w = snprintf(out, n, "%s chunked (preview only) %lu B", kind,
                     (unsigned long)r->body_bytes);
    } else if (r->has_content_length) {
        if (!r->body_complete) {
            w = snprintf(out, n, "%s %lu/%lu B (incomplete)", kind,
                         (unsigned long)r->body_bytes, (unsigned long)r->content_length);
        } else if (r->body_preview_only) {
            w = snprintf(out, n, "%s %lu B (preview %lu B)", kind,
                         (unsigned long)r->content_length, (unsigned long)r->body_len);
        } else {
            w = snprintf(out, n, "%s %lu B", kind, (unsigned long)r->content_length);
        }
    } else if (!r->body_complete) {
        w = snprintf(out, n, "%s %lu B (incomplete)", kind, (unsigned long)r->body_bytes);
    } else if (r->body_preview_only) {
        w = snprintf(out, n, "%s %lu B (preview %lu B)", kind, (unsigned long)r->body_bytes,
                     (unsigned long)r->body_len);
    } else {
        w = snprintf(out, n, "%s %lu B", kind, (unsigned long)r->body_bytes);
    }
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

const char *net_http_error_str(net_http_error_t err)
{
    switch (err) {
        case NET_HTTP_ERR_NONE:
            return "none";
        case NET_HTTP_ERR_DNS:
            return "dns";
        case NET_HTTP_ERR_CONNECT:
            return "connect";
        case NET_HTTP_ERR_TIMEOUT:
            return "timeout";
        case NET_HTTP_ERR_TLS:
            return "tls";
        case NET_HTTP_ERR_MALFORMED:
            return "http malformed";
        case NET_HTTP_ERR_STOPPED:
            return "stopped";
        case NET_HTTP_ERR_NO_CONN:
            return "not connected";
        case NET_HTTP_ERR_IO:
            return "i/o error";
    }
    return "i/o error";
}
