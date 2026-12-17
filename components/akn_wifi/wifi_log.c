/*
 * wifi_log.c — the Wi-Fi half of the survey file (TASKS.md AKN-1008). See wifi_log.h.
 */
#include "wifi_log.h"

#include <stdio.h>
#include <string.h>

/* Where each section of the file starts, in cursor positions. */
enum {
    POS_HEADER = 0,
    POS_SUMMARY = 1,
    POS_CHAN = 2,
    POS_AP = POS_CHAN + WIFI_SURVEY_CHANNELS,
};

/* "ssid=" value: lower-case hex of the copied SSID bytes, "-" when hidden/empty. */
static void ssid_hex(const wifi_ap_t *ap, char *out, size_t n)
{
    if (ap->ssid_len == 0u || n == 0u) {
        if (n > 0u) {
            out[0] = '-';
            if (n > 1u) {
                out[1] = '\0';
            }
        }
        return;
    }
    static const char k_hex[] = "0123456789abcdef";
    size_t used = 0u;
    for (uint8_t i = 0; i < ap->ssid_len && used + 3u <= n; i++) {
        out[used++] = k_hex[(ap->ssid[i] >> 4) & 0x0Fu];
        out[used++] = k_hex[ap->ssid[i] & 0x0Fu];
    }
    out[used] = '\0';
}

/* Emit the AP detail or audit line for one entry. */
static akn_err_t emit_ap_line(const wifi_ap_t *ap, char *out, size_t n, size_t *len)
{
    char ssid[2u * WIFI_AP_SSID_MAX + 2u];
    ssid_hex(ap, ssid, sizeof ssid);
    const uint8_t *b = ap->bssid;
    int wrote = snprintf(out, n,
                         "ap=%02x:%02x:%02x:%02x:%02x:%02x ssid=%s channel=%u band=2.4 phy=%s "
                         "rssi=%d/%d/%d frames=%lu first=%llu last=%llu",
                         b[0], b[1], b[2], b[3], b[4], b[5], ssid, ap->channel,
                         wifi_phy_str((wifi_phy_t)ap->phy), ap->rssi_last, ap->rssi_min,
                         ap->rssi_max, (unsigned long)ap->frames,
                         (unsigned long long)ap->first_seen_us,
                         (unsigned long long)ap->last_seen_us);
    if (wrote < 0 || (size_t)wrote + 2u > n) {
        out[0] = '\0';
        return AKN_ERR_INVALID_ARG;
    }
    out[wrote] = '\0';
    *len = (size_t)wrote;
    return AKN_OK;
}

static akn_err_t emit_sec_line(const wifi_ap_t *ap, char *out, size_t n, size_t *len)
{
    const sec_audit_t *a = &ap->sec;
    uint32_t malformed = 0u;
    if (a->rsn_malformed) {
        malformed |= 1u;
    }
    if (a->wpa_malformed) {
        malformed |= 2u;
    }
    if (a->wps_malformed) {
        malformed |= 4u;
    }
    if (a->ies_malformed) {
        malformed |= 8u;
    }
    const uint8_t *b = ap->bssid;
    int wrote = snprintf(out, n,
                         "sec=%02x:%02x:%02x:%02x:%02x:%02x label=%s group=%s ciphers=0x%08lx "
                         "akms=0x%08lx pmf=%c%c wps=%s open=%u wep=%u rsn=%u wpa=%u privacy=%u "
                         "wps_cfg=%u wps_locked=%u wps_ver=%u wps_present=%u malformed=0x%x",
                         b[0], b[1], b[2], b[3], b[4], b[5], sec_audit_security_str(a),
                         sec_cipher_name(a->group_cipher), (unsigned long)a->pairwise_ciphers,
                         (unsigned long)a->akms, a->pmf_capable ? '1' : '0',
                         a->pmf_required ? '1' : '0', sec_audit_wps_str(a), a->open ? 1u : 0u,
                         a->wep ? 1u : 0u, a->has_rsn ? 1u : 0u, a->has_wpa ? 1u : 0u,
                         a->privacy ? 1u : 0u, a->wps_configured ? 1u : 0u,
                         a->wps_locked ? 1u : 0u, (unsigned)a->wps_version,
                         a->wps_present ? 1u : 0u, (unsigned)malformed);
    if (wrote < 0 || (size_t)wrote + 2u > n) {
        out[0] = '\0';
        return AKN_ERR_INVALID_ARG;
    }
    out[wrote] = '\0';
    *len = (size_t)wrote;
    return AKN_OK;
}

static uint32_t frames_total(const wifi_survey_t *s)
{
    uint32_t total = 0;
    for (size_t i = 0; i < WIFI_SURVEY_CHANNELS; i++) {
        total += s->chan[i].frames;
    }
    return total;
}

/* The held summary `i` (0 = oldest). */
static const wifi_capture_rec_t *held(const wifi_capture_t *c, uint32_t i)
{
    uint32_t first = c->count < WIFI_CAPTURE_RING ? 0u : c->head;
    return &c->rec[(first + i) % WIFI_CAPTURE_RING];
}

static akn_err_t emit(char *out, size_t n, size_t *len, int wrote)
{
    if (wrote < 0 || (size_t)wrote + 2u > n) {
        out[0] = '\0';
        return AKN_ERR_INVALID_ARG;
    }
    out[wrote] = '\n';
    out[wrote + 1] = '\0';
    *len = (size_t)wrote + 1u;
    return AKN_OK;
}

akn_err_t wifi_log_line(const wifi_log_src_t *src, uint32_t *cursor, char *out, size_t n,
                          size_t *len)
{
    if (src == NULL || src->survey == NULL || src->capture == NULL || cursor == NULL ||
        out == NULL || len == NULL || n < WIFI_LOG_LINE) {
        return AKN_ERR_INVALID_ARG;
    }
    const wifi_survey_t *s = src->survey;
    const wifi_capture_t *c = src->capture;
    uint16_t aps =
        s->bssid_count < WIFI_SURVEY_MAX_BSSIDS ? s->bssid_count : (uint16_t)WIFI_SURVEY_MAX_BSSIDS;
    uint32_t ap_n = (uint32_t)survey_ap_count(s);
    uint32_t pos_sec = POS_AP + ap_n;
    uint32_t pos_cap = pos_sec + ap_n;
    uint32_t held_n = capture_len(c);
    *len = 0;
    out[0] = '\0';
    for (;;) {
        uint32_t at = *cursor;
        if (at >= pos_cap + held_n) {
            return AKN_OK; /* past the last line */
        }
        (*cursor)++;
        if (at == POS_HEADER) {
            return emit(out, n, len, snprintf(out, n, "%s", WIFI_LOG_HEADER));
        }
        if (at == POS_SUMMARY) {
            return emit(out, n, len,
                        snprintf(out, n, "wifi channel=%u aps=%u frames=%lu captures=%lu/%lu",
                                 s->cur_channel, aps, (unsigned long)frames_total(s),
                                 (unsigned long)held_n, (unsigned long)c->count));
        }
        if (at < POS_AP) {
            const wifi_chan_stat_t *st = &s->chan[at - POS_CHAN];
            if (st->frames == 0u) {
                continue; /* only channels that saw a frame */
            }
            return emit(out, n, len,
                        snprintf(out, n, "chan=%lu frames=%lu rssi=%d/%d/%d",
                                 (unsigned long)at - (unsigned long)POS_CHAN + 1ul,
                                 (unsigned long)st->frames, st->rssi_min, st->rssi_max,
                                 st->rssi_last));
        }
        if (at < pos_sec) {
            const wifi_ap_t *ap = survey_ap_at(s, (size_t)(at - POS_AP));
            if (ap == NULL) {
                continue;
            }
            akn_err_t e = emit_ap_line(ap, out, n, len);
            if (e != AKN_OK) {
                return e;
            }
            return emit(out, n, len, (int)*len);
        }
        if (at < pos_cap) {
            const wifi_ap_t *ap = survey_ap_at(s, (size_t)(at - pos_sec));
            if (ap == NULL) {
                continue;
            }
            akn_err_t e = emit_sec_line(ap, out, n, len);
            if (e != AKN_OK) {
                return e;
            }
            return emit(out, n, len, (int)*len);
        }
        akn_err_t err = capture_format(held(c, at - pos_cap), out, n);
        if (err != AKN_OK) {
            return err;
        }
        return emit(out, n, len, (int)strlen(out));
    }
}

/* ---- read-back parser (AKN-0005) ---------------------------------------------- */

static bool hex_nibble(char c, uint8_t *out)
{
    if (c >= '0' && c <= '9') {
        *out = (uint8_t)(c - '0');
        return true;
    }
    if (c >= 'a' && c <= 'f') {
        *out = (uint8_t)(10 + (c - 'a'));
        return true;
    }
    if (c >= 'A' && c <= 'F') {
        *out = (uint8_t)(10 + (c - 'A'));
        return true;
    }
    return false;
}

static bool parse_ssid_hex(const char *tok, uint8_t *dst, uint8_t *len)
{
    if (strcmp(tok, "-") == 0) {
        *len = 0u;
        return true;
    }
    size_t n = strlen(tok);
    if (n == 0u || (n & 1u) != 0u || n / 2u > WIFI_AP_SSID_MAX) {
        return false;
    }
    for (size_t i = 0; i < n / 2u; i++) {
        uint8_t hi = 0, lo = 0;
        if (!hex_nibble(tok[i * 2u], &hi) || !hex_nibble(tok[i * 2u + 1u], &lo)) {
            return false;
        }
        dst[i] = (uint8_t)((hi << 4) | lo);
    }
    *len = (uint8_t)(n / 2u);
    return true;
}

static sec_cipher_t cipher_from_name(const char *s)
{
    for (int i = (int)SEC_CIPHER_NONE; i <= (int)SEC_CIPHER_UNKNOWN; i++) {
        if (strcmp(s, sec_cipher_name((sec_cipher_t)i)) == 0) {
            return (sec_cipher_t)i;
        }
    }
    return SEC_CIPHER_UNKNOWN;
}

static wifi_phy_t phy_from_name(const char *s)
{
    if (strcmp(s, "11b") == 0) {
        return WIFI_PHY_11B;
    }
    if (strcmp(s, "11g") == 0) {
        return WIFI_PHY_11G;
    }
    if (strcmp(s, "11n") == 0) {
        return WIFI_PHY_11N;
    }
    return WIFI_PHY_UNKNOWN;
}

static wifi_ap_t *parsed_ap(wifi_survey_t *s, const uint8_t bssid[6])
{
    for (uint16_t i = 0; i < s->ap_count; i++) {
        if (memcmp(s->aps[i].bssid, bssid, 6) == 0) {
            return &s->aps[i];
        }
    }
    if (s->ap_count >= WIFI_SURVEY_MAX_AP) {
        return NULL;
    }
    wifi_ap_t *ap = &s->aps[s->ap_count++];
    memset(ap, 0, sizeof(*ap));
    memcpy(ap->bssid, bssid, 6);
    ap->band = (uint8_t)WIFI_BAND_24GHZ;
    return ap;
}

static void parsed_bssid_track(wifi_survey_t *s, const uint8_t bssid[6])
{
    for (uint16_t i = 0; i < s->bssid_count; i++) {
        if (memcmp(s->bssids[i], bssid, 6) == 0) {
            return;
        }
    }
    if (s->bssid_count < WIFI_SURVEY_MAX_BSSIDS) {
        memcpy(s->bssids[s->bssid_count], bssid, 6);
        s->bssid_count++;
    }
}

static akn_err_t parse_ap_line(wifi_survey_t *s, const char *line)
{
    unsigned b[6] = {0};
    char ssid_tok[2u * WIFI_AP_SSID_MAX + 4u];
    unsigned ch = 0, frames = 0;
    char band[8] = {0}, phy[12] = {0};
    int rssi_last = 0, rssi_min = 0, rssi_max = 0;
    unsigned long long first = 0, last = 0;
    int got = sscanf(line,
                     "ap=%2x:%2x:%2x:%2x:%2x:%2x ssid=%66s channel=%u band=%7s phy=%11s "
                     "rssi=%d/%d/%d frames=%u first=%llu last=%llu",
                     &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], ssid_tok, &ch, band, phy,
                     &rssi_last, &rssi_min, &rssi_max, &frames, &first, &last);
    if (got != 16 || strcmp(band, "2.4") != 0 || ch < 1u || ch > WIFI_SURVEY_CHANNELS) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t ssid[WIFI_AP_SSID_MAX];
    uint8_t ssid_len = 0;
    if (!parse_ssid_hex(ssid_tok, ssid, &ssid_len)) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t bssid[6];
    for (size_t i = 0; i < 6; i++) {
        if (b[i] > 0xFFu) {
            return AKN_ERR_INVALID_ARG;
        }
        bssid[i] = (uint8_t)b[i];
    }
    wifi_ap_t *ap = parsed_ap(s, bssid);
    if (ap == NULL) {
        return AKN_ERR_NO_SPACE;
    }
    ap->ssid_len = ssid_len;
    if (ssid_len > 0u) {
        memcpy(ap->ssid, ssid, ssid_len);
        ap->hidden = false;
    } else {
        ap->hidden = true;
    }
    ap->channel = (uint8_t)ch;
    ap->band = (uint8_t)WIFI_BAND_24GHZ;
    ap->phy = (uint8_t)phy_from_name(phy);
    ap->rssi_last = (int8_t)rssi_last;
    ap->rssi_min = (int8_t)rssi_min;
    ap->rssi_max = (int8_t)rssi_max;
    ap->frames = frames;
    ap->first_seen_us = (uint64_t)first;
    ap->last_seen_us = (uint64_t)last;
    ap->has_aps_fields = true;
    parsed_bssid_track(s, bssid);
    return AKN_OK;
}

static akn_err_t parse_sec_line(wifi_survey_t *s, const char *line)
{
    unsigned b[6] = {0};
    char label[40] = {0}, group[20] = {0}, pmf[4] = {0}, wps[16] = {0};
    unsigned ciphers = 0, akms = 0, open = 0, wep = 0, rsn = 0, wpa = 0, privacy = 0;
    unsigned wps_cfg = 0, wps_locked = 0, wps_ver = 0, wps_present = 0, malformed = 0;
    int got = sscanf(line,
                     "sec=%2x:%2x:%2x:%2x:%2x:%2x label=%39s group=%19s ciphers=0x%x "
                     "akms=0x%x pmf=%3s wps=%15s open=%u wep=%u rsn=%u wpa=%u privacy=%u "
                     "wps_cfg=%u wps_locked=%u wps_ver=%u wps_present=%u malformed=0x%x",
                     &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], label, group, &ciphers, &akms, pmf,
                     wps, &open, &wep, &rsn, &wpa, &privacy, &wps_cfg, &wps_locked, &wps_ver,
                     &wps_present, &malformed);
    (void)label;
    if (got != 22 || strlen(pmf) != 2u || (pmf[0] != '0' && pmf[0] != '1') ||
        (pmf[1] != '0' && pmf[1] != '1')) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t bssid[6];
    for (size_t i = 0; i < 6; i++) {
        if (b[i] > 0xFFu) {
            return AKN_ERR_INVALID_ARG;
        }
        bssid[i] = (uint8_t)b[i];
    }
    wifi_ap_t *ap = NULL;
    for (uint16_t i = 0; i < s->ap_count; i++) {
        if (memcmp(s->aps[i].bssid, bssid, 6) == 0) {
            ap = &s->aps[i];
            break;
        }
    }
    if (ap == NULL) {
        return AKN_ERR_INVALID_ARG; /* sec line without its ap line */
    }
    sec_audit_t *a = &ap->sec;
    sec_audit_init(a);
    a->has_capability = true;
    a->has_rsn = rsn != 0u;
    a->has_wpa = wpa != 0u;
    a->open = open != 0u;
    a->wep = wep != 0u;
    a->privacy = privacy != 0u;
    a->group_cipher = cipher_from_name(group);
    a->pairwise_ciphers = (uint32_t)ciphers;
    a->akms = (uint32_t)akms;
    a->pmf_capable = pmf[0] == '1';
    a->pmf_required = pmf[1] == '1';
    a->wps_present = wps_present != 0u;
    a->wps_locked = wps_locked != 0u;
    a->wps_configured = wps_cfg != 0u;
    a->wps_version = (uint8_t)wps_ver;
    a->wps_enabled = strcmp(wps, "enabled") == 0;
    a->rsn_malformed = (malformed & 1u) != 0u;
    a->wpa_malformed = (malformed & 2u) != 0u;
    a->wps_malformed = (malformed & 4u) != 0u;
    a->ies_malformed = (malformed & 8u) != 0u;
    ap->sec_valid = true;
    return AKN_OK;
}

static akn_err_t parse_chan_line(wifi_survey_t *s, const char *line)
{
    unsigned ch = 0, frames = 0;
    int rssi_min = 0, rssi_max = 0, rssi_last = 0;
    int got = sscanf(line, "chan=%u frames=%u rssi=%d/%d/%d", &ch, &frames, &rssi_min, &rssi_max,
                     &rssi_last);
    if (got != 5 || ch < 1u || ch > WIFI_SURVEY_CHANNELS) {
        return AKN_ERR_INVALID_ARG;
    }
    wifi_chan_stat_t *st = &s->chan[ch - 1u];
    st->frames = frames;
    st->rssi_min = (int8_t)rssi_min;
    st->rssi_max = (int8_t)rssi_max;
    st->rssi_last = (int8_t)rssi_last;
    return AKN_OK;
}

static akn_err_t parse_summary_line(wifi_survey_t *s, const char *line)
{
    unsigned ch = 0, aps = 0, captures_held = 0, captures_pushed = 0;
    unsigned long frames = 0;
    int got = sscanf(line, "wifi channel=%u aps=%u frames=%lu captures=%u/%u", &ch, &aps, &frames,
                     &captures_held, &captures_pushed);
    if (got != 5 || ch > WIFI_SURVEY_CHANNELS) {
        return AKN_ERR_INVALID_ARG;
    }
    (void)aps;
    (void)frames;
    (void)captures_held;
    (void)captures_pushed;
    s->cur_channel = (uint8_t)ch;
    return AKN_OK;
}

akn_err_t wifi_log_parse_line(wifi_survey_t *s, const char *line)
{
    if (s == NULL || line == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (strncmp(line, "ap=", 3) == 0) {
        return parse_ap_line(s, line);
    }
    if (strncmp(line, "sec=", 4) == 0) {
        return parse_sec_line(s, line);
    }
    if (strncmp(line, "chan=", 5) == 0) {
        return parse_chan_line(s, line);
    }
    if (strncmp(line, "wifi ", 5) == 0) {
        return parse_summary_line(s, line);
    }
    return AKN_OK; /* header, capture summary, BLE and terminator lines */
}

akn_err_t wifi_log_name(uint32_t number, char *out, size_t n)
{
    if (out == NULL || n < WIFI_LOG_NAME_MAX || number == 0u || number > WIFI_LOG_NUMBER_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    (void)snprintf(out, n, "wifi_%04u.txt", (unsigned)number);
    return AKN_OK;
}

uint32_t wifi_log_name_number(const char *name)
{
    if (name == NULL || strlen(name) != WIFI_LOG_NAME_MAX - 1u || strncmp(name, "wifi_", 5) != 0 ||
        strcmp(name + 9, ".txt") != 0) {
        return 0u;
    }
    uint32_t v = 0;
    for (size_t i = 5; i < 9u; i++) {
        if (name[i] < '0' || name[i] > '9') {
            return 0u;
        }
        v = v * 10u + (uint32_t)(name[i] - '0');
    }
    return v;
}

akn_err_t wifi_log_name_next(uint32_t highest, char *out, size_t n)
{
    if (out == NULL || n < WIFI_LOG_NAME_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (highest >= WIFI_LOG_NUMBER_MAX) {
        return AKN_ERR_NO_SPACE;
    }
    return wifi_log_name(highest + 1u, out, n);
}

uint32_t wifi_log_hash(uint32_t h, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}
