/*
 * test_sec_audit.c — passive RSN/WPA/WPS security audit (TASKS.md AKN-0005,
 * ADR-0056) against spec-derived IE vectors: WPA2-PSK CCMP, PMF capability and
 * requirement bits, WPA1 vendor IE, mixed WPA/WPA2, WPA3-SAE, WPA3-Enterprise,
 * open, WEP, WPS enabled/configured/locked, a full beacon vector, malformed and
 * truncated elements, and the observation-only wording of the findings.
 */
#include <string.h>

#include "sec_audit.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

/* Beacon capability with the Privacy bit (0x0010). */
#define CAP_PRIVACY 0x0011u
#define CAP_OPEN    0x0001u

/* RSN IE: WPA2-PSK, group CCMP, pairwise CCMP, AKM PSK, RSN Capabilities caps. */
static const uint8_t k_rsn_wpa2_psk_ccmp[] = {
    48, 20,
    0x01, 0x00,                         /* version 1 */
    0x00, 0x0F, 0xAC, 0x04,             /* group CCMP */
    0x01, 0x00,                         /* 1 pairwise */
    0x00, 0x0F, 0xAC, 0x04,             /* pairwise CCMP */
    0x01, 0x00,                         /* 1 AKM */
    0x00, 0x0F, 0xAC, 0x02,             /* AKM PSK */
    0x00, 0x00,                         /* RSN capabilities: MFPC=0 MFPR=0 */
};

/* Same with RSN Capabilities 0x0080 (MFPC capable) / 0x00C0 (MFPC+MFPR required). */
static const uint8_t k_rsn_pmf_capable[] = {
    48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00,
    0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0x80, 0x00,
};
static const uint8_t k_rsn_pmf_required[] = {
    48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00,
    0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0xC0, 0x00,
};

/* WPA1 vendor IE: TKIP group + pairwise, AKM PSK (00:50:F2:2). */
static const uint8_t k_wpa1_tkip[] = {
    221, 22,
    0x00, 0x50, 0xF2, 0x01,             /* WPA OUI, type 1 */
    0x01, 0x00,                         /* version 1 */
    0x00, 0x50, 0xF2, 0x02,             /* group TKIP */
    0x01, 0x00,                         /* 1 pairwise */
    0x00, 0x50, 0xF2, 0x02,             /* pairwise TKIP */
    0x01, 0x00,                         /* 1 AKM */
    0x00, 0x50, 0xF2, 0x02,             /* AKM WPA1-PSK */
};

/* WPA3-SAE with GCMP-128 pairwise. */
static const uint8_t k_rsn_wpa3_sae_gcmp[] = {
    48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x08, 0x01, 0x00,
    0x00, 0x0F, 0xAC, 0x08, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x08, 0x80, 0x00,
};

/* WPA3-Enterprise suite-B-192: group GCMP-256, pairwise GCMP-256, AKM 00:0F:AC:12. */
static const uint8_t k_rsn_wpa3_ent[] = {
    48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x09, 0x01, 0x00,
    0x00, 0x0F, 0xAC, 0x09, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x0C, 0xC0, 0x00,
};

/* WPS vendor IE: version 1.0, state configured (2), AP Setup Locked 0. */
static const uint8_t k_wps_enabled_configured[] = {
    221, 19,
    0x00, 0x50, 0xF2, 0x04,
    0x10, 0x4A, 0x00, 0x01, 0x10, /* Version 1.0 */
    0x10, 0x44, 0x00, 0x01, 0x02, /* WPS State: configured */
    0x10, 0x57, 0x00, 0x01, 0x00, /* AP Setup Locked: no */
};

/* Same with AP Setup Locked 1. */
static const uint8_t k_wps_locked[] = {
    221, 19,
    0x00, 0x50, 0xF2, 0x04,
    0x10, 0x4A, 0x00, 0x01, 0x10,
    0x10, 0x44, 0x00, 0x01, 0x01, /* state: not configured */
    0x10, 0x57, 0x00, 0x01, 0x01, /* AP Setup Locked: yes */
};

static void parse(const uint8_t *ies, size_t len, bool cap_present, uint16_t cap, sec_audit_t *out)
{
    TEST_ASSERT_EQUAL(AKN_OK, sec_audit_parse(ies, len, cap_present, cap, out));
}

static void assert_no_exploit_wording(const char *s)
{
    TEST_ASSERT_NULL(strstr(s, "vulnerab"));
    TEST_ASSERT_NULL(strstr(s, "exploit"));
    TEST_ASSERT_NULL(strstr(s, "crack"));
}

static void test_wpa2_psk_ccmp_and_pmf_absent(void)
{
    sec_audit_t a;
    parse(k_rsn_wpa2_psk_ccmp, sizeof k_rsn_wpa2_psk_ccmp, true, CAP_PRIVACY, &a);
    TEST_ASSERT_TRUE(a.has_rsn);
    TEST_ASSERT_FALSE(a.has_wpa);
    TEST_ASSERT_FALSE(a.open);
    TEST_ASSERT_FALSE(a.wep);
    TEST_ASSERT_EQUAL(SEC_CIPHER_CCMP, a.group_cipher);
    TEST_ASSERT_EQUAL_HEX32(SEC_CIPHER_BIT_CCMP, a.pairwise_ciphers);
    TEST_ASSERT_EQUAL_HEX32(SEC_AKM_BIT_PSK, a.akms);
    TEST_ASSERT_FALSE(a.pmf_capable);
    TEST_ASSERT_FALSE(a.pmf_required);
    TEST_ASSERT_FALSE(a.wps_present);
    TEST_ASSERT_EQUAL_STRING("WPA2-PSK", sec_audit_security_str(&a));
    TEST_ASSERT_EQUAL_STRING("absent", sec_audit_pmf_str(&a));
    TEST_ASSERT_EQUAL_STRING("absent", sec_audit_wps_str(&a));
    char ciphers[32];
    char akms[32];
    char findings[96];
    TEST_ASSERT_EQUAL_UINT(4u, sec_audit_cipher_str(&a, ciphers, sizeof ciphers));
    TEST_ASSERT_EQUAL_STRING("CCMP", ciphers);
    TEST_ASSERT_EQUAL_UINT(3u, sec_audit_akm_str(&a, akms, sizeof akms));
    TEST_ASSERT_EQUAL_STRING("PSK", akms);
    TEST_ASSERT_EQUAL_UINT(1u, sec_audit_findings(&a, findings, sizeof findings));
    TEST_ASSERT_EQUAL_STRING("PMF absent (RSN MFPC=0)", findings);
    assert_no_exploit_wording(findings);
}

static void test_pmf_capable_and_required(void)
{
    sec_audit_t a;
    parse(k_rsn_pmf_capable, sizeof k_rsn_pmf_capable, true, CAP_PRIVACY, &a);
    TEST_ASSERT_TRUE(a.pmf_capable);
    TEST_ASSERT_FALSE(a.pmf_required);
    TEST_ASSERT_EQUAL_STRING("capable", sec_audit_pmf_str(&a));
    char findings[96];
    TEST_ASSERT_EQUAL_UINT(1u, sec_audit_findings(&a, findings, sizeof findings));
    TEST_ASSERT_EQUAL_STRING("PMF capable (not required)", findings);

    parse(k_rsn_pmf_required, sizeof k_rsn_pmf_required, true, CAP_PRIVACY, &a);
    TEST_ASSERT_TRUE(a.pmf_capable);
    TEST_ASSERT_TRUE(a.pmf_required);
    TEST_ASSERT_EQUAL_STRING("required", sec_audit_pmf_str(&a));
    TEST_ASSERT_EQUAL_UINT(1u, sec_audit_findings(&a, findings, sizeof findings));
    TEST_ASSERT_EQUAL_STRING("PMF required (802.11w)", findings);
}

static void test_wpa1_vendor_ie_and_tkip(void)
{
    sec_audit_t a;
    parse(k_wpa1_tkip, sizeof k_wpa1_tkip, true, CAP_PRIVACY, &a);
    TEST_ASSERT_FALSE(a.has_rsn);
    TEST_ASSERT_TRUE(a.has_wpa);
    TEST_ASSERT_EQUAL(SEC_CIPHER_TKIP, a.group_cipher);
    TEST_ASSERT_EQUAL_HEX32(SEC_CIPHER_BIT_TKIP, a.pairwise_ciphers);
    TEST_ASSERT_EQUAL_HEX32(SEC_AKM_BIT_WPA1_PSK, a.akms);
    TEST_ASSERT_EQUAL_STRING("WPA-PSK", sec_audit_security_str(&a));
    TEST_ASSERT_EQUAL_STRING("n/a", sec_audit_pmf_str(&a)); /* no RSN IE */
    char findings[160];
    size_t n = sec_audit_findings(&a, findings, sizeof findings);
    TEST_ASSERT_EQUAL_UINT(3u, n);
    TEST_ASSERT_EQUAL_STRING(
        "PMF absent (no RSN IE); WPA (legacy) IE advertised; TKIP cipher advertised", findings);
}

static void test_mixed_wpa_and_wpa2_psk(void)
{
    uint8_t ies[sizeof k_rsn_wpa2_psk_ccmp + sizeof k_wpa1_tkip];
    memcpy(ies, k_rsn_wpa2_psk_ccmp, sizeof k_rsn_wpa2_psk_ccmp);
    memcpy(ies + sizeof k_rsn_wpa2_psk_ccmp, k_wpa1_tkip, sizeof k_wpa1_tkip);
    sec_audit_t a;
    parse(ies, sizeof ies, true, CAP_PRIVACY, &a);
    TEST_ASSERT_TRUE(a.has_rsn);
    TEST_ASSERT_TRUE(a.has_wpa);
    TEST_ASSERT_EQUAL_HEX32(SEC_CIPHER_BIT_CCMP | SEC_CIPHER_BIT_TKIP, a.pairwise_ciphers);
    TEST_ASSERT_EQUAL_HEX32(SEC_AKM_BIT_PSK | SEC_AKM_BIT_WPA1_PSK, a.akms);
    TEST_ASSERT_EQUAL_STRING("WPA/WPA2-PSK", sec_audit_security_str(&a));
}

static void test_wpa3_sae_and_enterprise(void)
{
    sec_audit_t a;
    parse(k_rsn_wpa3_sae_gcmp, sizeof k_rsn_wpa3_sae_gcmp, true, CAP_PRIVACY, &a);
    TEST_ASSERT_EQUAL_STRING("WPA3-SAE", sec_audit_security_str(&a));
    TEST_ASSERT_EQUAL(SEC_CIPHER_GCMP, a.group_cipher);
    TEST_ASSERT_EQUAL_HEX32(SEC_CIPHER_BIT_GCMP, a.pairwise_ciphers);
    TEST_ASSERT_EQUAL_HEX32(SEC_AKM_BIT_SAE, a.akms);

    parse(k_rsn_wpa3_ent, sizeof k_rsn_wpa3_ent, true, CAP_PRIVACY, &a);
    TEST_ASSERT_EQUAL_STRING("WPA3-Enterprise", sec_audit_security_str(&a));
    TEST_ASSERT_EQUAL(SEC_CIPHER_GCMP256, a.group_cipher);
    TEST_ASSERT_EQUAL_HEX32(SEC_AKM_BIT_SUITE_B_192, a.akms);
}

static void test_open_and_wep_flags(void)
{
    sec_audit_t a;
    parse(NULL, 0, true, CAP_OPEN, &a);
    TEST_ASSERT_TRUE(a.open);
    TEST_ASSERT_FALSE(a.wep);
    TEST_ASSERT_FALSE(a.privacy);
    TEST_ASSERT_EQUAL_STRING("open", sec_audit_security_str(&a));
    char findings[96];
    TEST_ASSERT_EQUAL_UINT(1u, sec_audit_findings(&a, findings, sizeof findings));
    TEST_ASSERT_EQUAL_STRING("open (no privacy bit, no RSN/WPA IE)", findings);
    assert_no_exploit_wording(findings);

    parse(NULL, 0, true, CAP_PRIVACY, &a);
    TEST_ASSERT_FALSE(a.open);
    TEST_ASSERT_TRUE(a.wep);
    TEST_ASSERT_TRUE(a.privacy);
    TEST_ASSERT_EQUAL_STRING("WEP", sec_audit_security_str(&a));
    TEST_ASSERT_EQUAL_UINT(1u, sec_audit_findings(&a, findings, sizeof findings));
    TEST_ASSERT_EQUAL_STRING("WEP (privacy bit set, no RSN/WPA IE)", findings);
    assert_no_exploit_wording(findings);
}

static void test_wps_enabled_and_locked(void)
{
    uint8_t ies[sizeof k_rsn_wpa2_psk_ccmp + sizeof k_wps_enabled_configured];
    memcpy(ies, k_rsn_wpa2_psk_ccmp, sizeof k_rsn_wpa2_psk_ccmp);
    memcpy(ies + sizeof k_rsn_wpa2_psk_ccmp, k_wps_enabled_configured,
           sizeof k_wps_enabled_configured);
    sec_audit_t a;
    parse(ies, sizeof ies, true, CAP_PRIVACY, &a);
    TEST_ASSERT_TRUE(a.wps_present);
    TEST_ASSERT_TRUE(a.wps_enabled);
    TEST_ASSERT_TRUE(a.wps_configured);
    TEST_ASSERT_FALSE(a.wps_locked);
    TEST_ASSERT_EQUAL_UINT8(0x10, a.wps_version);
    TEST_ASSERT_EQUAL_STRING("enabled", sec_audit_wps_str(&a));
    char findings[160];
    size_t n = sec_audit_findings(&a, findings, sizeof findings);
    TEST_ASSERT_EQUAL_UINT(3u, n);
    TEST_ASSERT_EQUAL_STRING("PMF absent (RSN MFPC=0); WPS enabled; WPS configured",
                             findings);
    assert_no_exploit_wording(findings);

    uint8_t wps_locked_ies[sizeof k_rsn_wpa2_psk_ccmp + sizeof k_wps_locked];
    memcpy(wps_locked_ies, k_rsn_wpa2_psk_ccmp, sizeof k_rsn_wpa2_psk_ccmp);
    memcpy(wps_locked_ies + sizeof k_rsn_wpa2_psk_ccmp, k_wps_locked, sizeof k_wps_locked);
    parse(wps_locked_ies, sizeof wps_locked_ies, true, CAP_PRIVACY, &a);
    TEST_ASSERT_TRUE(a.wps_present);
    TEST_ASSERT_FALSE(a.wps_enabled);
    TEST_ASSERT_TRUE(a.wps_locked);
    TEST_ASSERT_FALSE(a.wps_configured);
    TEST_ASSERT_EQUAL_STRING("locked", sec_audit_wps_str(&a));
    n = sec_audit_findings(&a, findings, sizeof findings);
    TEST_ASSERT_EQUAL_UINT(2u, n);
    TEST_ASSERT_EQUAL_STRING("PMF absent (RSN MFPC=0); WPS locked", findings);
}

static void test_summary_and_security_labels(void)
{
    sec_audit_t a;
    parse(k_rsn_wpa2_psk_ccmp, sizeof k_rsn_wpa2_psk_ccmp, true, CAP_PRIVACY, &a);
    char summary[160];
    size_t n = sec_audit_summary(&a, summary, sizeof summary);
    TEST_ASSERT_EQUAL_STRING("WPA2-PSK cipher=CCMP akm=PSK pmf=absent wps=absent", summary);
    TEST_ASSERT_EQUAL_UINT(strlen(summary), n);

    /* Enterprise and OWE labels. */
    static const uint8_t rsn_eap[] = {
        48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00,
        0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x01, 0x80, 0x00,
    };
    parse(rsn_eap, sizeof rsn_eap, true, CAP_PRIVACY, &a);
    TEST_ASSERT_EQUAL_STRING("WPA2-Enterprise", sec_audit_security_str(&a));
    static const uint8_t rsn_owe[] = {
        48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00,
        0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x12, 0x80, 0x00,
    };
    parse(rsn_owe, sizeof rsn_owe, true, CAP_PRIVACY, &a);
    TEST_ASSERT_EQUAL_STRING("OWE", sec_audit_security_str(&a));
}

static void test_full_beacon_vector(void)
{
    /* A full beacon: SSID "Akn", rates, DS channel 6, capability privacy,
     * RSN WPA2-PSK CCMP, WPS enabled/configured. */
    static const uint8_t beacon[] = {
        0x80, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55,
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55,
        0x00, 0x10,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x64, 0x00,
        0x11, 0x00, /* capability: ESS + Privacy */
        0x00, 0x03, 'A', 'k', 'n',
        0x01, 0x04, 0x82, 0x84, 0x8B, 0x96,
        0x03, 0x01, 0x06,
        48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00,
        0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0x00, 0x00,
        221, 19, 0x00, 0x50, 0xF2, 0x04,
        0x10, 0x4A, 0x00, 0x01, 0x10,
        0x10, 0x44, 0x00, 0x01, 0x02,
        0x10, 0x57, 0x00, 0x01, 0x00,
    };
    dot11_frame_t f;
    TEST_ASSERT_EQUAL(AKN_OK, dot11_parse(beacon, sizeof beacon, &f));
    TEST_ASSERT_TRUE(f.has_bss);
    TEST_ASSERT_TRUE(f.has_capability);
    TEST_ASSERT_EQUAL_HEX16(0x0011, f.capability);
    TEST_ASSERT_TRUE(f.ies != NULL);
    TEST_ASSERT_TRUE(f.ies_len > 0u);

    sec_audit_t a;
    TEST_ASSERT_EQUAL(AKN_OK, sec_audit_from_frame(&f, &a));
    TEST_ASSERT_EQUAL_STRING("WPA2-PSK", sec_audit_security_str(&a));
    TEST_ASSERT_EQUAL_STRING("absent", sec_audit_pmf_str(&a));
    TEST_ASSERT_EQUAL_STRING("enabled", sec_audit_wps_str(&a));
    TEST_ASSERT_TRUE(a.wps_present);
    TEST_ASSERT_TRUE(a.wps_enabled);
    TEST_ASSERT_TRUE(a.wps_configured);
}

static void test_malformed_and_truncated(void)
{
    sec_audit_t a;
    /* RSN element that ends after the version. */
    static const uint8_t short_rsn[] = {48, 2, 0x01, 0x00};
    parse(short_rsn, sizeof short_rsn, true, CAP_PRIVACY, &a);
    TEST_ASSERT_TRUE(a.has_rsn);
    TEST_ASSERT_TRUE(a.rsn_malformed);
    char findings[128];
    size_t n = sec_audit_findings(&a, findings, sizeof findings);
    TEST_ASSERT_EQUAL_UINT(2u, n); /* PMF absent + RSN malformed */
    TEST_ASSERT_NOT_NULL(strstr(findings, "RSN IE malformed"));

    /* An element whose declared length overruns the IE section. */
    static const uint8_t overrun[] = {48, 20, 0x01, 0x00};
    parse(overrun, sizeof overrun, true, CAP_PRIVACY, &a);
    TEST_ASSERT_TRUE(a.ies_malformed);
    TEST_ASSERT_FALSE(a.has_rsn);

    /* WPS attribute that overruns its element. */
    static const uint8_t bad_wps[] = {
        221, 9, 0x00, 0x50, 0xF2, 0x04,
        0x10, 0x4A, 0x00, 0x09, 0x10,
    };
    parse(bad_wps, sizeof bad_wps, true, CAP_PRIVACY, &a);
    TEST_ASSERT_TRUE(a.wps_present);
    TEST_ASSERT_TRUE(a.wps_malformed);
    TEST_ASSERT_FALSE(a.wps_enabled);

    /* Every truncation of the combined vector returns safely. */
    static const uint8_t both[] = {
        48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00,
        0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0x00, 0x00,
        221, 19, 0x00, 0x50, 0xF2, 0x04,
        0x10, 0x4A, 0x00, 0x01, 0x10,
        0x10, 0x44, 0x00, 0x01, 0x02,
        0x10, 0x57, 0x00, 0x01, 0x00,
    };
    for (size_t l = 0; l <= sizeof both; l++) {
        sec_audit_t t;
        TEST_ASSERT_EQUAL(AKN_OK, sec_audit_parse(both, l, true, CAP_PRIVACY, &t));
    }

    /* Bad arguments. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, sec_audit_parse(both, sizeof both, true, 0, NULL));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, sec_audit_parse(NULL, 1, true, 0, &a));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, sec_audit_from_frame(NULL, &a));
    sec_audit_init(NULL);
    TEST_ASSERT_EQUAL_UINT(0u, sec_audit_findings(NULL, findings, sizeof findings));
    TEST_ASSERT_EQUAL_UINT(0u, sec_audit_findings(&a, NULL, sizeof findings));
    TEST_ASSERT_EQUAL_UINT(0u, sec_audit_summary(&a, findings, 0));
    TEST_ASSERT_EQUAL_UINT(0u, sec_audit_cipher_str(&a, findings, 0));
    TEST_ASSERT_EQUAL_UINT(0u, sec_audit_akm_str(NULL, findings, sizeof findings));
    TEST_ASSERT_EQUAL_STRING("unknown", sec_audit_security_str(NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_wpa2_psk_ccmp_and_pmf_absent);
    RUN_TEST(test_pmf_capable_and_required);
    RUN_TEST(test_wpa1_vendor_ie_and_tkip);
    RUN_TEST(test_mixed_wpa_and_wpa2_psk);
    RUN_TEST(test_wpa3_sae_and_enterprise);
    RUN_TEST(test_open_and_wep_flags);
    RUN_TEST(test_wps_enabled_and_locked);
    RUN_TEST(test_summary_and_security_labels);
    RUN_TEST(test_full_beacon_vector);
    RUN_TEST(test_malformed_and_truncated);
    return UNITY_END();
}
