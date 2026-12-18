/*
 * web_http_core.c — pure HTTP/1.1 parser, router, auth/CSRF/lockout state,
 * response builder and the three fixed pages (login, dashboard, error) for
 * the AKN ONE Web UI (TASKS.md AKN-0037, ADR-0085). No ESP-IDF header, no
 * socket, no clock, no logging; host-tested.
 */
#include "web_http_core.h"

#include <stdio.h>
#include <string.h>

static const char k_page_style[] =
    "body{margin:0;background:#0b0f14;color:#e6edf3;font:15px/1.45 system-ui,sans-serif}"
    "main{max-width:760px;margin:0 auto;padding:20px}"
    "h1{font-size:22px;margin:0 0 4px}h2{font-size:16px;margin:0 0 10px}"
    ".warn{color:#ffd166;margin:0 0 16px;font-size:13px}"
    ".err{color:#ff6b6b;margin:8px 0}"
    ".card{background:#111820;border:1px solid #223040;border-radius:8px;padding:14px 16px;"
    "margin-top:12px}"
    "label{display:block;margin:12px 0 6px;font-size:13px;color:#9fb3c8}"
    "input[type=password]{width:100%;box-sizing:border-box;padding:10px;font-size:16px;"
    "background:#0b0f14;color:#e6edf3;border:1px solid #2b3d52;border-radius:6px}"
    "button{margin-top:12px;padding:10px 16px;font-size:15px;border:0;border-radius:6px;"
    "background:#1f6feb;color:#fff}"
    "nav{display:flex;gap:12px;align-items:center;margin:0 0 14px;font-size:14px}"
    "nav a{color:#79c0ff;text-decoration:none}"
    "nav form{margin:0}nav button{margin:0;padding:6px 10px;font-size:13px}"
    ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(180px,1fr));gap:10px}"
    ".k{font-size:12px;color:#8aa0b5;text-transform:uppercase;letter-spacing:.04em}"
    ".v{font-size:17px;word-break:break-all}"
    "table{width:100%;border-collapse:collapse;font-size:13px;margin-top:8px}"
    "th,td{text-align:left;padding:5px 6px;border-bottom:1px solid #223040;"
    "word-break:break-all}"
    "th{color:#8aa0b5;font-weight:600}"
    "a{color:#79c0ff}"
    ".note{color:#8aa0b5;font-size:12px;margin-top:16px}";

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool overflow;
} writer_t;

static void w_append(writer_t *w, const char *s, size_t n)
{
    if (w->overflow) {
        return;
    }
    if (n + 1u > w->cap - w->len) {
        w->overflow = true;
        return;
    }
    memcpy(w->buf + w->len, s, n);
    w->len += n;
    w->buf[w->len] = '\0';
}

static void w_str(writer_t *w, const char *s)
{
    w_append(w, s, strlen(s));
}

/* HTML-escape directly into the writer (same rules as web_html_escape). */
static void w_html(writer_t *w, const char *in)
{
    if (in == NULL) {
        return;
    }
    for (const unsigned char *p = (const unsigned char *)in; *p != 0u; p++) {
        switch (*p) {
            case '&':
                w_str(w, "&amp;");
                break;
            case '<':
                w_str(w, "&lt;");
                break;
            case '>':
                w_str(w, "&gt;");
                break;
            case '"':
                w_str(w, "&quot;");
                break;
            case '\'':
                w_str(w, "&#39;");
                break;
            default: {
                char ch = (char)*p;
                w_append(w, &ch, 1u);
                break;
            }
        }
    }
}

static void w_uint(writer_t *w, unsigned long v)
{
    char tmp[24];
    (void)snprintf(tmp, sizeof tmp, "%lu", v);
    w_str(w, tmp);
}

static const char *reason_phrase(int status)
{
    switch (status) {
        case 200:
            return "OK";
        case 303:
            return "See Other";
        case 400:
            return "Bad Request";
        case 401:
            return "Unauthorized";
        case 403:
            return "Forbidden";
        case 404:
            return "Not Found";
        case 405:
            return "Method Not Allowed";
        case 413:
            return "Payload Too Large";
        case 429:
            return "Too Many Requests";
        case 431:
            return "Request Header Fields Too Large";
        case 500:
            return "Internal Server Error";
        case 503:
            return "Service Unavailable";
        default:
            return "Error";
    }
}

static size_t format_header(char *out, size_t cap, int status, size_t body_len,
                            const web_response_opts_t *opts)
{
    if (out == NULL || cap == 0u) {
        return 0u;
    }
    const char *ctype = "text/html; charset=utf-8";
    if (opts != NULL && opts->content_type != NULL) {
        ctype = opts->content_type;
    }
    char tmp[192];
    writer_t w = {.buf = out, .cap = cap, .len = 0u, .overflow = false};
    out[0] = '\0';

    (void)snprintf(tmp, sizeof tmp, "HTTP/1.1 %d %s\r\n", status, reason_phrase(status));
    w_str(&w, tmp);
    w_str(&w, "Content-Type: ");
    w_str(&w, ctype);
    w_str(&w, "\r\n");
    (void)snprintf(tmp, sizeof tmp, "Content-Length: %zu\r\n", body_len);
    w_str(&w, tmp);
    w_str(&w, "Cache-Control: no-store\r\n");
    w_str(&w, "X-Content-Type-Options: nosniff\r\n");
    w_str(&w, "X-Frame-Options: DENY\r\n");
    w_str(&w, "Content-Security-Policy: " WEB_HTTP_CSP "\r\n");
    w_str(&w, "Connection: close\r\n");
    if (opts != NULL) {
        if (opts->set_cookie != NULL) {
            w_str(&w, "Set-Cookie: ");
            w_str(&w, opts->set_cookie);
            w_str(&w, "\r\n");
        }
        if (opts->location != NULL) {
            w_str(&w, "Location: ");
            w_str(&w, opts->location);
            w_str(&w, "\r\n");
        }
        if (opts->retry_after != NULL) {
            w_str(&w, "Retry-After: ");
            w_str(&w, opts->retry_after);
            w_str(&w, "\r\n");
        }
        if (opts->allow != NULL) {
            w_str(&w, "Allow: ");
            w_str(&w, opts->allow);
            w_str(&w, "\r\n");
        }
        if (opts->content_disposition != NULL) {
            w_str(&w, "Content-Disposition: ");
            w_str(&w, opts->content_disposition);
            w_str(&w, "\r\n");
        }
    }
    w_str(&w, "\r\n");
    if (w.overflow) {
        out[0] = '\0';
        return 0u;
    }
    return w.len;
}

size_t web_response_build(char *out, size_t cap, int status, const char *body, size_t body_len,
                          const web_response_opts_t *opts)
{
    if (out == NULL || cap == 0u || (body == NULL && body_len > 0u)) {
        return 0u;
    }
    char hdr[WEB_HTTP_HEADER_RESERVE];
    size_t hlen = format_header(hdr, sizeof hdr, status, body_len, opts);
    if (hlen == 0u || hlen + body_len + 1u > cap) {
        out[0] = '\0';
        return 0u;
    }
    memcpy(out, hdr, hlen);
    if (body_len > 0u) {
        memcpy(out + hlen, body, body_len);
    }
    out[hlen + body_len] = '\0';
    return hlen + body_len;
}

static void escape_append(writer_t *w, const char *in, bool json)
{
    static const char hex[] = "0123456789abcdef";
    if (in == NULL) {
        return;
    }
    for (const unsigned char *p = (const unsigned char *)in; *p != 0u; p++) {
        unsigned char c = *p;
        if (!json) {
            switch (c) {
                case '&':
                    w_str(w, "&amp;");
                    break;
                case '<':
                    w_str(w, "&lt;");
                    break;
                case '>':
                    w_str(w, "&gt;");
                    break;
                case '"':
                    w_str(w, "&quot;");
                    break;
                case '\'':
                    w_str(w, "&#39;");
                    break;
                default: {
                    char ch = (char)c;
                    w_append(w, &ch, 1u);
                    break;
                }
            }
            continue;
        }
        switch (c) {
            case '"':
                w_str(w, "\\\"");
                break;
            case '\\':
                w_str(w, "\\\\");
                break;
            case '\b':
                w_str(w, "\\b");
                break;
            case '\f':
                w_str(w, "\\f");
                break;
            case '\n':
                w_str(w, "\\n");
                break;
            case '\r':
                w_str(w, "\\r");
                break;
            case '\t':
                w_str(w, "\\t");
                break;
            default:
                if (c < 0x20u) {
                    char esc[7] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 0x0Fu], '\0'};
                    w_str(w, esc);
                } else {
                    char ch = (char)c;
                    w_append(w, &ch, 1u);
                }
                break;
        }
    }
}

static size_t escape_to(char *out, size_t cap, const char *in, bool json)
{
    if (out == NULL || cap == 0u) {
        return 0u;
    }
    writer_t w = {.buf = out, .cap = cap, .len = 0u, .overflow = false};
    out[0] = '\0';
    escape_append(&w, in != NULL ? in : "", json);
    out[w.len] = '\0';
    return w.len;
}

size_t web_html_escape(const char *in, char *out, size_t cap)
{
    return escape_to(out, cap, in, false);
}

size_t web_json_escape(const char *in, char *out, size_t cap)
{
    return escape_to(out, cap, in, true);
}

void web_token_generate(char out[WEB_HTTP_TOKEN_LEN], web_rng_fn rng, void *ctx)
{
    static const char hex[] = "0123456789abcdef";
    if (out == NULL) {
        return;
    }
    size_t o = 0u;
    for (int i = 0; i < 4; i++) {
        uint32_t v = (rng != NULL) ? rng(ctx) : 0u;
        for (int shift = 28; shift >= 0; shift -= 4) {
            out[o++] = hex[(v >> (unsigned)shift) & 0x0Fu];
        }
    }
    out[o] = '\0';
}

akn_err_t web_secret_generate(char *out, size_t cap, web_rng_fn rng, void *ctx)
{
    if (out == NULL || rng == NULL || cap < WEB_SECRET_LEN + 1u) {
        return AKN_ERR_INVALID_ARG;
    }
    for (size_t i = 0u; i < WEB_SECRET_LEN; i++) {
        uint32_t v = rng(ctx);
        out[i] = WEB_SECRET_ALPHABET[v % WEB_SECRET_ALPHABET_LEN];
    }
    out[WEB_SECRET_LEN] = '\0';
    return AKN_OK;
}

bool web_secret_valid(const char *secret)
{
    if (secret == NULL || strlen(secret) != WEB_SECRET_LEN) {
        return false;
    }
    for (size_t i = 0u; i < WEB_SECRET_LEN; i++) {
        if (strchr(WEB_SECRET_ALPHABET, secret[i]) == NULL) {
            return false;
        }
    }
    return true;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static bool decode_component(const char *src, size_t len, bool plus_is_space, char *out,
                             size_t cap)
{
    if (out == NULL || cap == 0u || (src == NULL && len > 0u)) {
        return false;
    }
    size_t o = 0u;
    for (size_t i = 0u; i < len; i++) {
        char c = src[i];
        if (c == '%') {
            if (i + 2u >= len) {
                return false;
            }
            int hi = hex_val(src[i + 1u]);
            int lo = hex_val(src[i + 2u]);
            if (hi < 0 || lo < 0) {
                return false;
            }
            c = (char)((hi << 4) | lo);
            i += 2u;
        } else if (c == '+' && plus_is_space) {
            c = ' ';
        }
        if (c == '\0') {
            return false; /* reject NUL injection in paths, queries and forms */
        }
        if (o + 1u >= cap) {
            return false;
        }
        out[o++] = c;
    }
    out[o] = '\0';
    return true;
}

static bool kv_get(const char *src, size_t len, bool plus_is_space, const char *key, char *out,
                   size_t cap)
{
    if (src == NULL || key == NULL || out == NULL || cap == 0u) {
        return false;
    }
    size_t pos = 0u;
    while (pos < len) {
        size_t amp = pos;
        while (amp < len && src[amp] != '&') {
            amp++;
        }
        size_t eq = pos;
        while (eq < amp && src[eq] != '=') {
            eq++;
        }
        char kbuf[64];
        if (decode_component(src + pos, eq - pos, plus_is_space, kbuf, sizeof kbuf) &&
            strcmp(kbuf, key) == 0) {
            size_t vlen = (eq < amp) ? (amp - eq - 1u) : 0u;
            const char *vsrc = (eq < amp) ? (src + eq + 1u) : "";
            return decode_component(vsrc, vlen, plus_is_space, out, cap);
        }
        pos = (amp < len) ? amp + 1u : amp;
    }
    return false;
}

bool web_cookie_get(const char *header, const char *name, char *out, size_t cap)
{
    if (header == NULL || name == NULL || out == NULL || cap == 0u) {
        return false;
    }
    size_t nlen = strlen(name);
    const char *p = header;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t' || *p == ';') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        const char *seg_end = strchr(p, ';');
        if (seg_end == NULL) {
            seg_end = p + strlen(p);
        }
        const char *eq = memchr(p, '=', (size_t)(seg_end - p));
        if (eq != NULL) {
            const char *name_end = eq;
            while (name_end > p && (name_end[-1] == ' ' || name_end[-1] == '\t')) {
                name_end--;
            }
            size_t this_len = (size_t)(name_end - p);
            if (this_len == nlen && memcmp(p, name, nlen) == 0) {
                const char *v = eq + 1;
                while (v < seg_end && (*v == ' ' || *v == '\t')) {
                    v++;
                }
                const char *v_end = seg_end;
                while (v_end > v && (v_end[-1] == ' ' || v_end[-1] == '\t')) {
                    v_end--;
                }
                size_t vlen = (size_t)(v_end - v);
                if (vlen + 1u > cap) {
                    return false;
                }
                memcpy(out, v, vlen);
                out[vlen] = '\0';
                return true;
            }
        }
        p = seg_end;
    }
    return false;
}

bool web_query_get(const web_request_t *req, const char *key, char *out, size_t cap)
{
    if (req == NULL) {
        return false;
    }
    return kv_get(req->query, strlen(req->query), true, key, out, cap);
}

bool web_form_get(const char *body, size_t len, const char *key, char *out, size_t cap)
{
    return kv_get(body, len, true, key, out, cap);
}

/* ---- route table ------------------------------------------------------------------------- */

typedef struct {
    web_method_t method;
    const char *path;
    web_handler_t handler;
} web_route_t;

static const web_route_t k_routes[] = {
    {WEB_METHOD_GET, "/", WEB_HANDLER_HOME},
    {WEB_METHOD_GET, "/login", WEB_HANDLER_LOGIN_GET},
    {WEB_METHOD_POST, "/login", WEB_HANDLER_LOGIN_POST},
    {WEB_METHOD_POST, "/logout", WEB_HANDLER_LOGOUT_POST},
    {WEB_METHOD_GET, "/files", WEB_HANDLER_FILES_GET},
    {WEB_METHOD_GET, "/file", WEB_HANDLER_FILE_GET},
    {WEB_METHOD_GET, "/api/status", WEB_HANDLER_STATUS_GET},
    {WEB_METHOD_GET, "/app.js", WEB_HANDLER_APP_JS},
};

web_route_status_t web_route_lookup(web_method_t method, const char *path, web_handler_t *out)
{
    if (out != NULL) {
        *out = WEB_HANDLER_COUNT;
    }
    if (path == NULL) {
        return WEB_ROUTE_NONE;
    }
    bool path_found = false;
    for (size_t i = 0u; i < sizeof k_routes / sizeof k_routes[0]; i++) {
        if (strcmp(k_routes[i].path, path) != 0) {
            continue;
        }
        path_found = true;
        if (k_routes[i].method == method) {
            if (out != NULL) {
                *out = k_routes[i].handler;
            }
            return WEB_ROUTE_OK;
        }
    }
    return path_found ? WEB_ROUTE_METHOD : WEB_ROUTE_NONE;
}

static const char *path_allow(const char *path)
{
    if (path == NULL) {
        return "GET";
    }
    if (strcmp(path, "/login") == 0) {
        return "GET, POST";
    }
    if (strcmp(path, "/logout") == 0) {
        return "POST";
    }
    return "GET";
}

const char *web_file_dir_name(web_file_dir_t dir)
{
    return (dir == WEB_FILE_DIR_LOGS) ? "logs" : "captures";
}

static bool starts_with(const char *s, const char *prefix)
{
    size_t n = strlen(prefix);
    return strncmp(s, prefix, n) == 0;
}

static bool ends_with(const char *s, const char *suffix)
{
    size_t n = strlen(s);
    size_t m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}

bool web_file_name_valid(const char *name, web_file_dir_t *dir_out)
{
    if (name == NULL) {
        return false;
    }
    size_t n = strlen(name);
    if (n == 0u || n > WEB_FILE_NAME_MAX || name[0] == '.') {
        return false;
    }
    for (size_t i = 0u; i < n; i++) {
        char c = name[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) {
            return false; /* rejects '/', backslash, spaces, unicode and control bytes */
        }
    }
    if (ends_with(name, ".tmp") || strstr(name, "..") != NULL) {
        return false;
    }
    /* captures/: portal_*.txt, wps_result_*.txt, *.22000 */
    if ((starts_with(name, "portal_") && ends_with(name, ".txt") && n > 11u) ||
        (starts_with(name, "wps_result_") && ends_with(name, ".txt") && n > 15u) ||
        (ends_with(name, ".22000") && n > 6u)) {
        if (dir_out != NULL) {
            *dir_out = WEB_FILE_DIR_CAPTURES;
        }
        return true;
    }
    /* logs/: wifi_*.txt (saved survey), uart_*.log */
    if ((starts_with(name, "wifi_") && ends_with(name, ".txt") && n > 9u) ||
        (starts_with(name, "uart_") && ends_with(name, ".log") && n > 9u)) {
        if (dir_out != NULL) {
            *dir_out = WEB_FILE_DIR_LOGS;
        }
        return true;
    }
    return false;
}

/* ---- request parser ---------------------------------------------------------------------- */

static bool ascii_ieq(const char *a, size_t alen, const char *b)
{
    size_t blen = strlen(b);
    if (alen != blen) {
        return false;
    }
    for (size_t i = 0u; i < alen; i++) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca - 'A' + 'a');
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb - 'A' + 'a');
        }
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

static bool token_char(unsigned char c)
{
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
        return true;
    }
    return c == '!' || c == '#' || c == '$' || c == '%' || c == '&' || c == '\'' || c == '*' ||
           c == '+' || c == '-' || c == '.' || c == '^' || c == '_' || c == '`' || c == '|' ||
           c == '~';
}

static web_parse_status_t parse_request_line(const char *raw, size_t line_len, web_request_t *out)
{
    const char *sp1 = memchr(raw, ' ', line_len);
    if (sp1 == NULL) {
        return WEB_PARSE_BAD;
    }
    size_t mlen = (size_t)(sp1 - raw);
    if (mlen == 0u || mlen > 8u) {
        return WEB_PARSE_BAD;
    }
    for (size_t i = 0u; i < mlen; i++) {
        if (raw[i] < 'A' || raw[i] > 'Z') {
            return WEB_PARSE_BAD;
        }
    }
    const char *rest = sp1 + 1;
    size_t rest_len = line_len - mlen - 1u;
    const char *sp2 = memchr(rest, ' ', rest_len);
    if (sp2 == NULL) {
        return WEB_PARSE_BAD;
    }
    size_t tlen = (size_t)(sp2 - rest);
    if (tlen == 0u || tlen > WEB_HTTP_TARGET_MAX) {
        return WEB_PARSE_BAD;
    }
    const char *ver = sp2 + 1;
    size_t vlen = rest_len - tlen - 1u;
    if (vlen != 8u || memcmp(ver, "HTTP/1.1", 8u) != 0) {
        return WEB_PARSE_BAD;
    }
    if (rest[0] != '/') {
        return WEB_PARSE_BAD;
    }
    for (size_t i = 0u; i < tlen; i++) {
        unsigned char c = (unsigned char)rest[i];
        if (c < 0x21u || c > 0x7Eu) {
            return WEB_PARSE_BAD;
        }
    }
    if (mlen == 3u && memcmp(raw, "GET", 3u) == 0) {
        out->method = WEB_METHOD_GET;
    } else if (mlen == 4u && memcmp(raw, "POST", 4u) == 0) {
        out->method = WEB_METHOD_POST;
    } else {
        out->method = WEB_METHOD_OTHER;
    }

    const char *q = memchr(rest, '?', tlen);
    size_t plen = (q != NULL) ? (size_t)(q - rest) : tlen;
    if (!decode_component(rest, plen, false, out->path, sizeof out->path)) {
        return WEB_PARSE_BAD;
    }
    if (q != NULL) {
        size_t qlen = tlen - plen - 1u;
        if (qlen > WEB_HTTP_QUERY_MAX) {
            return WEB_PARSE_BAD;
        }
        memcpy(out->query, q + 1, qlen);
        out->query[qlen] = '\0';
    }
    return WEB_PARSE_OK;
}

static web_parse_status_t parse_content_length(const char *v, size_t len, uint32_t *out)
{
    if (len == 0u) {
        return WEB_PARSE_BAD;
    }
    uint32_t n = 0u;
    for (size_t i = 0u; i < len; i++) {
        if (v[i] < '0' || v[i] > '9') {
            return WEB_PARSE_BAD;
        }
        uint32_t digit = (uint32_t)(v[i] - '0');
        if (n > (UINT32_MAX - digit) / 10u) {
            return WEB_PARSE_BAD;
        }
        n = n * 10u + digit;
    }
    *out = n;
    return WEB_PARSE_OK;
}

web_parse_status_t web_http_parse(const char *raw, size_t len, web_request_t *out)
{
    if (out == NULL) {
        return WEB_PARSE_BAD;
    }
    memset(out, 0, sizeof *out);
    if (raw == NULL) {
        return WEB_PARSE_BAD;
    }
    size_t scan = len < WEB_HTTP_MAX_REQUEST ? len : WEB_HTTP_MAX_REQUEST;
    const char *end = NULL;
    for (size_t i = 0u; i + 3u < scan; i++) {
        if (raw[i] == '\r' && raw[i + 1u] == '\n' && raw[i + 2u] == '\r' &&
            raw[i + 3u] == '\n') {
            end = raw + i;
            break;
        }
    }
    if (end == NULL) {
        return (len >= WEB_HTTP_MAX_REQUEST) ? WEB_PARSE_HEADER_TOO_LARGE
                                             : WEB_PARSE_INCOMPLETE;
    }
    size_t head_end = (size_t)(end - raw) + 4u;
    if (len > WEB_HTTP_MAX_REQUEST) {
        return WEB_PARSE_BODY_TOO_LARGE;
    }

    /* Request line. */
    const char *crlf = NULL;
    for (size_t i = 0u; i + 1u < head_end; i++) {
        if (raw[i] == '\r' && raw[i + 1u] == '\n') {
            crlf = raw + i;
            break;
        }
    }
    if (crlf == NULL) {
        return WEB_PARSE_BAD;
    }
    web_parse_status_t st = parse_request_line(raw, (size_t)(crlf - raw), out);
    if (st != WEB_PARSE_OK) {
        return st;
    }

    size_t pos = (size_t)(crlf - raw) + 2u;
    size_t header_count = 0u;
    bool has_cl = false;
    uint32_t cl = 0u;
    while (pos < head_end - 2u) {
        const char *line = raw + pos;
        size_t remain = head_end - 2u - pos;
        const char *eol = NULL;
        for (size_t i = 0u; i + 1u < remain; i++) {
            if (line[i] == '\r' && line[i + 1u] == '\n') {
                eol = line + i;
                break;
            }
        }
        if (eol == NULL) {
            return WEB_PARSE_BAD;
        }
        size_t line_len = (size_t)(eol - line);
        if (line_len == 0u) {
            return WEB_PARSE_BAD;
        }
        header_count++;
        if (header_count > WEB_HTTP_MAX_HEADERS) {
            return WEB_PARSE_TOO_MANY_HEADERS;
        }
        const char *colon = memchr(line, ':', line_len);
        if (colon == NULL || colon == line) {
            return WEB_PARSE_BAD;
        }
        size_t nlen = (size_t)(colon - line);
        if (nlen > 63u) {
            return WEB_PARSE_BAD;
        }
        for (size_t i = 0u; i < nlen; i++) {
            if (!token_char((unsigned char)line[i])) {
                return WEB_PARSE_BAD;
            }
        }
        const char *val = colon + 1;
        const char *val_end = line + line_len;
        while (val < val_end && (*val == ' ' || *val == '\t')) {
            val++;
        }
        while (val_end > val && (val_end[-1] == ' ' || val_end[-1] == '\t')) {
            val_end--;
        }
        size_t vlen = (size_t)(val_end - val);

        if (ascii_ieq(line, nlen, "content-length")) {
            uint32_t parsed = 0u;
            if (parse_content_length(val, vlen, &parsed) != WEB_PARSE_OK) {
                return WEB_PARSE_BAD;
            }
            if (has_cl && parsed != cl) {
                return WEB_PARSE_BAD;
            }
            has_cl = true;
            cl = parsed;
        } else if (ascii_ieq(line, nlen, "transfer-encoding")) {
            return WEB_PARSE_BAD; /* chunked/other encodings are not supported */
        } else if (ascii_ieq(line, nlen, "cookie")) {
            if (vlen > WEB_HTTP_COOKIE_MAX) {
                return WEB_PARSE_BAD;
            }
            memcpy(out->cookie, val, vlen);
            out->cookie[vlen] = '\0';
            out->has_cookie = true;
        }
        pos += line_len + 2u;
    }

    if (cl > WEB_HTTP_MAX_BODY) {
        return WEB_PARSE_BODY_TOO_LARGE;
    }
    if (head_end + (size_t)cl > WEB_HTTP_MAX_REQUEST) {
        return WEB_PARSE_BODY_TOO_LARGE;
    }
    if (len < head_end + (size_t)cl) {
        return WEB_PARSE_INCOMPLETE;
    }
    out->content_length = cl;
    out->body = raw + head_end;
    out->body_len = (size_t)cl;
    return WEB_PARSE_OK;
}

/* ---- pages and auth ---------------------------------------------------------------------- */

static void page_head(writer_t *w, const char *title, bool live)
{
    w_str(w, "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">"
             "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
             "<title>");
    w_str(w, title);
    w_str(w, "</title><style>");
    w_str(w, k_page_style);
    w_str(w, "</style>");
    if (live) {
        w_str(w, "<script src=\"/app.js\" defer></script>"
                 "<noscript><meta http-equiv=\"refresh\" content=\"5\"></noscript>");
    }
    w_str(w, "</head><body><main>");
}

static void page_foot(writer_t *w)
{
    w_str(w, "</main></body></html>");
}

static void render_error_page(writer_t *w, int status, const char *text)
{
    page_head(w, "AKN ONE - Error", false);
    w_str(w, "<h1>AKN ONE</h1><p class=\"warn\">" WEB_HTTP_WARNING_TEXT "</p>"
             "<section class=\"card\"><p>");
    w_uint(w, (unsigned long)status);
    w_str(w, " ");
    w_str(w, reason_phrase(status));
    w_str(w, "</p><p class=\"note\">");
    w_html(w, text);
    w_str(w, "</p></section>");
    page_foot(w);
}

static void render_login_page(writer_t *w, const char *csrf, const char *error)
{
    char maxlen[16];
    (void)snprintf(maxlen, sizeof maxlen, "%u", (unsigned)WEB_HTTP_PASSWORD_MAX);
    page_head(w, "AKN ONE - Sign in", false);
    w_str(w, "<h1>AKN ONE</h1><p class=\"warn\">" WEB_HTTP_WARNING_TEXT "</p>"
             "<section class=\"card\"><form method=\"post\" action=\"/login\">"
             "<input type=\"hidden\" name=\"_csrf\" value=\"");
    w_html(w, csrf);
    w_str(w, "\"><label for=\"pw\">Password</label>"
             "<input id=\"pw\" type=\"password\" name=\"password\" maxlength=\"");
    w_str(w, maxlen);
    w_str(w, "\" autocomplete=\"current-password\" required>"
             "<button type=\"submit\">Sign in</button></form>");
    if (error != NULL) {
        w_str(w, "<p class=\"err\">");
        w_html(w, error);
        w_str(w, "</p>");
    }
    w_str(w, "<p class=\"note\">Local lab access only. The password is the device's "
             "WPA2-PSK passphrase shown on its screen.</p></section>");
    page_foot(w);
}

static void format_uptime(uint32_t s, char *out, size_t cap)
{
    uint32_t h = s / 3600u;
    uint32_t m = (s % 3600u) / 60u;
    uint32_t sec = s % 60u;
    if (h > 0u) {
        (void)snprintf(out, cap, "%uh %um %us", (unsigned)h, (unsigned)m, (unsigned)sec);
    } else if (m > 0u) {
        (void)snprintf(out, cap, "%um %us", (unsigned)m, (unsigned)sec);
    } else {
        (void)snprintf(out, cap, "%us", (unsigned)sec);
    }
}

static void card_w(writer_t *w, const char *key, const char *value, const char *id)
{
    w_str(w, "<div class=\"card\"><div class=\"k\">");
    w_html(w, key);
    w_str(w, "</div><div class=\"v\"");
    if (id != NULL) {
        w_str(w, " id=\"");
        w_str(w, id);
        w_str(w, "\"");
    }
    w_str(w, ">");
    w_html(w, value);
    w_str(w, "</div></div>");
}

static void page_nav(writer_t *w, const char *csrf)
{
    w_str(w, "<nav><a href=\"/\">Status</a><a href=\"/files\">Files</a>"
             "<form method=\"post\" action=\"/logout\">"
             "<input type=\"hidden\" name=\"_csrf\" value=\"");
    w_html(w, csrf != NULL ? csrf : "");
    w_str(w, "\"><button type=\"submit\">Sign out</button></form></nav>");
}

static void survey_section(writer_t *w, const web_survey_t *sv)
{
    w_str(w, "<section class=\"card\"><h2>Last survey</h2>");
    if (sv == NULL || !sv->available || sv->count == 0u) {
        w_str(w, "<p>No survey data — run WiFi: Survey on the device.</p>"
                 "<p class=\"note\">The Web UI is read-only and owns the Wi-Fi radio while "
                 "open, so it cannot start a scan. Save a survey from WiFi: Survey to logs/ "
                 "on the card and reload this page.</p>");
    } else {
        w_str(w, "<p class=\"note\">Saved: ");
        w_html(w, sv->source);
        w_str(w, " — observations from the device survey; this page does not scan.</p>"
                 "<table><tr><th>SSID</th><th>BSSID</th><th>Ch</th><th>RSSI</th>"
                 "<th>Security</th><th>WPS</th><th>PMF</th></tr>");
        uint16_t count = sv->count > WEB_SURVEY_MAX_APS ? WEB_SURVEY_MAX_APS : sv->count;
        for (uint16_t i = 0u; i < count; i++) {
            const web_survey_ap_t *a = &sv->aps[i];
            char tmp[32];
            w_str(w, "<tr><td>");
            w_html(w, (a->hidden || a->ssid[0] == '\0') ? "(hidden)" : a->ssid);
            w_str(w, "</td><td>");
            w_html(w, a->bssid);
            w_str(w, "</td><td>");
            (void)snprintf(tmp, sizeof tmp, "%u", (unsigned)a->channel);
            w_str(w, tmp);
            w_str(w, "</td><td>");
            (void)snprintf(tmp, sizeof tmp, "%d dBm", (int)a->rssi);
            w_str(w, tmp);
            w_str(w, "</td><td>");
            w_html(w, a->security[0] != '\0' ? a->security : "unknown");
            w_str(w, "</td><td>");
            w_html(w, a->wps[0] != '\0' ? a->wps : "n/a");
            w_str(w, "</td><td>");
            w_html(w, a->pmf[0] != '\0' ? a->pmf : "n/a");
            w_str(w, "</td></tr>");
        }
        w_str(w, "</table>");
    }
    w_str(w, "</section>");
}

static void render_home_page(writer_t *w, const web_http_ctx_t *ctx, uint64_t now_ms,
                             const web_status_t *status)
{
    web_status_t st;
    if (status != NULL) {
        st = *status;
    } else {
        memset(&st, 0, sizeof st);
    }
    const char *dash = "—";
    char uptime[32];
    char heap[32];
    char clients[24];
    char last[64] = "none";
    char storage[128];
    format_uptime(st.uptime_s, uptime, sizeof uptime);
    (void)snprintf(heap, sizeof heap, "%u B", (unsigned)st.heap_free);
    (void)snprintf(clients, sizeof clients, "%u", (unsigned)st.clients);
    if (ctx->requests > 0u && ctx->last_status != 0u) {
        unsigned long age_s =
            now_ms >= ctx->last_request_ms
                ? (unsigned long)((now_ms - ctx->last_request_ms) / 1000u)
                : 0ul;
        (void)snprintf(last, sizeof last, "%u (%lus ago)", (unsigned)ctx->last_status, age_s);
    }

    page_head(w, "AKN ONE - Status", true);
    w_str(w, "<h1>AKN ONE</h1><p class=\"warn\">" WEB_HTTP_WARNING_TEXT "</p>");
    page_nav(w, ctx->session_csrf);
    w_str(w, "<div class=\"grid\">");
    card_w(w, "Firmware", st.fw_version[0] != '\0' ? st.fw_version : dash, NULL);
    card_w(w, "Commit", st.fw_commit[0] != '\0' ? st.fw_commit : dash, NULL);
    card_w(w, "Uptime", uptime, "v-uptime");
    card_w(w, "Free heap", heap, "v-heap");
    card_w(w, "Board", st.board[0] != '\0' ? st.board : dash, NULL);
    card_w(w, "Clients", clients, "v-clients");
    card_w(w, "Node", st.node_status[0] != '\0' ? st.node_status : dash, NULL);
    card_w(w, "Last request", last, "v-last");
    if (st.storage_state[0] != '\0') {
        if (st.storage_mounted) {
            (void)snprintf(storage, sizeof storage, "%s — %u KB free of %u KB",
                           st.storage_state, (unsigned)st.storage_free_kb,
                           (unsigned)st.storage_total_kb);
        } else {
            (void)snprintf(storage, sizeof storage, "%s", st.storage_state);
        }
        card_w(w, "Storage", storage, NULL);
    }
    w_str(w, "</div>");
    w_str(w, "<p class=\"note\">Helper-node status is not reported while the Web UI owns the "
             "Wi-Fi radio (use the Node: Link app after closing the Web UI).</p>");

    if (st.diag_valid) {
        char cpu[24];
        char hmin[32];
        char tasks[24];
        char fps[24];
        (void)snprintf(cpu, sizeof cpu, "%u%%", (unsigned)st.cpu_load_pct);
        (void)snprintf(hmin, sizeof hmin, "%u B", (unsigned)st.heap_min);
        (void)snprintf(tasks, sizeof tasks, "%u", (unsigned)st.task_count);
        (void)snprintf(fps, sizeof fps, "%u.%u", (unsigned)(st.fps_x10 / 10u),
                       (unsigned)(st.fps_x10 % 10u));
        w_str(w, "<section class=\"card\"><h2>System</h2><div class=\"grid\">");
        card_w(w, "CPU load", cpu, NULL);
        card_w(w, "Heap min", hmin, NULL);
        card_w(w, "Tasks", tasks, NULL);
        card_w(w, "FPS", fps, NULL);
        w_str(w, "</div></section>");
    }

    survey_section(w, &ctx->survey);

    w_str(w, "<p class=\"note\">Read-only Web UI: no Wi-Fi transmit actions (scan, deauth, "
             "beacon, evil twin) can be started from the browser. Single radio: Web UI owns "
             "the Wi-Fi radio while open; Wi-Fi attack/STA apps cannot run at the same "
             "time.</p>");
    page_foot(w);
}

static void render_files_page(writer_t *w, const web_http_ctx_t *ctx,
                              const web_status_t *status, const char *csrf, bool list_unavailable)
{
    page_head(w, "AKN ONE - Files", false);
    w_str(w, "<h1>AKN ONE</h1><p class=\"warn\">" WEB_HTTP_WARNING_TEXT "</p>");
    page_nav(w, csrf);
    w_str(w, "<section class=\"card\"><h2>Records</h2>");
    if (status != NULL && status->storage_state[0] != '\0') {
        w_str(w, "<p class=\"note\">Storage: ");
        w_html(w, status->storage_state);
        if (status->storage_mounted) {
            char sp[64];
            (void)snprintf(sp, sizeof sp, " — %u KB free of %u KB",
                           (unsigned)status->storage_free_kb,
                           (unsigned)status->storage_total_kb);
            w_str(w, sp);
        }
        w_str(w, "</p>");
    }
    if (list_unavailable && ctx->file_count == 0u) {
        w_str(w, "<p>Storage unavailable — no mounted volume. Insert a card or check the "
                 "storage state.</p>");
    } else if (ctx->file_count == 0u) {
        w_str(w, "<p>No saved capture or log files.</p>");
    } else {
        w_str(w, "<table><tr><th>Directory</th><th>Name</th><th>Size</th></tr>");
        for (uint16_t i = 0u; i < ctx->file_count; i++) {
            const web_file_entry_t *e = &ctx->files[i];
            char size[48];
            if (e->size > WEB_HTTP_FILE_MAX) {
                (void)snprintf(size, sizeof size, "%u B (over 256 KB limit)",
                               (unsigned)e->size);
            } else {
                (void)snprintf(size, sizeof size, "%u B", (unsigned)e->size);
            }
            w_str(w, "<tr><td>");
            w_html(w, web_file_dir_name(e->dir));
            w_str(w, "</td><td><a href=\"/file?name=");
            w_html(w, e->name);
            w_str(w, "\">");
            w_html(w, e->name);
            w_str(w, "</a></td><td>");
            w_str(w, size);
            w_str(w, "</td></tr>");
        }
        w_str(w, "</table>");
    }
    w_str(w, "<p class=\"note\">Read-only: only whitelisted records are listed and "
             "downloadable (captures/: portal_*.txt, *.22000, wps_result_*.txt; logs/: "
             "wifi_*.txt, uart_*.log). Names are validated and never contain paths; "
             "downloads are sent as attachments (application/octet-stream, max 256 KB).</p>"
             "</section>");
    page_foot(w);
}

static const char k_app_js[] =
    "(function(){"
    "var f=window.fetch,d=document;"
    "if(!f)return;"
    "function t(i,v){var e=d.getElementById(i);if(e&&v!=null)e.textContent=String(v);}"
    "function up(s){var h=Math.floor(s/3600),m=Math.floor((s%3600)/60),x=s%60;"
    "return h>0?h+\"h \"+m+\"m \"+x+\"s\":(m>0?m+\"m \"+x+\"s\":x+\"s\");}"
    "function lr(r){if(!r)return\"none\";return r.status+\" (\"+r.age_s+\"s ago)\";}"
    "function tick(){f(\"/api/status\",{credentials:\"same-origin\","
    "headers:{Accept:\"application/json\"}})"
    ".then(function(r){if(!r.ok)throw 0;return r.json();})"
    ".then(function(s){t(\"v-uptime\",up(s.uptime_s));t(\"v-heap\",s.heap_free+\" B\");"
    "t(\"v-clients\",s.clients);t(\"v-last\",lr(s.last_request));})"
    ".catch(function(){});}"
    "setInterval(tick,4000);"
    "})();";

static bool ct_eq(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    size_t la = strlen(a);
    size_t lb = strlen(b);
    if (la != lb) {
        return false;
    }
    unsigned char diff = 0u;
    for (size_t i = 0u; i < la; i++) {
        diff |= (unsigned char)((unsigned char)a[i] ^ (unsigned char)b[i]);
    }
    return diff == 0u;
}

static bool logged_in(const web_http_ctx_t *ctx, const web_request_t *req, char *token,
                      size_t cap)
{
    if (ctx->session_token[0] == '\0' || !req->has_cookie) {
        return false;
    }
    if (!web_cookie_get(req->cookie, "aknweb", token, cap)) {
        return false;
    }
    return ct_eq(token, ctx->session_token);
}

static size_t emit(web_http_ctx_t *ctx, uint64_t now_ms, int status, const char *body,
                   size_t body_len, const web_response_opts_t *opts, char *out, size_t out_cap)
{
    ctx->requests++;
    ctx->last_status = (uint16_t)status;
    ctx->last_request_ms = now_ms;
    if (status >= 400) {
        ctx->rejects++;
    }
    return web_response_build(out, out_cap, status, body, body_len, opts);
}

static bool page_begin(char *out, size_t cap, writer_t *w)
{
    if (out == NULL || cap <= WEB_HTTP_HEADER_RESERVE + 1u) {
        return false;
    }
    *w = (writer_t){.buf = out + WEB_HTTP_HEADER_RESERVE,
                    .cap = cap - WEB_HTTP_HEADER_RESERVE,
                    .len = 0u,
                    .overflow = false};
    out[WEB_HTTP_HEADER_RESERVE] = '\0';
    return true;
}

/* The rendered body lives at out + WEB_HTTP_HEADER_RESERVE; prepend the header and
 * move the body down to its final place. */
static size_t emit_page(web_http_ctx_t *ctx, uint64_t now_ms, int status, size_t body_len,
                        const web_response_opts_t *opts, char *out, size_t out_cap)
{
    char hdr[WEB_HTTP_HEADER_RESERVE];
    size_t hlen = format_header(hdr, sizeof hdr, status, body_len, opts);
    if (hlen == 0u || hlen + body_len + 1u > out_cap) {
        return 0u;
    }
    ctx->requests++;
    ctx->last_status = (uint16_t)status;
    ctx->last_request_ms = now_ms;
    if (status >= 400) {
        ctx->rejects++;
    }
    if (hlen != WEB_HTTP_HEADER_RESERVE) {
        memmove(out + hlen, out + WEB_HTTP_HEADER_RESERVE, body_len);
    }
    memcpy(out, hdr, hlen);
    out[hlen + body_len] = '\0';
    return hlen + body_len;
}

static size_t emit_error(web_http_ctx_t *ctx, uint64_t now_ms, int status, const char *text,
                         const web_response_opts_t *opts, char *out, size_t cap)
{
    writer_t w;
    if (!page_begin(out, cap, &w)) {
        return 0u;
    }
    render_error_page(&w, status, text);
    if (w.overflow) {
        return 0u;
    }
    return emit_page(ctx, now_ms, status, w.len, opts, out, cap);
}

static size_t parse_error_response(web_http_ctx_t *ctx, uint64_t now_ms, web_parse_status_t ps,
                                   char *out, size_t cap)
{
    int status = 400;
    const char *text = "Malformed request.";
    switch (ps) {
        case WEB_PARSE_HEADER_TOO_LARGE:
            status = 431;
            text = "Request header block is larger than 8 KB.";
            break;
        case WEB_PARSE_TOO_MANY_HEADERS:
            status = 431;
            text = "Too many request headers.";
            break;
        case WEB_PARSE_BODY_TOO_LARGE:
            status = 413;
            text = "Request body or request size is too large.";
            break;
        case WEB_PARSE_BAD:
        case WEB_PARSE_INCOMPLETE:
        case WEB_PARSE_OK:
        default:
            break;
    }
    web_response_opts_t o = {0};
    return emit_error(ctx, now_ms, status, text, &o, out, cap);
}

static size_t login_response(web_http_ctx_t *ctx, uint64_t now_ms, const char *error, int status,
                             const char *retry_after, char *out, size_t cap)
{
    char cookies[192];
    (void)snprintf(cookies, sizeof cookies,
                   "akncsrf=%s; Path=/; HttpOnly; SameSite=Strict", ctx->anon_csrf);
    writer_t w;
    if (!page_begin(out, cap, &w)) {
        return 0u;
    }
    render_login_page(&w, ctx->anon_csrf, error);
    if (w.overflow) {
        return 0u;
    }
    web_response_opts_t o = {0};
    o.set_cookie = cookies;
    o.retry_after = retry_after;
    return emit_page(ctx, now_ms, status, w.len, &o, out, cap);
}

static void record_failure(web_http_ctx_t *ctx, uint64_t now_ms)
{
    if (ctx->fails < WEB_AUTH_MAX_FAILS) {
        ctx->fails++;
    }
    if (ctx->fails >= WEB_AUTH_MAX_FAILS) {
        ctx->locked = true;
        ctx->lock_until_ms = now_ms + WEB_AUTH_LOCKOUT_MS;
    }
}

static bool collect_visit(web_file_dir_t dir, const char *name, uint32_t size, void *vctx)
{
    web_http_ctx_t *ctx = vctx;
    web_file_dir_t want;
    if (!web_file_name_valid(name, &want) || want != dir) {
        return true;
    }
    if (ctx->file_count >= WEB_HTTP_FILES_MAX) {
        return false;
    }
    web_file_entry_t *e = &ctx->files[ctx->file_count++];
    e->dir = dir;
    e->size = size;
    (void)snprintf(e->name, sizeof e->name, "%s", name);
    return true;
}

static void sort_files(web_http_ctx_t *ctx)
{
    for (uint16_t i = 1u; i < ctx->file_count; i++) {
        web_file_entry_t key = ctx->files[i];
        uint16_t j = i;
        while (j > 0u) {
            const web_file_entry_t *prev = &ctx->files[j - 1u];
            bool after = (prev->dir > key.dir) ||
                         (prev->dir == key.dir && strcmp(prev->name, key.name) < 0);
            if (!after) {
                break;
            }
            ctx->files[j] = *prev;
            j--;
        }
        ctx->files[j] = key;
    }
}

static size_t handle_file_get(web_http_ctx_t *ctx, uint64_t now_ms, const web_request_t *req,
                              char *out, size_t out_cap)
{
    if (ctx->services == NULL || ctx->services->read == NULL) {
        return emit_error(ctx, now_ms, 503, "Storage is not available.", NULL, out, out_cap);
    }
    char name[64];
    web_file_dir_t dir = WEB_FILE_DIR_CAPTURES;
    if (!web_query_get(req, "name", name, sizeof name) || !web_file_name_valid(name, &dir)) {
        return emit_error(ctx, now_ms, 404, "Not found.", NULL, out, out_cap);
    }
    if (out_cap <= WEB_HTTP_HEADER_RESERVE + 1u) {
        return 0u;
    }
    size_t body_cap = out_cap - WEB_HTTP_HEADER_RESERVE - 1u;
    if (body_cap > WEB_HTTP_FILE_MAX + 1u) {
        body_cap = WEB_HTTP_FILE_MAX + 1u;
    }
    size_t flen = 0u;
    web_store_status_t rs = ctx->services->read(ctx->services->ctx, dir, name,
                                                out + WEB_HTTP_HEADER_RESERVE, body_cap, &flen);
    if (rs == WEB_STORE_OK && flen > WEB_HTTP_FILE_MAX) {
        rs = WEB_STORE_TOO_LARGE;
    }
    if (rs == WEB_STORE_TOO_LARGE) {
        return emit_error(ctx, now_ms, 413, "File is larger than the 256 KB download limit.",
                          NULL, out, out_cap);
    }
    if (rs == WEB_STORE_NOT_FOUND) {
        return emit_error(ctx, now_ms, 404, "File not found.", NULL, out, out_cap);
    }
    if (rs == WEB_STORE_UNAVAILABLE) {
        return emit_error(ctx, now_ms, 503, "Storage is not available.", NULL, out, out_cap);
    }
    if (rs != WEB_STORE_OK) {
        return emit_error(ctx, now_ms, 500, "Could not read the file.", NULL, out, out_cap);
    }
    char cd[128];
    (void)snprintf(cd, sizeof cd, "attachment; filename=\"%s\"", name);
    web_response_opts_t o = {0};
    o.content_type = "application/octet-stream";
    o.content_disposition = cd;
    return emit_page(ctx, now_ms, 200, flen, &o, out, out_cap);
}

static size_t handle_status_get(web_http_ctx_t *ctx, uint64_t now_ms, const web_request_t *req,
                                const web_status_t *status, char *out, size_t out_cap)
{
    char token[WEB_HTTP_TOKEN_LEN];
    if (!logged_in(ctx, req, token, sizeof token)) {
        web_response_opts_t o = {0};
        o.content_type = "application/json";
        const char *body = "{\"error\":\"unauthorized\"}";
        return emit(ctx, now_ms, 401, body, strlen(body), &o, out, out_cap);
    }
    web_status_t st;
    if (status != NULL) {
        st = *status;
    } else {
        memset(&st, 0, sizeof st);
    }
    char last[96];
    if (ctx->requests > 0u && ctx->last_status != 0u) {
        unsigned long age_s =
            now_ms >= ctx->last_request_ms
                ? (unsigned long)((now_ms - ctx->last_request_ms) / 1000u)
                : 0ul;
        (void)snprintf(last, sizeof last, "{\"status\":%u,\"age_s\":%lu}",
                       (unsigned)ctx->last_status, age_s);
    } else {
        (void)snprintf(last, sizeof last, "null");
    }
    char json[320];
    (void)snprintf(json, sizeof json,
                   "{\"uptime_s\":%u,\"heap_free\":%u,\"clients\":%u,\"requests\":%u,"
                   "\"rejects\":%u,\"last_request\":%s}",
                   (unsigned)st.uptime_s, (unsigned)st.heap_free, (unsigned)st.clients,
                   (unsigned)ctx->requests, (unsigned)ctx->rejects, last);
    web_response_opts_t o = {0};
    o.content_type = "application/json";
    return emit(ctx, now_ms, 200, json, strlen(json), &o, out, out_cap);
}

size_t web_http_handle(web_http_ctx_t *ctx, uint64_t now_ms, const char *raw, size_t raw_len,
                       const web_status_t *status, char *out, size_t out_cap)
{
    if (ctx == NULL || raw == NULL || out == NULL || out_cap == 0u) {
        return 0u;
    }
    web_request_t req;
    web_parse_status_t ps = web_http_parse(raw, raw_len, &req);
    if (ps != WEB_PARSE_OK) {
        return parse_error_response(ctx, now_ms, ps, out, out_cap);
    }

    web_handler_t handler = WEB_HANDLER_COUNT;
    web_route_status_t rs = web_route_lookup(req.method, req.path, &handler);
    web_response_opts_t none = {0};
    if (rs != WEB_ROUTE_OK) {
        int code = (rs == WEB_ROUTE_METHOD) ? 405 : 404;
        const char *text =
            (rs == WEB_ROUTE_METHOD) ? "Method not allowed for this path." : "Not found.";
        web_response_opts_t o = {0};
        if (code == 405) {
            o.allow = path_allow(req.path);
        }
        return emit_error(ctx, now_ms, code, text, &o, out, out_cap);
    }

    switch (handler) {
        case WEB_HANDLER_HOME: {
            char token[WEB_HTTP_TOKEN_LEN];
            if (!logged_in(ctx, &req, token, sizeof token)) {
                web_response_opts_t o = {0};
                o.location = "/login";
                return emit(ctx, now_ms, 303, "", 0u, &o, out, out_cap);
            }
            if (ctx->services != NULL && ctx->services->survey != NULL) {
                memset(&ctx->survey, 0, sizeof ctx->survey);
                ctx->services->survey(ctx->services->ctx, &ctx->survey);
            }
            writer_t w;
            if (!page_begin(out, out_cap, &w)) {
                return 0u;
            }
            render_home_page(&w, ctx, now_ms, status);
            if (w.overflow) {
                return 0u;
            }
            return emit_page(ctx, now_ms, 200, w.len, &none, out, out_cap);
        }
        case WEB_HANDLER_LOGIN_GET: {
            if (ctx->anon_csrf[0] == '\0') {
                web_token_generate(ctx->anon_csrf, ctx->rng, ctx->rng_ctx);
            }
            char token[WEB_HTTP_TOKEN_LEN];
            if (logged_in(ctx, &req, token, sizeof token)) {
                web_response_opts_t o = {0};
                o.location = "/";
                return emit(ctx, now_ms, 303, "", 0u, &o, out, out_cap);
            }
            return login_response(ctx, now_ms, NULL, 200, NULL, out, out_cap);
        }
        case WEB_HANDLER_LOGIN_POST: {
            if (ctx->locked) {
                if (now_ms < ctx->lock_until_ms) {
                    uint64_t rem_ms = ctx->lock_until_ms - now_ms;
                    uint64_t secs = (rem_ms + 999u) / 1000u;
                    char retry[16];
                    (void)snprintf(retry, sizeof retry, "%lu", (unsigned long)secs);
                    return login_response(ctx, now_ms, "Too many attempts. Try again later.",
                                          429, retry, out, out_cap);
                }
                ctx->locked = false;
                ctx->fails = 0u;
                ctx->lock_until_ms = 0u;
            }
            char cookie_csrf[WEB_HTTP_TOKEN_LEN];
            char form_csrf[WEB_HTTP_TOKEN_LEN];
            bool cookie_ok = req.has_cookie &&
                             web_cookie_get(req.cookie, "akncsrf", cookie_csrf,
                                            sizeof cookie_csrf) &&
                             ctx->anon_csrf[0] != '\0' && ct_eq(cookie_csrf, ctx->anon_csrf);
            bool form_ok = web_form_get(req.body, req.body_len, "_csrf", form_csrf,
                                        sizeof form_csrf) &&
                           ctx->anon_csrf[0] != '\0' && ct_eq(form_csrf, ctx->anon_csrf);
            if (!cookie_ok || !form_ok) {
                return emit_error(ctx, now_ms, 403, "Bad or missing request token.", &none, out,
                                  out_cap);
            }
            char pw[128];
            bool ok = web_form_get(req.body, req.body_len, "password", pw, sizeof pw) &&
                      ct_eq(pw, ctx->password);
            if (!ok) {
                record_failure(ctx, now_ms);
                if (ctx->locked) {
                    char retry[16];
                    (void)snprintf(retry, sizeof retry, "%u",
                                   (unsigned)WEB_AUTH_LOCKOUT_MS / 1000u);
                    return login_response(ctx, now_ms, "Too many attempts. Try again later.",
                                          429, retry, out, out_cap);
                }
                return login_response(ctx, now_ms, "Invalid password.", 401, NULL, out,
                                      out_cap);
            }
            ctx->fails = 0u;
            ctx->locked = false;
            ctx->lock_until_ms = 0u;
            web_token_generate(ctx->session_token, ctx->rng, ctx->rng_ctx);
            web_token_generate(ctx->session_csrf, ctx->rng, ctx->rng_ctx);
            ctx->anon_csrf[0] = '\0'; /* one pre-login token per form */
            char cookies[128];
            (void)snprintf(cookies, sizeof cookies,
                           "aknweb=%s; Path=/; HttpOnly; SameSite=Strict", ctx->session_token);
            web_response_opts_t o = {0};
            o.set_cookie = cookies;
            o.location = "/";
            return emit(ctx, now_ms, 303, "", 0u, &o, out, out_cap);
        }
        case WEB_HANDLER_LOGOUT_POST: {
            char token[WEB_HTTP_TOKEN_LEN];
            if (!logged_in(ctx, &req, token, sizeof token)) {
                web_response_opts_t o = {0};
                o.location = "/login";
                return emit(ctx, now_ms, 303, "", 0u, &o, out, out_cap);
            }
            char form_csrf[WEB_HTTP_TOKEN_LEN];
            if (!web_form_get(req.body, req.body_len, "_csrf", form_csrf, sizeof form_csrf) ||
                ctx->session_csrf[0] == '\0' || !ct_eq(form_csrf, ctx->session_csrf)) {
                return emit_error(ctx, now_ms, 403, "Bad or missing request token.", &none, out,
                                  out_cap);
            }
            memset(ctx->session_token, 0, sizeof ctx->session_token);
            memset(ctx->session_csrf, 0, sizeof ctx->session_csrf);
            char cookies[96];
            (void)snprintf(cookies, sizeof cookies,
                           "aknweb=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
            web_response_opts_t o = {0};
            o.set_cookie = cookies;
            o.location = "/login";
            return emit(ctx, now_ms, 303, "", 0u, &o, out, out_cap);
        }
        case WEB_HANDLER_FILES_GET: {
            char token[WEB_HTTP_TOKEN_LEN];
            if (!logged_in(ctx, &req, token, sizeof token)) {
                web_response_opts_t o = {0};
                o.location = "/login";
                return emit(ctx, now_ms, 303, "", 0u, &o, out, out_cap);
            }
            ctx->file_count = 0u;
            bool unavailable = true;
            if (ctx->services != NULL && ctx->services->list != NULL) {
                unavailable = false;
                for (int d = 0; d < 2; d++) {
                    web_store_status_t lr = ctx->services->list(
                        ctx->services->ctx, (web_file_dir_t)d, collect_visit, ctx);
                    if (lr != WEB_STORE_OK) {
                        unavailable = true;
                    }
                }
            }
            sort_files(ctx);
            writer_t w;
            if (!page_begin(out, out_cap, &w)) {
                return 0u;
            }
            render_files_page(&w, ctx, status, ctx->session_csrf, unavailable);
            if (w.overflow) {
                return 0u;
            }
            return emit_page(ctx, now_ms, 200, w.len, &none, out, out_cap);
        }
        case WEB_HANDLER_FILE_GET: {
            char token[WEB_HTTP_TOKEN_LEN];
            if (!logged_in(ctx, &req, token, sizeof token)) {
                web_response_opts_t o = {0};
                o.location = "/login";
                return emit(ctx, now_ms, 303, "", 0u, &o, out, out_cap);
            }
            return handle_file_get(ctx, now_ms, &req, out, out_cap);
        }
        case WEB_HANDLER_STATUS_GET:
            return handle_status_get(ctx, now_ms, &req, status, out, out_cap);
        case WEB_HANDLER_APP_JS: {
            web_response_opts_t o = {0};
            o.content_type = "application/javascript; charset=utf-8";
            return emit(ctx, now_ms, 200, k_app_js, sizeof k_app_js - 1u, &o, out, out_cap);
        }
        case WEB_HANDLER_COUNT:
        default:
            break;
    }
    return emit_error(ctx, now_ms, 500, "Internal error.", &none, out, out_cap);
}

void web_http_set_services(web_http_ctx_t *ctx, const web_http_services_t *services)
{
    if (ctx != NULL) {
        ctx->services = services;
    }
}

akn_err_t web_http_init(web_http_ctx_t *ctx, const char *password, web_rng_fn rng, void *rng_ctx)
{
    if (ctx == NULL || password == NULL || rng == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t plen = strlen(password);
    if (plen == 0u || plen > WEB_HTTP_PASSWORD_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(ctx, 0, sizeof *ctx);
    memcpy(ctx->password, password, plen + 1u);
    ctx->rng = rng;
    ctx->rng_ctx = rng_ctx;
    web_token_generate(ctx->anon_csrf, rng, rng_ctx);
    return AKN_OK;
}
