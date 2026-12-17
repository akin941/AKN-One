/*
 * portal_core.c — pure captive-portal templates, form parsing and capture
 * line formatting (TASKS.md AKN-0008, ADR-0059).
 */
#include "portal_core.h"

#include <stdio.h>
#include <string.h>

/* Two short, mobile-first templates with a POST form to /submit and the
 * username/password fields. Static bytes only; no external resources. */
static const char *const k_templates[PORTAL_TEMPLATE_COUNT] = {
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>Wi-Fi Login</title><style>"
    "body{font-family:sans-serif;background:#f2f4f8;margin:0;padding:24px;color:#1b1f24}"
    ".box{max-width:340px;margin:0 auto;background:#fff;border-radius:8px;padding:20px;"
    "box-shadow:0 2px 10px #0002}"
    "h1{font-size:20px;margin:0 0 8px}p{font-size:14px;color:#555;margin:0 0 16px}"
    "label{display:block;font-size:13px;margin:10px 0 4px}"
    "input{width:100%;box-sizing:border-box;padding:10px;border:1px solid #ccd;"
    "border-radius:4px;font-size:15px}"
    "button{width:100%;margin-top:16px;padding:11px;border:0;border-radius:4px;"
    "background:#2f6fed;color:#fff;font-size:15px}"
    "</style></head><body><div class=\"box\"><h1>Wi-Fi Login</h1>"
    "<p>Sign in to continue.</p><form method=\"post\" action=\"/submit\">"
    "<label for=\"u\">Username</label>"
    "<input id=\"u\" name=\"username\" autocomplete=\"username\" required>"
    "<label for=\"p\">Password</label>"
    "<input id=\"p\" name=\"password\" type=\"password\" "
    "autocomplete=\"current-password\" required>"
    "<button type=\"submit\">Sign in</button></form></div></body></html>",
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>Router Update</title><style>"
    "body{font-family:sans-serif;background:#eef2ee;margin:0;padding:24px;color:#18241a}"
    ".box{max-width:340px;margin:0 auto;background:#fff;border-radius:8px;padding:20px;"
    "box-shadow:0 2px 10px #0002}"
    "h1{font-size:20px;margin:0 0 8px}p{font-size:14px;color:#555;margin:0 0 16px}"
    "label{display:block;font-size:13px;margin:10px 0 4px}"
    "input{width:100%;box-sizing:border-box;padding:10px;border:1px solid #bcc;"
    "border-radius:4px;font-size:15px}"
    "button{width:100%;margin-top:16px;padding:11px;border:0;border-radius:4px;"
    "background:#1f7a4d;color:#fff;font-size:15px}"
    "</style></head><body><div class=\"box\"><h1>Router Update</h1>"
    "<p>A firmware update is required to restore internet access.</p>"
    "<form method=\"post\" action=\"/submit\">"
    "<label for=\"u\">Username</label>"
    "<input id=\"u\" name=\"username\" autocomplete=\"username\" required>"
    "<label for=\"p\">Password</label>"
    "<input id=\"p\" name=\"password\" type=\"password\" "
    "autocomplete=\"current-password\" required>"
    "<button type=\"submit\">Continue</button></form></div></body></html>",
};

const char *portal_template_name(portal_template_t t)
{
    switch (t) {
        case PORTAL_TEMPLATE_WIFI_LOGIN:
            return "Wi-Fi login";
        case PORTAL_TEMPLATE_ROUTER_UPDATE:
            return "router update";
    }
    return "?";
}

const char *portal_template_slug(portal_template_t t)
{
    switch (t) {
        case PORTAL_TEMPLATE_WIFI_LOGIN:
            return "wifi_login";
        case PORTAL_TEMPLATE_ROUTER_UPDATE:
            return "router_update";
    }
    return "unknown";
}

akn_err_t portal_template_render(portal_template_t t, char *out, size_t cap, size_t *written)
{
    if (out == NULL || cap == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    if ((unsigned)t >= PORTAL_TEMPLATE_COUNT) {
        return AKN_ERR_INVALID_ARG;
    }
    const char *html = k_templates[t];
    size_t len = strlen(html);
    if (len + 1u > cap) {
        return AKN_ERR_NO_SPACE;
    }
    memcpy(out, html, len + 1u);
    if (written != NULL) {
        *written = len;
    }
    return AKN_OK;
}

/* ---- form parsing ------------------------------------------------------------------------ */

static int hex_digit(char c)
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

static akn_err_t decode_component(const char *src, size_t len, char *dst, size_t cap)
{
    size_t o = 0u;
    for (size_t i = 0u; i < len; i++) {
        char c = src[i];
        if (c == '+') {
            c = ' ';
        } else if (c == '%') {
            if (i + 2u >= len) {
                return AKN_ERR_INVALID_ARG;
            }
            int hi = hex_digit(src[i + 1u]);
            int lo = hex_digit(src[i + 2u]);
            if (hi < 0 || lo < 0) {
                return AKN_ERR_INVALID_ARG;
            }
            c = (char)((hi << 4) | lo);
            i += 2u;
        }
        if (c == '\0') {
            return AKN_ERR_INVALID_ARG;
        }
        if (o + 1u >= cap) {
            return AKN_ERR_INVALID_ARG;
        }
        dst[o++] = c;
    }
    dst[o] = '\0';
    return AKN_OK;
}

static bool field_name_valid(const char *name)
{
    size_t len = strlen(name);
    if (len == 0u || len > PORTAL_FIELD_NAME_MAX) {
        return false;
    }
    for (size_t i = 0u; i < len; i++) {
        char c = name[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == '.' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

akn_err_t portal_form_parse(const char *body, size_t len, portal_form_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (body == NULL || len == 0u || len > PORTAL_FORM_MAX_BODY) {
        return AKN_ERR_INVALID_ARG;
    }

    portal_form_t tmp;
    memset(&tmp, 0, sizeof tmp);
    size_t pos = 0u;
    while (pos < len) {
        size_t seg_end = pos;
        while (seg_end < len && body[seg_end] != '&') {
            seg_end++;
        }
        size_t seg_len = seg_end - pos;
        if (seg_len == 0u) {
            return AKN_ERR_INVALID_ARG; /* empty segment / trailing '&' */
        }
        const char *seg = &body[pos];
        const char *eq = memchr(seg, '=', seg_len);
        if (eq == NULL) {
            return AKN_ERR_INVALID_ARG;
        }
        if (tmp.count >= PORTAL_FORM_MAX_FIELDS) {
            return AKN_ERR_INVALID_ARG;
        }
        size_t name_raw = (size_t)(eq - seg);
        size_t value_raw = seg_len - name_raw - 1u;
        portal_field_t *f = &tmp.fields[tmp.count];
        if (decode_component(seg, name_raw, f->name, sizeof f->name) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        if (!field_name_valid(f->name)) {
            return AKN_ERR_INVALID_ARG;
        }
        if (decode_component(eq + 1, value_raw, f->value, sizeof f->value) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        tmp.count++;
        if (seg_end < len) {
            pos = seg_end + 1u;
            if (pos >= len) {
                return AKN_ERR_INVALID_ARG; /* trailing '&' */
            }
        } else {
            pos = len;
        }
    }
    *out = tmp;
    return AKN_OK;
}

const portal_field_t *portal_form_get(const portal_form_t *form, const char *name)
{
    if (form == NULL || name == NULL) {
        return NULL;
    }
    for (uint8_t i = 0u; i < form->count && i < PORTAL_FORM_MAX_FIELDS; i++) {
        if (strcmp(form->fields[i].name, name) == 0) {
            return &form->fields[i];
        }
    }
    return NULL;
}

/* ---- HTML escaping ----------------------------------------------------------------------- */

akn_err_t portal_html_escape(const char *in, char *out, size_t cap)
{
    if (in == NULL || out == NULL || cap == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t o = 0u;
    for (size_t i = 0u; in[i] != '\0'; i++) {
        const char *rep = NULL;
        switch (in[i]) {
            case '&':
                rep = "&amp;";
                break;
            case '<':
                rep = "&lt;";
                break;
            case '>':
                rep = "&gt;";
                break;
            case '"':
                rep = "&quot;";
                break;
            case '\'':
                rep = "&#39;";
                break;
            default:
                break;
        }
        if (rep != NULL) {
            size_t n = strlen(rep);
            if (o + n >= cap) {
                return AKN_ERR_NO_SPACE;
            }
            memcpy(&out[o], rep, n);
            o += n;
        } else {
            if (o + 1u >= cap) {
                return AKN_ERR_NO_SPACE;
            }
            out[o++] = in[i];
        }
    }
    out[o] = '\0';
    return AKN_OK;
}

/* ---- capture line ------------------------------------------------------------------------ */

typedef struct {
    char *out;
    size_t cap;
    size_t used;
    bool overflow;
} line_writer_t;

static void line_put(line_writer_t *w, const char *s, size_t n)
{
    if (w->overflow) {
        return;
    }
    if (w->used + n >= w->cap) {
        w->overflow = true;
        return;
    }
    memcpy(&w->out[w->used], s, n);
    w->used += n;
}

static void line_puts(line_writer_t *w, const char *s)
{
    line_put(w, s, strlen(s));
}

static void line_put_escaped(line_writer_t *w, const char *value)
{
    static const char k_hex[] = "0123456789abcdef";
    for (size_t i = 0u; value[i] != '\0'; i++) {
        unsigned char c = (unsigned char)value[i];
        if (c == '\\') {
            line_puts(w, "\\\\");
        } else if (c == '"') {
            line_puts(w, "\\\"");
        } else if (c >= 0x20u && c <= 0x7Eu) {
            char ch = (char)c;
            line_put(w, &ch, 1u);
        } else {
            char esc[4] = {'\\', 'x', k_hex[c >> 4], k_hex[c & 0x0Fu]};
            line_put(w, esc, sizeof esc);
        }
    }
}

static bool client_ip_valid(const char *ip)
{
    size_t len = 0u;
    while (len < PORTAL_CLIENT_IP_MAX && ip[len] != '\0') {
        unsigned char c = (unsigned char)ip[len];
        if (c < 0x21u || c > 0x7Eu || c == '"' || c == '\\') {
            return false;
        }
        len++;
    }
    return len > 0u && len < PORTAL_CLIENT_IP_MAX;
}

akn_err_t portal_capture_format(const portal_capture_t *capture, char *out, size_t cap)
{
    if (capture == NULL || out == NULL || cap == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    if (!client_ip_valid(capture->client_ip) || capture->form.count > PORTAL_FORM_MAX_FIELDS) {
        return AKN_ERR_INVALID_ARG;
    }
    for (uint8_t i = 0u; i < capture->form.count; i++) {
        if (!field_name_valid(capture->form.fields[i].name)) {
            return AKN_ERR_INVALID_ARG;
        }
    }

    line_writer_t w = {.out = out, .cap = cap, .used = 0u, .overflow = false};
    char head[96];
    int n = snprintf(head, sizeof head, "timestamp=%llu client=%s fields=%u",
                     (unsigned long long)capture->timestamp_ms, capture->client_ip,
                     (unsigned)capture->form.count);
    if (n < 0 || (size_t)n >= sizeof head) {
        return AKN_ERR_INVALID_ARG;
    }
    line_put(&w, head, (size_t)n);
    for (uint8_t i = 0u; i < capture->form.count; i++) {
        const portal_field_t *f = &capture->form.fields[i];
        line_put(&w, " ", 1u);
        line_puts(&w, f->name);
        line_put(&w, "=\"", 2u);
        line_put_escaped(&w, f->value);
        line_put(&w, "\"", 1u);
    }
    if (w.overflow) {
        out[0] = '\0';
        return AKN_ERR_NO_SPACE;
    }
    out[w.used] = '\0';
    return AKN_OK;
}
