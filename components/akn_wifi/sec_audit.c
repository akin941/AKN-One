/*
 * sec_audit.c — passive 802.11 RSN/WPA/WPS security audit (TASKS.md AKN-0005,
 * ADR-0056). Pure, bounds-checked views over the frame's IE section; nothing is
 * copied, allocated or transmitted. Findings describe only what the received
 * elements advertise.
 */
#include "sec_audit.h"

#include <stdio.h>
#include <string.h>

#define OUI_WPA_TYPE_RSN 1u
#define OUI_WPA_TYPE_WPS 4u

static uint16_t rd_u16le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint16_t rd_u16be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static bool oui_is(const uint8_t p[3], uint8_t a, uint8_t b, uint8_t c)
{
    return p[0] == a && p[1] == b && p[2] == c;
}

static bool oui_rsn(const uint8_t p[3])
{
    return oui_is(p, 0x00, 0x0F, 0xAC);
}

static bool oui_wpa(const uint8_t p[3])
{
    return oui_is(p, 0x00, 0x50, 0xF2);
}

static sec_cipher_t cipher_from_selector(const uint8_t p[4])
{
    if (oui_rsn(p)) {
        switch (p[3]) {
            case 0:
                return SEC_CIPHER_GROUP;
            case 1:
                return SEC_CIPHER_WEP40;
            case 2:
                return SEC_CIPHER_TKIP;
            case 4:
                return SEC_CIPHER_CCMP;
            case 5:
                return SEC_CIPHER_WEP104;
            case 8:
                return SEC_CIPHER_GCMP;
            case 9:
                return SEC_CIPHER_GCMP256;
            case 10:
                return SEC_CIPHER_CCMP256;
            default:
                return SEC_CIPHER_UNKNOWN;
        }
    }
    if (oui_wpa(p)) {
        switch (p[3]) {
            case 1:
                return SEC_CIPHER_WEP40;
            case 2:
                return SEC_CIPHER_TKIP;
            case 4:
                return SEC_CIPHER_CCMP;
            default:
                return SEC_CIPHER_UNKNOWN;
        }
    }
    return SEC_CIPHER_UNKNOWN;
}

static uint32_t cipher_bit(sec_cipher_t c)
{
    switch (c) {
        case SEC_CIPHER_WEP40:
            return SEC_CIPHER_BIT_WEP40;
        case SEC_CIPHER_WEP104:
            return SEC_CIPHER_BIT_WEP104;
        case SEC_CIPHER_TKIP:
            return SEC_CIPHER_BIT_TKIP;
        case SEC_CIPHER_CCMP:
            return SEC_CIPHER_BIT_CCMP;
        case SEC_CIPHER_GCMP:
            return SEC_CIPHER_BIT_GCMP;
        case SEC_CIPHER_GCMP256:
            return SEC_CIPHER_BIT_GCMP256;
        case SEC_CIPHER_CCMP256:
            return SEC_CIPHER_BIT_CCMP256;
        case SEC_CIPHER_NONE:
        case SEC_CIPHER_GROUP:
            return 0u;
        case SEC_CIPHER_UNKNOWN:
        default:
            return SEC_CIPHER_BIT_UNKNOWN;
    }
}

static uint32_t akm_bit_from_selector(const uint8_t p[4])
{
    if (oui_rsn(p)) {
        switch (p[3]) {
            case 1:
                return SEC_AKM_BIT_8021X;
            case 2:
                return SEC_AKM_BIT_PSK;
            case 3:
                return SEC_AKM_BIT_FT_8021X;
            case 4:
                return SEC_AKM_BIT_FT_PSK;
            case 5:
                return SEC_AKM_BIT_8021X_SHA256;
            case 6:
                return SEC_AKM_BIT_PSK_SHA256;
            case 8:
                return SEC_AKM_BIT_SAE;
            case 9:
                return SEC_AKM_BIT_FT_SAE;
            case 11:
                return SEC_AKM_BIT_8021X_SUITE_B;
            case 12:
                return SEC_AKM_BIT_SUITE_B_192;
            case 18:
                return SEC_AKM_BIT_OWE;
            default:
                return SEC_AKM_BIT_UNKNOWN;
        }
    }
    if (oui_wpa(p)) {
        switch (p[3]) {
            case 1:
                return SEC_AKM_BIT_WPA1_8021X;
            case 2:
                return SEC_AKM_BIT_WPA1_PSK;
            default:
                return SEC_AKM_BIT_UNKNOWN;
        }
    }
    return SEC_AKM_BIT_UNKNOWN;
}

/*
 * The layout shared by RSN and the WPA vendor element: version (2 LE), group
 * selector (4), pairwise count (2 LE) + N selectors (4 each), AKM count (2 LE)
 * + M selectors (4 each). `rsn` additionally reads the optional RSN Capacities
 * (2 LE) after the AKM list; RSN Capabilities MFPC is bit 7, MFPR bit 6.
 */
static bool parse_suite_body(const uint8_t *b, size_t len, bool rsn, sec_audit_t *a)
{
    if (len < 2u) {
        return false;
    }
    size_t off = 2u;
    if (len - off < 4u) {
        return false;
    }
    a->group_cipher = cipher_from_selector(b + off);
    off += 4u;

    if (len - off < 2u) {
        return false;
    }
    uint16_t pairwise_n = rd_u16le(b + off);
    off += 2u;
    size_t pairwise_bytes = (size_t)pairwise_n * 4u;
    if (len - off < pairwise_bytes) {
        return false;
    }
    for (uint16_t i = 0; i < pairwise_n; i++) {
        a->pairwise_ciphers |= cipher_bit(cipher_from_selector(b + off + (size_t)i * 4u));
    }
    off += pairwise_bytes;

    if (len - off < 2u) {
        return false;
    }
    uint16_t akm_n = rd_u16le(b + off);
    off += 2u;
    size_t akm_bytes = (size_t)akm_n * 4u;
    if (len - off < akm_bytes) {
        return false;
    }
    for (uint16_t i = 0; i < akm_n; i++) {
        a->akms |= akm_bit_from_selector(b + off + (size_t)i * 4u);
    }
    off += akm_bytes;

    if (rsn && len - off >= 2u) {
        uint16_t caps = rd_u16le(b + off);
        a->pmf_capable = (caps & 0x0080u) != 0u;
        a->pmf_required = (caps & 0x0040u) != 0u;
    }
    return true;
}

static void parse_rsn(const uint8_t *b, size_t len, sec_audit_t *a)
{
    a->has_rsn = true;
    if (!parse_suite_body(b, len, true, a)) {
        a->rsn_malformed = true;
    }
}

static void parse_wpa(const uint8_t *b, size_t len, sec_audit_t *a)
{
    a->has_wpa = true;
    if (!parse_suite_body(b, len, false, a)) {
        a->wpa_malformed = true;
    }
}

/* WPS attributes: 2-byte big-endian type, 2-byte big-endian length, value. */
static void parse_wps(const uint8_t *b, size_t len, sec_audit_t *a)
{
    a->wps_present = true;
    size_t off = 0u;
    while (off < len) {
        if (len - off < 4u) {
            a->wps_malformed = true;
            break;
        }
        uint16_t id = rd_u16be(b + off);
        uint16_t attr_len = rd_u16be(b + off + 2u);
        off += 4u;
        if (len - off < attr_len) {
            a->wps_malformed = true;
            break;
        }
        const uint8_t *v = b + off;
        switch (id) {
            case 0x104A: /* Version */
                if (attr_len >= 1u) {
                    a->wps_version = v[0];
                }
                break;
            case 0x1044: /* WPS State: 1 not configured, 2 configured */
                if (attr_len >= 1u) {
                    a->wps_configured = v[0] == 2u;
                }
                break;
            case 0x1057: /* AP Setup Locked */
                if (attr_len >= 1u) {
                    a->wps_locked = v[0] != 0u;
                }
                break;
            default:
                break;
        }
        off += attr_len;
    }
    a->wps_enabled = a->wps_present && !a->wps_locked && !a->wps_malformed;
}

void sec_audit_init(sec_audit_t *a)
{
    if (a != NULL) {
        memset(a, 0, sizeof(*a));
    }
}

akn_err_t sec_audit_parse(const uint8_t *ies, size_t ies_len, bool has_capability,
                          uint16_t capability, sec_audit_t *out)
{
    if (out == NULL || (ies == NULL && ies_len > 0u)) {
        return AKN_ERR_INVALID_ARG;
    }
    sec_audit_init(out);
    out->has_capability = has_capability;
    out->privacy = has_capability && (capability & 0x0010u) != 0u;

    bool got_rsn = false;
    bool got_wpa = false;
    bool got_wps = false;
    if (ies != NULL) {
        size_t off = 0u;
        while (off + 2u <= ies_len) {
            uint8_t tag = ies[off];
            uint8_t elen = ies[off + 1u];
            off += 2u;
            if ((size_t)elen > ies_len - off) {
                out->ies_malformed = true;
                break;
            }
            if (tag == DOT11_IE_RSN) {
                if (!got_rsn) {
                    parse_rsn(ies + off, elen, out);
                    got_rsn = true;
                }
            } else if (tag == DOT11_IE_VENDOR && elen >= 4u) {
                const uint8_t *v = ies + off;
                if (oui_wpa(v)) {
                    if (v[3] == OUI_WPA_TYPE_RSN && !got_wpa) {
                        parse_wpa(v + 4u, (size_t)elen - 4u, out);
                        got_wpa = true;
                    } else if (v[3] == OUI_WPA_TYPE_WPS && !got_wps) {
                        parse_wps(v + 4u, (size_t)elen - 4u, out);
                        got_wps = true;
                    }
                }
            }
            off += (size_t)elen;
        }
    }

    out->open = has_capability && !out->privacy && !out->has_rsn && !out->has_wpa;
    out->wep = has_capability && out->privacy && !out->has_rsn && !out->has_wpa;
    return AKN_OK;
}

akn_err_t sec_audit_from_frame(const dot11_frame_t *f, sec_audit_t *out)
{
    if (f == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return sec_audit_parse(f->ies, f->ies_len, f->has_capability, f->capability, out);
}

const char *sec_cipher_name(sec_cipher_t c)
{
    switch (c) {
        case SEC_CIPHER_NONE:
            return "NONE";
        case SEC_CIPHER_GROUP:
            return "GROUP";
        case SEC_CIPHER_WEP40:
            return "WEP40";
        case SEC_CIPHER_WEP104:
            return "WEP104";
        case SEC_CIPHER_TKIP:
            return "TKIP";
        case SEC_CIPHER_CCMP:
            return "CCMP";
        case SEC_CIPHER_GCMP:
            return "GCMP";
        case SEC_CIPHER_GCMP256:
            return "GCMP256";
        case SEC_CIPHER_CCMP256:
            return "CCMP256";
        case SEC_CIPHER_UNKNOWN:
        default:
            return "UNKNOWN";
    }
}

const char *sec_akm_name(sec_akm_t akm)
{
    switch (akm) {
        case SEC_AKM_NONE:
            return "NONE";
        case SEC_AKM_8021X:
            return "8021X";
        case SEC_AKM_PSK:
            return "PSK";
        case SEC_AKM_FT_8021X:
            return "FT-8021X";
        case SEC_AKM_FT_PSK:
            return "FT-PSK";
        case SEC_AKM_8021X_SHA256:
            return "8021X-SHA256";
        case SEC_AKM_PSK_SHA256:
            return "PSK-SHA256";
        case SEC_AKM_SAE:
            return "SAE";
        case SEC_AKM_FT_SAE:
            return "FT-SAE";
        case SEC_AKM_8021X_SUITE_B:
            return "8021X-SUITE-B";
        case SEC_AKM_8021X_SUITE_B_192:
            return "8021X-SUITE-B-192";
        case SEC_AKM_OWE:
            return "OWE";
        case SEC_AKM_UNKNOWN:
            return "UNKNOWN";
        case SEC_AKM_WPA1_8021X:
            return "WPA1-8021X";
        case SEC_AKM_WPA1_PSK:
            return "WPA1-PSK";
        default:
            return "UNKNOWN";
    }
}

/* Append a "+"-separated name; never overruns. */
typedef struct {
    char *out;
    size_t n;
    size_t len;
    bool first;
} name_sink_t;

static void sink_sep(name_sink_t *s)
{
    if (!s->first && s->len + 1u < s->n) {
        s->out[s->len] = '+';
        s->len++;
    }
    s->first = false;
}

static void sink_text(name_sink_t *s, const char *text)
{
    while (*text != '\0' && s->len + 1u < s->n) {
        s->out[s->len++] = *text++;
    }
    if (s->n > 0u) {
        s->out[s->len] = '\0';
    }
}

static void sink_bit(name_sink_t *s, uint32_t mask, uint32_t bit, const char *name)
{
    if ((mask & bit) != 0u) {
        sink_sep(s);
        sink_text(s, name);
    }
}

size_t sec_audit_cipher_str(const sec_audit_t *a, char *out, size_t n)
{
    if (a == NULL || out == NULL || n == 0u) {
        return 0u;
    }
    out[0] = '\0';
    name_sink_t s = {.out = out, .n = n, .len = 0u, .first = true};
    uint32_t m = a->pairwise_ciphers;
    sink_bit(&s, m, SEC_CIPHER_BIT_WEP40, "WEP40");
    sink_bit(&s, m, SEC_CIPHER_BIT_WEP104, "WEP104");
    sink_bit(&s, m, SEC_CIPHER_BIT_TKIP, "TKIP");
    sink_bit(&s, m, SEC_CIPHER_BIT_CCMP, "CCMP");
    sink_bit(&s, m, SEC_CIPHER_BIT_GCMP, "GCMP");
    sink_bit(&s, m, SEC_CIPHER_BIT_GCMP256, "GCMP256");
    sink_bit(&s, m, SEC_CIPHER_BIT_CCMP256, "CCMP256");
    sink_bit(&s, m, SEC_CIPHER_BIT_UNKNOWN, "UNKNOWN");
    if (s.first) {
        sink_text(&s, "none");
    }
    return s.len;
}

size_t sec_audit_akm_str(const sec_audit_t *a, char *out, size_t n)
{
    if (a == NULL || out == NULL || n == 0u) {
        return 0u;
    }
    out[0] = '\0';
    name_sink_t s = {.out = out, .n = n, .len = 0u, .first = true};
    uint32_t m = a->akms;
    sink_bit(&s, m, SEC_AKM_BIT_8021X, "8021X");
    sink_bit(&s, m, SEC_AKM_BIT_PSK, "PSK");
    sink_bit(&s, m, SEC_AKM_BIT_FT_8021X, "FT-8021X");
    sink_bit(&s, m, SEC_AKM_BIT_FT_PSK, "FT-PSK");
    sink_bit(&s, m, SEC_AKM_BIT_8021X_SHA256, "8021X-SHA256");
    sink_bit(&s, m, SEC_AKM_BIT_PSK_SHA256, "PSK-SHA256");
    sink_bit(&s, m, SEC_AKM_BIT_SAE, "SAE");
    sink_bit(&s, m, SEC_AKM_BIT_FT_SAE, "FT-SAE");
    sink_bit(&s, m, SEC_AKM_BIT_8021X_SUITE_B, "8021X-SUITE-B");
    sink_bit(&s, m, SEC_AKM_BIT_SUITE_B_192, "8021X-SUITE-B-192");
    sink_bit(&s, m, SEC_AKM_BIT_OWE, "OWE");
    sink_bit(&s, m, SEC_AKM_BIT_UNKNOWN, "UNKNOWN");
    sink_bit(&s, m, SEC_AKM_BIT_WPA1_8021X, "WPA1-8021X");
    sink_bit(&s, m, SEC_AKM_BIT_WPA1_PSK, "WPA1-PSK");
    if (s.first) {
        sink_text(&s, "none");
    }
    return s.len;
}

const char *sec_audit_security_str(const sec_audit_t *a)
{
    if (a == NULL) {
        return "unknown";
    }
    if (!a->has_rsn && !a->has_wpa) {
        return a->wep ? "WEP" : (a->open ? "open" : "unknown");
    }
    uint32_t m = a->akms;
    bool sae = (m & (SEC_AKM_BIT_SAE | SEC_AKM_BIT_FT_SAE)) != 0u;
    bool psk = (m & (SEC_AKM_BIT_PSK | SEC_AKM_BIT_PSK_SHA256 | SEC_AKM_BIT_FT_PSK)) != 0u;
    bool eap = (m & (SEC_AKM_BIT_8021X | SEC_AKM_BIT_FT_8021X | SEC_AKM_BIT_8021X_SHA256)) != 0u;
    if (a->has_rsn) {
        if ((m & SEC_AKM_BIT_SUITE_B_192) != 0u ||
            (m & SEC_AKM_BIT_8021X_SUITE_B) != 0u) {
            return "WPA3-Enterprise";
        }
        if (sae && psk) {
            return "WPA2/3-Personal";
        }
        if (sae) {
            return "WPA3-SAE";
        }
        if ((m & SEC_AKM_BIT_OWE) != 0u) {
            return "OWE";
        }
        if (eap) {
            return "WPA2-Enterprise";
        }
        if (a->has_wpa && (psk || (m & SEC_AKM_BIT_WPA1_PSK) != 0u)) {
            return "WPA/WPA2-PSK";
        }
        if (psk) {
            return "WPA2-PSK";
        }
        if (m == 0u) {
            return "WPA2-no-AKM";
        }
        return "WPA2";
    }
    if ((m & (SEC_AKM_BIT_WPA1_8021X | SEC_AKM_BIT_8021X)) != 0u) {
        return "WPA-Enterprise";
    }
    return "WPA-PSK";
}

const char *sec_audit_pmf_str(const sec_audit_t *a)
{
    if (a == NULL || !a->has_rsn) {
        return "n/a";
    }
    if (a->pmf_required) {
        return "required";
    }
    if (a->pmf_capable) {
        return "capable";
    }
    return "absent";
}

const char *sec_audit_wps_str(const sec_audit_t *a)
{
    if (a == NULL || !a->wps_present) {
        return "absent";
    }
    return a->wps_locked ? "locked" : (a->wps_enabled ? "enabled" : "absent");
}

size_t sec_audit_summary(const sec_audit_t *a, char *out, size_t n)
{
    if (a == NULL || out == NULL || n == 0u) {
        return 0u;
    }
    char ciphers[64];
    char akms[96];
    (void)sec_audit_cipher_str(a, ciphers, sizeof ciphers);
    (void)sec_audit_akm_str(a, akms, sizeof akms);
    int wrote = snprintf(out, n, "%s cipher=%s akm=%s pmf=%s wps=%s",
                         sec_audit_security_str(a), ciphers, akms, sec_audit_pmf_str(a),
                         sec_audit_wps_str(a));
    if (wrote < 0) {
        out[0] = '\0';
        return 0u;
    }
    return (size_t)wrote < n ? (size_t)wrote : n - 1u;
}

/* Append "; "-separated finding text; tracks the count. */
typedef struct {
    char *out;
    size_t n;
    size_t len;
    size_t count;
} find_sink_t;

static void find_add(find_sink_t *s, const char *text)
{
    if (s->n == 0u) {
        return;
    }
    if (s->len + 1u >= s->n) {
        s->count++; /* still counted: the buffer simply could not hold it */
        return;
    }
    if (s->count > 0u && s->len + 2u < s->n) {
        s->out[s->len++] = ';';
        s->out[s->len++] = ' ';
    }
    while (*text != '\0' && s->len + 1u < s->n) {
        s->out[s->len++] = *text++;
    }
    s->out[s->len] = '\0';
    s->count++;
}

size_t sec_audit_findings(const sec_audit_t *a, char *out, size_t n)
{
    if (a == NULL || out == NULL || n == 0u) {
        return 0u;
    }
    out[0] = '\0';
    find_sink_t s = {.out = out, .n = n, .len = 0u, .count = 0u};
    if (a->open) {
        find_add(&s, "open (no privacy bit, no RSN/WPA IE)");
    }
    if (a->wep) {
        find_add(&s, "WEP (privacy bit set, no RSN/WPA IE)");
    }
    if (a->has_rsn) {
        if (a->pmf_required) {
            find_add(&s, "PMF required (802.11w)");
        } else if (a->pmf_capable) {
            find_add(&s, "PMF capable (not required)");
        } else {
            find_add(&s, "PMF absent (RSN MFPC=0)");
        }
        if (a->rsn_malformed) {
            find_add(&s, "RSN IE malformed");
        }
    } else if (a->has_wpa) {
        find_add(&s, "PMF absent (no RSN IE)");
    }
    if (a->has_wpa) {
        find_add(&s, "WPA (legacy) IE advertised");
        if (a->wpa_malformed) {
            find_add(&s, "WPA IE malformed");
        }
    }
    if ((a->pairwise_ciphers & SEC_CIPHER_BIT_TKIP) != 0u) {
        find_add(&s, "TKIP cipher advertised");
    }
    if (a->wps_present) {
        if (a->wps_locked) {
            find_add(&s, "WPS locked");
        } else if (a->wps_enabled) {
            find_add(&s, "WPS enabled");
        } else if (a->wps_malformed) {
            find_add(&s, "WPS IE present (malformed)");
        }
        if (a->wps_configured) {
            find_add(&s, "WPS configured");
        }
        if (a->wps_malformed) {
            find_add(&s, "WPS IE malformed");
        }
    }
    if (a->ies_malformed) {
        find_add(&s, "IE section malformed");
    }
    return s.count;
}
