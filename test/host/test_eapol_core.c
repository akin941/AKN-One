/*
 * test_eapol_core.c — pure EAPOL-Key / PMKID parser and handshake pairing
 * (TASKS.md AKN-0009, ADR-0060): spec-derived 802.11 data-frame vectors for
 * M1 (with and without PMKID), M2/M3/M4, QoS and DS address mapping, survey
 * SSID lookup, short/malformed/truncated frames, WPA3/SAE and encrypted
 * frames skipped, and all four hashcat message pairs.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "eapol_core.h"
#include "survey.h"
#include "unity.h"

static const uint8_t k_ap[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_sta[6] = {0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB};
static const uint8_t k_other_sta[6] = {0x66, 0x77, 0x88, 0x99, 0xAA, 0xCC};

void setUp(void)
{}
void tearDown(void)
{}

static void fill_bytes(uint8_t *p, size_t n, uint8_t base)
{
    for (size_t i = 0u; i < n; i++) {
        p[i] = (uint8_t)(base + (uint8_t)i);
    }
}

static void wr_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void wr_be64(uint8_t *p, uint64_t v)
{
    for (size_t i = 0u; i < 8u; i++) {
        p[7u - i] = (uint8_t)(v & 0xFFu);
        v >>= 8;
    }
}

static size_t make_pmkid_kde(uint8_t *out, const uint8_t pmkid[16])
{
    out[0] = 0xDD;
    out[1] = 0x14;
    out[2] = 0x00;
    out[3] = 0x0F;
    out[4] = 0xAC;
    out[5] = 0x04;
    memcpy(out + 6u, pmkid, 16u);
    return 22u;
}

/* Build a complete 802.11 data frame carrying one EAPOL-Key message. */
static size_t build_key_frame(uint8_t *out, size_t cap, bool from_ap, bool qos,
                              uint16_t key_info, uint64_t replay, const uint8_t nonce[32],
                              const uint8_t mic[16], const uint8_t *kd, size_t kdlen)
{
    size_t hdr = 24u + (qos ? 2u : 0u);
    size_t body = 95u + kdlen;
    size_t total = hdr + EAPOL_LLC_SNAP_LEN + EAPOL_HDR_LEN + body;
    TEST_ASSERT_TRUE(total <= cap);
    memset(out, 0, total);
    out[0] = qos ? 0x88u : 0x08u;
    out[1] = from_ap ? 0x02u : 0x01u; /* FromDS vs ToDS */
    if (from_ap) {
        memcpy(out + 4u, k_sta, 6u);
        memcpy(out + 10u, k_ap, 6u);
        memcpy(out + 16u, k_ap, 6u);
    } else {
        memcpy(out + 4u, k_ap, 6u);
        memcpy(out + 10u, k_sta, 6u);
        memcpy(out + 16u, k_ap, 6u);
    }
    static const uint8_t llc[8] = {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E};
    memcpy(out + hdr, llc, sizeof llc);
    uint8_t *eapol = out + hdr + EAPOL_LLC_SNAP_LEN;
    eapol[0] = 0x02u; /* EAPOL version 2 */
    eapol[1] = 0x02u; /* EAPOL-Key */
    wr_be16(eapol + 2u, (uint16_t)body);
    uint8_t *b = eapol + 4u;
    b[0] = 0x02u; /* RSN descriptor */
    wr_be16(b + 1u, key_info);
    wr_be16(b + 3u, 0u);
    wr_be64(b + 5u, replay);
    memcpy(b + 13u, nonce, 32u);
    memcpy(b + 77u, mic, 16u);
    wr_be16(b + 93u, (uint16_t)kdlen);
    if (kdlen > 0u) {
        memcpy(b + 95u, kd, kdlen);
    }
    return total;
}

static void make_msg(bool from_ap, uint16_t key_info, uint64_t replay, uint8_t nonce_base,
                     uint8_t mic_base, const uint8_t *kd, size_t kdlen, uint8_t *frame,
                     size_t *out_len)
{
    uint8_t nonce[32];
    uint8_t mic[16];
    fill_bytes(nonce, sizeof nonce, nonce_base);
    fill_bytes(mic, sizeof mic, mic_base);
    *out_len = build_key_frame(frame, 512u, from_ap, false, key_info, replay, nonce, mic, kd,
                               kdlen);
}

static void test_parse_m1_with_pmkid(void)
{
    uint8_t pmkid[16];
    fill_bytes(pmkid, sizeof pmkid, 0xA0);
    uint8_t kde[22];
    size_t kdlen = make_pmkid_kde(kde, pmkid);
    uint8_t frame[512];
    size_t len = 0u;
    make_msg(true, 0x008Au, 0x0000000000000001ULL, 0x10u, 0x00u, kde, kdlen, frame, &len);

    eapol_key_t k;
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(frame, len, &k));
    TEST_ASSERT_EQUAL(EAPOL_MSG_M1, k.msg);
    TEST_ASSERT_EQUAL_STRING("M1", eapol_msg_str(k.msg));
    TEST_ASSERT_EQUAL_UINT8(0x02u, k.descriptor_type);
    TEST_ASSERT_EQUAL_UINT16(0x008Au, k.key_info);
    TEST_ASSERT_EQUAL_UINT64(1u, k.replay_counter);
    TEST_ASSERT_FALSE(k.has_mic);
    uint8_t want_nonce[32];
    fill_bytes(want_nonce, sizeof want_nonce, 0x10u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_nonce, k.nonce, 32u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ap, k.ap, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_sta, k.sta, 6u);
    TEST_ASSERT_TRUE(k.has_pmkid);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pmkid, k.pmkid, 16u);
    TEST_ASSERT_EQUAL_size_t(4u + 95u + kdlen, k.eapol_len);
    TEST_ASSERT_EQUAL_PTR(frame + 24u + 8u, k.eapol);
    TEST_ASSERT_EQUAL_UINT8(0x02u, k.eapol[0]);
    TEST_ASSERT_EQUAL_UINT8(0x02u, k.eapol[1]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, k.eapol[2]);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)(95u + kdlen), k.eapol[3]);
    TEST_ASSERT_EQUAL_size_t(kdlen, k.key_data_len);
    TEST_ASSERT_EQUAL_MEMORY(kde, k.key_data, kdlen);
}

static void test_parse_m1_without_pmkid(void)
{
    uint8_t frame[512];
    size_t len = 0u;
    make_msg(true, 0x008Au, 0x1122334455667788ULL, 0x20u, 0x00u, NULL, 0u, frame, &len);
    eapol_key_t k;
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(frame, len, &k));
    TEST_ASSERT_EQUAL(EAPOL_MSG_M1, k.msg);
    TEST_ASSERT_FALSE(k.has_pmkid);
    TEST_ASSERT_EQUAL_UINT64(0x1122334455667788ULL, k.replay_counter);
    TEST_ASSERT_EQUAL_size_t(0u, k.key_data_len);
    /* A non-PMKID vendor KDE or zeroed PMKID type must not match. */
    uint8_t bad_kd[22] = {0xDD, 0x14, 0x00, 0x0F, 0xAC, 0x03};
    make_msg(true, 0x008Au, 1u, 0x20u, 0x00u, bad_kd, sizeof bad_kd, frame, &len);
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(frame, len, &k));
    TEST_ASSERT_FALSE(k.has_pmkid);
}

static void test_parse_m2_m3_m4_and_qos(void)
{
    uint8_t frame[512];
    size_t len = 0u;
    eapol_key_t k;
    uint8_t mic[16];
    uint8_t nonce[32];

    /* M2: STA -> AP (ToDS), MIC set, no install/secure. */
    make_msg(false, 0x010Au, 0x0000000000000002ULL, 0x30u, 0x40u, NULL, 0u, frame, &len);
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(frame, len, &k));
    TEST_ASSERT_EQUAL(EAPOL_MSG_M2, k.msg);
    TEST_ASSERT_EQUAL_STRING("M2", eapol_msg_str(k.msg));
    TEST_ASSERT_TRUE(k.has_mic);
    fill_bytes(mic, sizeof mic, 0x40u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(mic, k.mic, 16u);
    fill_bytes(nonce, sizeof nonce, 0x30u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(nonce, k.nonce, 32u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ap, k.ap, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_sta, k.sta, 6u);

    /* M3: AP -> STA, ACK+MIC+Install+Secure (encrypted key data bit too). */
    make_msg(true, 0x13CAu, 0x0000000000000002ULL, 0x50u, 0x60u, NULL, 0u, frame, &len);
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(frame, len, &k));
    TEST_ASSERT_EQUAL(EAPOL_MSG_M3, k.msg);
    TEST_ASSERT_EQUAL_STRING("M3", eapol_msg_str(k.msg));
    TEST_ASSERT_TRUE(k.has_mic);
    fill_bytes(nonce, sizeof nonce, 0x50u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(nonce, k.nonce, 32u);

    /* M4: STA -> AP, MIC+Secure, no install/ack. */
    make_msg(false, 0x030Au, 0x0000000000000002ULL, 0x70u, 0x80u, NULL, 0u, frame, &len);
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(frame, len, &k));
    TEST_ASSERT_EQUAL(EAPOL_MSG_M4, k.msg);
    TEST_ASSERT_EQUAL_STRING("M4", eapol_msg_str(k.msg));
    TEST_ASSERT_TRUE(k.has_mic);

    /* QoS Data frame (subtype 8) with its 2-octet QoS control. */
    fill_bytes(nonce, sizeof nonce, 0x30u);
    fill_bytes(mic, sizeof mic, 0x40u);
    len = build_key_frame(frame, sizeof frame, false, true, 0x010Au, 3u, nonce, mic, NULL, 0u);
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(frame, len, &k));
    TEST_ASSERT_EQUAL(EAPOL_MSG_M2, k.msg);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ap, k.ap, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_sta, k.sta, 6u);
    TEST_ASSERT_EQUAL_UINT8(0x02u, k.eapol[0]);

    /* Unknown bit combination parses but is not one of the four messages. */
    make_msg(true, 0x000Au, 5u, 0x10u, 0x00u, NULL, 0u, frame, &len);
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(frame, len, &k));
    TEST_ASSERT_EQUAL(EAPOL_MSG_UNKNOWN, k.msg);
    TEST_ASSERT_EQUAL_STRING("?", eapol_msg_str(k.msg));
}

static void test_survey_ssid_lookup(void)
{
    wifi_survey_t s;
    survey_init(&s);
    s.ap_count = 1u;
    wifi_ap_t *ap = &s.aps[0];
    memcpy(ap->bssid, k_ap, 6u);
    memcpy(ap->ssid, "AKN-Test", 8u);
    ap->ssid_len = 8u;
    ap->has_aps_fields = true;
    ap->channel = 6u;
    uint8_t ssid[32];
    uint8_t len = 0u;
    TEST_ASSERT_TRUE(eapol_survey_ssid(&s, k_ap, ssid, &len));
    TEST_ASSERT_EQUAL_UINT8(8u, len);
    TEST_ASSERT_EQUAL_MEMORY("AKN-Test", ssid, 8u);
    TEST_ASSERT_FALSE(eapol_survey_ssid(&s, k_sta, ssid, &len));
    ap->hidden = true;
    TEST_ASSERT_FALSE(eapol_survey_ssid(&s, k_ap, ssid, &len));
    TEST_ASSERT_FALSE(eapol_survey_ssid(NULL, k_ap, ssid, &len));
    TEST_ASSERT_FALSE(eapol_survey_ssid(&s, k_ap, NULL, &len));
}

static void test_skips_non_eapol_and_wpa3_sae(void)
{
    uint8_t frame[512];
    size_t len = 0u;
    eapol_key_t k;

    /* WPA3/SAE authentication is a management frame (type 0). */
    uint8_t auth[30] = {0xB0, 0x00, 0x00, 0x00};
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, eapol_parse_frame(auth, sizeof auth, &k));

    /* Protected/encrypted data frame (Protected bit set). */
    make_msg(true, 0x008Au, 1u, 0x10u, 0x00u, NULL, 0u, frame, &len);
    frame[1] |= 0x40u; /* Protected bit 14 */
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, eapol_parse_frame(frame, len, &k));
    frame[1] &= (uint8_t)~0x40u;

    /* Both ToDS and FromDS (WDS): no unique AP/STA pair. */
    frame[1] |= 0x01u; /* FromDS already set: now 0x03 */
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, eapol_parse_frame(frame, len, &k));
    frame[1] &= (uint8_t)~0x01u;

    /* Non-EAPOL LLC payload. */
    frame[24u + 6u] = 0x08u; /* IPv4 ethertype instead of 0x888E */
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, eapol_parse_frame(frame, len, &k));
    frame[24u + 6u] = 0x88u;

    /* EAPOL type 0 (EAPOL-Start), not EAPOL-Key. */
    frame[24u + 8u + 1u] = 0x01u;
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, eapol_parse_frame(frame, len, &k));
    frame[24u + 8u + 1u] = 0x02u;

    /* Descriptor type 0xFE (legacy WPA), skipped. */
    frame[24u + 8u + 4u] = 0xFEu;
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, eapol_parse_frame(frame, len, &k));
}

static void test_truncated_and_malformed_frames(void)
{
    uint8_t frame[512];
    size_t len = 0u;
    eapol_key_t k;
    make_msg(true, 0x008Au, 1u, 0x10u, 0x00u, NULL, 0u, frame, &len);

    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, eapol_parse_frame(NULL, len, &k));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, eapol_parse_frame(frame, len, NULL));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, eapol_parse_frame(frame, 10u, &k));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, eapol_parse_frame(frame, 30u, &k)); /* cut LLC/hdr */

    /* Frame cut one byte before the declared EAPOL end. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, eapol_parse_frame(frame, len - 1u, &k));

    /* Declared EAPOL body shorter than the fixed EAPOL-Key fields. */
    uint8_t copy[512];
    memcpy(copy, frame, len);
    wr_be16(copy + 24u + 8u + 2u, 94u);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, eapol_parse_frame(copy, len, &k));

    /* Key Data length past the EAPOL body. */
    memcpy(copy, frame, len);
    uint8_t *body = copy + 24u + 8u + 4u;
    wr_be16(body + 93u, 100u);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, eapol_parse_frame(copy, len, &k));

    /* Valid but larger than EAPOL_MAX_LEN. */
    memcpy(copy, frame, len);
    wr_be16(copy + 24u + 8u + 2u, (uint16_t)(EAPOL_MAX_LEN)); /* 4 + body > max */
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, eapol_parse_frame(copy, len, &k));
}

static void test_handshake_pairs_and_peer_reset(void)
{
    uint8_t f1[512];
    uint8_t f2[512];
    uint8_t f3[512];
    uint8_t f4[512];
    size_t l1 = 0u, l2 = 0u, l3 = 0u, l4 = 0u;
    make_msg(true, 0x008Au, 1u, 0x10u, 0x00u, NULL, 0u, f1, &l1);
    make_msg(false, 0x010Au, 1u, 0x30u, 0x40u, NULL, 0u, f2, &l2);
    make_msg(true, 0x13CAu, 2u, 0x50u, 0x60u, NULL, 0u, f3, &l3);
    make_msg(false, 0x030Au, 2u, 0x70u, 0x80u, NULL, 0u, f4, &l4);
    eapol_key_t k1, k2, k3, k4;
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(f1, l1, &k1));
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(f2, l2, &k2));
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(f3, l3, &k3));
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(f4, l4, &k4));

    /* M1 + M2 -> message_pair 0x00, ANonce M1, MIC/EAPOL M2. */
    eapol_handshake_t h;
    eapol_handshake_init(&h);
    TEST_ASSERT_FALSE(eapol_handshake_ready(&h));
    TEST_ASSERT_TRUE(eapol_handshake_add(&h, &k1));
    TEST_ASSERT_FALSE(eapol_handshake_ready(&h));
    TEST_ASSERT_TRUE(eapol_handshake_add(&h, &k2));
    TEST_ASSERT_TRUE(eapol_handshake_ready(&h));
    eapol_pair_t p;
    TEST_ASSERT_TRUE(eapol_handshake_export(&h, &p));
    TEST_ASSERT_EQUAL_UINT8(0u, p.message_pair);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k1.nonce, p.anonce, 32u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k2.mic, p.mic, 16u);
    TEST_ASSERT_EQUAL_size_t(k2.eapol_len, p.eapol_len);
    TEST_ASSERT_EQUAL_MEMORY(k2.eapol, p.eapol, k2.eapol_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ap, p.ap, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_sta, p.sta, 6u);

    /* M1 + M4 -> 0x01. */
    eapol_handshake_init(&h);
    TEST_ASSERT_TRUE(eapol_handshake_add(&h, &k1));
    TEST_ASSERT_TRUE(eapol_handshake_add(&h, &k4));
    TEST_ASSERT_TRUE(eapol_handshake_export(&h, &p));
    TEST_ASSERT_EQUAL_UINT8(1u, p.message_pair);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k1.nonce, p.anonce, 32u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k4.mic, p.mic, 16u);
    TEST_ASSERT_EQUAL_MEMORY(k4.eapol, p.eapol, k4.eapol_len);

    /* M2 + M3 -> 0x02, ANonce from M3, EAPOL/MIC from M2. */
    eapol_handshake_init(&h);
    TEST_ASSERT_TRUE(eapol_handshake_add(&h, &k2));
    TEST_ASSERT_TRUE(eapol_handshake_add(&h, &k3));
    TEST_ASSERT_TRUE(eapol_handshake_export(&h, &p));
    TEST_ASSERT_EQUAL_UINT8(2u, p.message_pair);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k3.nonce, p.anonce, 32u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k2.mic, p.mic, 16u);
    TEST_ASSERT_EQUAL_MEMORY(k2.eapol, p.eapol, k2.eapol_len);

    /* M3 + M4 -> 0x03. */
    eapol_handshake_init(&h);
    TEST_ASSERT_TRUE(eapol_handshake_add(&h, &k3));
    TEST_ASSERT_TRUE(eapol_handshake_add(&h, &k4));
    TEST_ASSERT_TRUE(eapol_handshake_export(&h, &p));
    TEST_ASSERT_EQUAL_UINT8(3u, p.message_pair);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k3.nonce, p.anonce, 32u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k4.mic, p.mic, 16u);

    /* A different supplicant resets the pairing so messages never cross. */
    eapol_handshake_init(&h);
    TEST_ASSERT_TRUE(eapol_handshake_add(&h, &k1));
    uint8_t other[512];
    memcpy(other, f2, l2);
    memcpy(other + 10u, k_other_sta, 6u); /* ToDS: addr2 is SA/STA */
    eapol_key_t ko;
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(other, l2, &ko));
    TEST_ASSERT_TRUE(eapol_handshake_add(&h, &ko));
    TEST_ASSERT_FALSE(eapol_handshake_ready(&h));

    /* Exports and adds reject bad pointers / unknown messages. */
    TEST_ASSERT_FALSE(eapol_handshake_add(NULL, &k1));
    TEST_ASSERT_FALSE(eapol_handshake_add(&h, NULL));
    eapol_key_t unk;
    TEST_ASSERT_EQUAL(AKN_OK, eapol_parse_frame(f1, l1, &unk));
    unk.msg = EAPOL_MSG_UNKNOWN;
    TEST_ASSERT_FALSE(eapol_handshake_add(&h, &unk));
    TEST_ASSERT_FALSE(eapol_handshake_export(NULL, &p));
    TEST_ASSERT_FALSE(eapol_handshake_export(&h, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_parse_m1_with_pmkid);
    RUN_TEST(test_parse_m1_without_pmkid);
    RUN_TEST(test_parse_m2_m3_m4_and_qos);
    RUN_TEST(test_survey_ssid_lookup);
    RUN_TEST(test_skips_non_eapol_and_wpa3_sae);
    RUN_TEST(test_truncated_and_malformed_frames);
    RUN_TEST(test_handshake_pairs_and_peer_reset);
    return UNITY_END();
}
