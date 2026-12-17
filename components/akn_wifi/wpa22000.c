/*
 * wpa22000.c — hashcat mode 22000 line writer and validator (wpa22000.h,
 * TASKS.md AKN-0009, ADR-0060). Pure.
 */
#include "wpa22000.h"

#include <string.h>

static const char k_hex[] = "0123456789abcdef";

typedef struct {
    char *out;
    size_t cap;
    size_t len;
    bool overflow;
} writer_t;

static void put_ch(writer_t *w, char c)
{
    if (w->len + 1u >= w->cap) {
        w->overflow = true;
        return;
    }
    w->out[w->len++] = c;
}

static void put_str(writer_t *w, const char *s)
{
    while (*s != '\0') {
        put_ch(w, *s++);
    }
}

static void put_hex(writer_t *w, const uint8_t *data, size_t len)
{
    for (size_t i = 0u; i < len; i++) {
        put_ch(w, k_hex[(data[i] >> 4) & 0x0Fu]);
        put_ch(w, k_hex[data[i] & 0x0Fu]);
    }
}

static void put_u8_hex(writer_t *w, uint8_t v)
{
    put_ch(w, k_hex[(v >> 4) & 0x0Fu]);
    put_ch(w, k_hex[v & 0x0Fu]);
}

static akn_err_t finish(writer_t *w, size_t *written)
{
    if (w->overflow) {
        w->out[0] = '\0';
        if (written != NULL) {
            *written = 0u;
        }
        return AKN_ERR_NO_SPACE;
    }
    w->out[w->len] = '\0';
    if (written != NULL) {
        *written = w->len;
    }
    return AKN_OK;
}

static bool common_args_ok(const uint8_t *ap, const uint8_t *sta, const uint8_t *ssid,
                           uint8_t ssid_len, const char *out, size_t cap)
{
    if (ap == NULL || sta == NULL || out == NULL || cap == 0u || ssid_len > 32u) {
        return false;
    }
    if (ssid_len > 0u && ssid == NULL) {
        return false;
    }
    return true;
}

akn_err_t wpa22000_format_pmkid(const uint8_t pmkid[EAPOL_PMKID_LEN], const uint8_t ap[6],
                                const uint8_t sta[6], const uint8_t *ssid, uint8_t ssid_len,
                                char *out, size_t cap, size_t *written)
{
    if (written != NULL) {
        *written = 0u;
    }
    if (pmkid == NULL || !common_args_ok(ap, sta, ssid, ssid_len, out, cap)) {
        return AKN_ERR_INVALID_ARG;
    }
    writer_t w = {.out = out, .cap = cap, .len = 0u, .overflow = false};
    put_str(&w, "WPA*01*");
    put_hex(&w, pmkid, EAPOL_PMKID_LEN);
    put_ch(&w, '*');
    put_hex(&w, ap, 6u);
    put_ch(&w, '*');
    put_hex(&w, sta, 6u);
    put_ch(&w, '*');
    put_hex(&w, ssid, (size_t)ssid_len);
    put_str(&w, "***");
    return finish(&w, written);
}

akn_err_t wpa22000_format_eapol(const uint8_t mic[EAPOL_MIC_LEN], const uint8_t ap[6],
                                const uint8_t sta[6], const uint8_t *ssid, uint8_t ssid_len,
                                const uint8_t anonce[EAPOL_NONCE_LEN], const uint8_t *eapol,
                                size_t eapol_len, uint8_t message_pair, char *out, size_t cap,
                                size_t *written)
{
    if (written != NULL) {
        *written = 0u;
    }
    if (mic == NULL || anonce == NULL || eapol == NULL ||
        !common_args_ok(ap, sta, ssid, ssid_len, out, cap) ||
        eapol_len < EAPOL_HDR_LEN + EAPOL_KEY_BODY_MIN || eapol_len > EAPOL_MAX_LEN ||
        message_pair > 3u) {
        return AKN_ERR_INVALID_ARG;
    }
    writer_t w = {.out = out, .cap = cap, .len = 0u, .overflow = false};
    put_str(&w, "WPA*02*");
    put_hex(&w, mic, EAPOL_MIC_LEN);
    put_ch(&w, '*');
    put_hex(&w, ap, 6u);
    put_ch(&w, '*');
    put_hex(&w, sta, 6u);
    put_ch(&w, '*');
    put_hex(&w, ssid, (size_t)ssid_len);
    put_ch(&w, '*');
    put_hex(&w, anonce, EAPOL_NONCE_LEN);
    put_ch(&w, '*');
    put_hex(&w, eapol, eapol_len);
    put_ch(&w, '*');
    put_u8_hex(&w, message_pair);
    return finish(&w, written);
}

/* ---- parser / validator ------------------------------------------------------------------ */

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

static bool hex_decode(const char *src, size_t len, uint8_t *out, size_t cap, size_t *out_len)
{
    if ((len & 1u) != 0u || len / 2u > cap) {
        return false;
    }
    for (size_t i = 0u; i < len / 2u; i++) {
        int hi = hex_val(src[i * 2u]);
        int lo = hex_val(src[i * 2u + 1u]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = (uint8_t)(((unsigned)hi << 4) | (unsigned)lo);
    }
    *out_len = len / 2u;
    return true;
}

static bool field_eq(const char *s, size_t n, const char *want)
{
    size_t wl = strlen(want);
    return n == wl && memcmp(s, want, n) == 0;
}

akn_err_t wpa22000_parse_line(const char *line, size_t len, wpa22000_record_t *out)
{
    if (line == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    while (len > 0u && (line[len - 1u] == '\n' || line[len - 1u] == '\r')) {
        len--;
    }
    if (len == 0u || len > WPA22000_LINE_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    for (size_t i = 0u; i < len; i++) {
        if (line[i] == '\0') {
            return AKN_ERR_INVALID_ARG;
        }
    }

    const char *starts[9];
    size_t flens[9];
    size_t count = 0u;
    size_t start = 0u;
    for (size_t i = 0u; i <= len; i++) {
        if (i == len || line[i] == '*') {
            if (count >= 9u) {
                return AKN_ERR_INVALID_ARG; /* too many fields */
            }
            starts[count] = line + start;
            flens[count] = i - start;
            count++;
            start = i + 1u;
        }
    }
    if (count != 9u || !field_eq(starts[0], flens[0], "WPA")) {
        return AKN_ERR_INVALID_ARG;
    }

    size_t decoded = 0u;
    if (field_eq(starts[1], flens[1], "01")) {
        out->kind = WPA22000_KIND_PMKID;
        if (flens[6] != 0u || flens[7] != 0u || flens[8] != 0u) {
            return AKN_ERR_INVALID_ARG;
        }
        if (flens[2] != 32u || flens[3] != 12u || flens[4] != 12u || flens[5] > 64u ||
            (flens[5] & 1u) != 0u) {
            return AKN_ERR_INVALID_ARG;
        }
        if (!hex_decode(starts[2], flens[2], out->pmkid_or_mic, sizeof out->pmkid_or_mic,
                        &decoded) ||
            decoded != EAPOL_PMKID_LEN) {
            return AKN_ERR_INVALID_ARG;
        }
    } else if (field_eq(starts[1], flens[1], "02")) {
        out->kind = WPA22000_KIND_EAPOL;
        if (flens[2] != 32u || flens[3] != 12u || flens[4] != 12u || flens[5] > 64u ||
            (flens[5] & 1u) != 0u || flens[6] != 64u || flens[7] < 2u * (EAPOL_HDR_LEN + EAPOL_KEY_BODY_MIN) ||
            flens[7] > 2u * EAPOL_MAX_LEN || (flens[7] & 1u) != 0u || flens[8] != 2u) {
            return AKN_ERR_INVALID_ARG;
        }
        if (!hex_decode(starts[2], flens[2], out->pmkid_or_mic, sizeof out->pmkid_or_mic,
                        &decoded) ||
            decoded != EAPOL_MIC_LEN) {
            return AKN_ERR_INVALID_ARG;
        }
        if (!hex_decode(starts[6], flens[6], out->anonce, sizeof out->anonce, &decoded) ||
            decoded != EAPOL_NONCE_LEN) {
            return AKN_ERR_INVALID_ARG;
        }
        if (!hex_decode(starts[7], flens[7], out->eapol, sizeof out->eapol, &decoded) ||
            decoded < EAPOL_HDR_LEN + EAPOL_KEY_BODY_MIN || decoded > EAPOL_MAX_LEN) {
            return AKN_ERR_INVALID_ARG;
        }
        out->eapol_len = (uint16_t)decoded;
        uint8_t pair = 0u;
        if (!hex_decode(starts[8], flens[8], &pair, 1u, &decoded) || decoded != 1u || pair > 3u) {
            return AKN_ERR_INVALID_ARG;
        }
        out->message_pair = pair;
    } else {
        return AKN_ERR_INVALID_ARG;
    }

    if (!hex_decode(starts[3], flens[3], out->ap, sizeof out->ap, &decoded) || decoded != 6u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!hex_decode(starts[4], flens[4], out->sta, sizeof out->sta, &decoded) || decoded != 6u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!hex_decode(starts[5], flens[5], out->ssid, sizeof out->ssid, &decoded) ||
        decoded > 32u) {
        return AKN_ERR_INVALID_ARG;
    }
    out->ssid_len = (uint8_t)decoded;
    return AKN_OK;
}
