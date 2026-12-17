/*
 * sec_audit.h — passive 802.11 security-configuration audit (TASKS.md AKN-0005,
 * ADR-0056). Pure, bounds-checked, receive-side only: reads the RSN element,
 * the WPA vendor element, the WPS vendor element and the beacon capability
 * field of a frame whose tagged parameters the dissector already located.
 *
 * Everything here is an observation of what an access point advertised in its
 * beacon / probe response. The findings never claim an exploit or a
 * vulnerability that was not observed: "open" means no privacy bit and no
 * RSN/WPA element; "WEP" means the privacy bit with neither element; "PMF
 * absent" means an RSN element whose RSN Capabilities has MFPC=0; "WPS
 * enabled" means a WPS vendor element that is present, well-formed and not
 * locked. Nothing is transmitted and no frame is built.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "dot11_frame.h"

/* Cipher-suite selectors we name (group cipher is one enum; pairwise is a mask). */
typedef enum {
    SEC_CIPHER_NONE = 0,
    SEC_CIPHER_GROUP, /* 00-0F-AC:0 — "use the group cipher suite" */
    SEC_CIPHER_WEP40,
    SEC_CIPHER_WEP104,
    SEC_CIPHER_TKIP,
    SEC_CIPHER_CCMP,
    SEC_CIPHER_GCMP,
    SEC_CIPHER_GCMP256,
    SEC_CIPHER_CCMP256,
    SEC_CIPHER_UNKNOWN
} sec_cipher_t;

#define SEC_CIPHER_BIT_WEP40   (1u << 0)
#define SEC_CIPHER_BIT_WEP104  (1u << 1)
#define SEC_CIPHER_BIT_TKIP    (1u << 2)
#define SEC_CIPHER_BIT_CCMP    (1u << 3)
#define SEC_CIPHER_BIT_GCMP    (1u << 4)
#define SEC_CIPHER_BIT_GCMP256 (1u << 5)
#define SEC_CIPHER_BIT_CCMP256 (1u << 6)
#define SEC_CIPHER_BIT_UNKNOWN (1u << 7)

/* Authentication/key-management selectors we name. */
typedef enum {
    SEC_AKM_NONE = 0,
    SEC_AKM_8021X,
    SEC_AKM_PSK,
    SEC_AKM_FT_8021X,
    SEC_AKM_FT_PSK,
    SEC_AKM_8021X_SHA256,
    SEC_AKM_PSK_SHA256,
    SEC_AKM_SAE,
    SEC_AKM_FT_SAE,
    SEC_AKM_8021X_SUITE_B,
    SEC_AKM_8021X_SUITE_B_192,
    SEC_AKM_OWE,
    SEC_AKM_UNKNOWN,
    SEC_AKM_WPA1_8021X,
    SEC_AKM_WPA1_PSK
} sec_akm_t;

#define SEC_AKM_BIT_8021X          (1u << 0)
#define SEC_AKM_BIT_PSK            (1u << 1)
#define SEC_AKM_BIT_FT_8021X       (1u << 2)
#define SEC_AKM_BIT_FT_PSK         (1u << 3)
#define SEC_AKM_BIT_8021X_SHA256   (1u << 4)
#define SEC_AKM_BIT_PSK_SHA256     (1u << 5)
#define SEC_AKM_BIT_SAE            (1u << 6)
#define SEC_AKM_BIT_FT_SAE         (1u << 7)
#define SEC_AKM_BIT_8021X_SUITE_B  (1u << 8)
#define SEC_AKM_BIT_SUITE_B_192    (1u << 9)
#define SEC_AKM_BIT_OWE            (1u << 10)
#define SEC_AKM_BIT_UNKNOWN        (1u << 11)
#define SEC_AKM_BIT_WPA1_8021X     (1u << 12)
#define SEC_AKM_BIT_WPA1_PSK       (1u << 13)

/* What the beacon / probe response advertised. */
typedef struct {
    bool has_rsn;          /* RSN element (tag 48) present */
    bool has_wpa;          /* WPA vendor element 00:50:F2:1 present */
    bool rsn_malformed;    /* RSN element ended before its declared fields */
    bool wpa_malformed;    /* WPA element ended before its declared fields */
    bool ies_malformed;    /* an information element overran the IE section */

    bool has_capability;   /* capability field supplied (beacon / probe response) */
    bool privacy;          /* capability bit 4: Privacy */
    bool open;             /* capability clear, no RSN/WPA element */
    bool wep;              /* privacy set, no RSN/WPA element */

    sec_cipher_t group_cipher; /* group cipher suite selector */
    uint32_t pairwise_ciphers; /* SEC_CIPHER_BIT_* mask */
    uint32_t akms;             /* SEC_AKM_BIT_* mask */

    bool pmf_capable;  /* RSN Capabilities MFPC (bit 7) */
    bool pmf_required; /* RSN Capabilities MFPR (bit 6) */

    bool wps_present;      /* WPS vendor element 00:50:F2:4 present */
    bool wps_enabled;      /* present, well-formed and not AP-setup-locked */
    bool wps_locked;       /* AP Setup Locked attribute (0x1057) set */
    bool wps_configured;   /* WPS State attribute (0x1044) == 2 */
    bool wps_malformed;    /* a WPS attribute overran the element */
    uint8_t wps_version;   /* WPS Version attribute (0x104A), 0 when absent */
} sec_audit_t;

/* Zero the audit (no IEs, no capability). */
void sec_audit_init(sec_audit_t *a);

/*
 * Parse the tagged-parameter section ies[0..ies_len) and the capability field
 * (has_capability false: capability ignored) into out. Bounds-checked: an RSN /
 * WPA / WPS element that ends early sets its *_malformed flag and keeps every
 * field read before the cut; an IE that overruns the section sets
 * ies_malformed and stops the walk. AKN_OK on a readable section (malformed
 * element contents are reported in out, not as an error), AKN_ERR_INVALID_ARG
 * for NULL out or NULL ies with ies_len > 0.
 */
akn_err_t sec_audit_parse(const uint8_t *ies, size_t ies_len, bool has_capability,
                          uint16_t capability, sec_audit_t *out);

/* sec_audit_parse() over a dissected beacon / probe response (its ies view and
 * capability field). A frame without a tagged section yields an empty audit. */
akn_err_t sec_audit_from_frame(const dot11_frame_t *f, sec_audit_t *out);

/* Names for one selector ("CCMP", "PSK", ...), never NULL. */
const char *sec_cipher_name(sec_cipher_t c);
const char *sec_akm_name(sec_akm_t akm);

/* Pairwise cipher / AKM masks as "+"-joined names into out, "none" when the
 * mask is empty. Returns the written length (0 for a NULL/too-small buffer). */
size_t sec_audit_cipher_str(const sec_audit_t *a, char *out, size_t n);
size_t sec_audit_akm_str(const sec_audit_t *a, char *out, size_t n);

/* A short observed-mode label: "open", "WEP", "WPA2-PSK", "WPA3-SAE",
 * "WPA2/3-Personal", "WPA2-Enterprise", "WPA3-Enterprise", "OWE",
 * "WPA-PSK", "WPA-Enterprise", "WPA2", "unknown" (static storage). */
const char *sec_audit_security_str(const sec_audit_t *a);

/* PMF state: "n/a" (no RSN), "absent", "capable", "required". Static. */
const char *sec_audit_pmf_str(const sec_audit_t *a);

/* WPS state: "absent", "enabled", "locked". Static. */
const char *sec_audit_wps_str(const sec_audit_t *a);

/* One line, e.g. "WPA2-PSK cipher=CCMP akm=PSK pmf=absent wps=absent". */
size_t sec_audit_summary(const sec_audit_t *a, char *out, size_t n);

/*
 * Careful, observation-only findings in "; "-separated form into out[0..n),
 * e.g. "PMF absent (RSN MFPC=0); WPS enabled (WPS IE advertised)". Returns
 * the number of findings (0 when none; out is then ""). Writes nothing for a
 * NULL argument or n == 0.
 */
size_t sec_audit_findings(const sec_audit_t *a, char *out, size_t n);
