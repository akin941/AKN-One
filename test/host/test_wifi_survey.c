/*
 * test_wifi_survey.c — Wi-Fi channel/RSSI survey and the capture ring (TASKS.md
 * AKN-1003, ADR-0027): per-channel aggregation, the bounded distinct-BSSID
 * table, the fixed oldest-overwritten ring, and the documented log-line
 * format/parse round-trip. Pure; frames are built directly (the dissector has
 * its own suite).
 */
#include <stdio.h>
#include <string.h>

#include "survey.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

/*
 * Parse a line produced by capture_format back into *r — the round-trip that
 * proves the format is unambiguous. This lives in the test, not in the core:
 * the firmware only writes capture lines to the card, it never reads them back,
 * so a parser is test scaffolding rather than production code.
 */
static akn_err_t parse_line(const char *line, wifi_capture_rec_t *r)
{
    unsigned int ch = 0, ty = 0, sty = 0, seq = 0;
    unsigned int b[6] = {0};
    int rssi = 0;
    int got = sscanf(line, "ch=%u t=%u/%u rssi=%d bssid=%2x:%2x:%2x:%2x:%2x:%2x seq=%u", &ch, &ty,
                     &sty, &rssi, &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &seq);
    if (got != 11) {
        return AKN_ERR_INVALID_ARG;
    }
    if (ch > WIFI_SURVEY_CHANNELS || ty > 3u || sty > 15u || seq > 0xFFFFu || rssi < -128 ||
        rssi > 127) {
        return AKN_ERR_INVALID_ARG;
    }
    r->channel = (uint8_t)ch;
    r->type = (uint8_t)ty;
    r->subtype = (uint8_t)sty;
    r->rssi = (int8_t)rssi;
    for (size_t i = 0; i < 6; i++) {
        r->bssid[i] = (uint8_t)b[i];
    }
    r->seq = (uint16_t)seq;
    return AKN_OK;
}

static const uint8_t k_bssid_a[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_bssid_b[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};

/* A beacon-like frame carrying a DS channel and a BSSID. */
static dot11_frame_t frame_on(uint8_t channel, const uint8_t *bssid)
{
    dot11_frame_t f;
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_MGMT;
    f.subtype = DOT11_MGMT_BEACON;
    f.has_channel = (channel != 0u);
    f.channel = channel;
    f.addr3 = bssid;
    return f;
}

static void test_channel_stats(void)
{
    wifi_survey_t s;
    survey_init(&s);
    dot11_frame_t f = frame_on(6, k_bssid_a);
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -40));
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -50));
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -45));
    const wifi_chan_stat_t *st = &s.chan[6 - 1];
    TEST_ASSERT_EQUAL_UINT32(3, st->frames);
    TEST_ASSERT_EQUAL_INT8(-50, st->rssi_min);
    TEST_ASSERT_EQUAL_INT8(-40, st->rssi_max);
    TEST_ASSERT_EQUAL_INT8(-45, st->rssi_last);
}

static void test_current_channel_fallback(void)
{
    wifi_survey_t s;
    survey_init(&s);
    /* No DS channel, no current channel: rejected, nothing written. */
    dot11_frame_t none = frame_on(0, k_bssid_a);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, survey_add(&s, &none, -30));
    TEST_ASSERT_EQUAL_UINT16(0, s.bssid_count);

    /* The radio hops to 11; a channel-less frame buckets there. */
    survey_set_channel(&s, 11);
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &none, -30));
    TEST_ASSERT_EQUAL_UINT32(1, s.chan[11 - 1].frames);

    /* A frame advertising an out-of-band channel (36) falls back to current (11). */
    dot11_frame_t ch36 = frame_on(36, k_bssid_a);
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &ch36, -33));
    TEST_ASSERT_EQUAL_UINT32(2, s.chan[11 - 1].frames);
}

static void test_distinct_bssids(void)
{
    wifi_survey_t s;
    survey_init(&s);
    dot11_frame_t fa = frame_on(6, k_bssid_a);
    dot11_frame_t fb = frame_on(6, k_bssid_b);
    survey_add(&s, &fa, -40);
    survey_add(&s, &fb, -41);
    survey_add(&s, &fa, -42); /* repeat A */
    TEST_ASSERT_EQUAL_UINT16(2, s.bssid_count);

    /* The table is bounded: more distinct BSSIDs than it holds do not overflow. */
    for (unsigned int i = 0; i < WIFI_SURVEY_MAX_BSSIDS + 8u; i++) {
        uint8_t id[6] = {0x10, 0x20, 0x30, 0x40, (uint8_t)(i >> 8), (uint8_t)i};
        dot11_frame_t f = frame_on(6, id);
        survey_add(&s, &f, -50);
    }
    TEST_ASSERT_EQUAL_UINT16(WIFI_SURVEY_MAX_BSSIDS, s.bssid_count);
}

static void test_capture_ring_overwrites_oldest(void)
{
    wifi_capture_t c;
    capture_init(&c);
    for (unsigned int i = 0; i < WIFI_CAPTURE_RING + 6u; i++) {
        wifi_capture_rec_t r;
        memset(&r, 0, sizeof r);
        r.channel = 6;
        r.seq = (uint16_t)i;
        capture_push(&c, &r);
    }
    TEST_ASSERT_EQUAL_UINT32(WIFI_CAPTURE_RING, capture_len(&c));
    TEST_ASSERT_EQUAL_UINT32(WIFI_CAPTURE_RING + 6u, c.count);
    /* With RING=64 and 70 pushes: slot i%64. The newest (seq 69) is at slot 5,
     * the oldest surviving (seq 6) at slot 6, and slot 0 holds seq 64. */
    TEST_ASSERT_EQUAL_UINT16(WIFI_CAPTURE_RING + 5u, c.rec[5].seq);
    TEST_ASSERT_EQUAL_UINT16(6, c.rec[6].seq);
    TEST_ASSERT_EQUAL_UINT16(WIFI_CAPTURE_RING, c.rec[0].seq);
}

static void test_log_line_round_trip(void)
{
    wifi_capture_rec_t r;
    memset(&r, 0, sizeof r);
    r.channel = 6;
    r.type = 0;
    r.subtype = 8;
    r.rssi = -42;
    memcpy(r.bssid, k_bssid_a, 6);
    r.seq = 256;

    char line[WIFI_CAPTURE_LINE];
    TEST_ASSERT_EQUAL(AKN_OK, capture_format(&r, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("ch=6 t=0/8 rssi=-42 bssid=00:11:22:33:44:55 seq=256", line);

    wifi_capture_rec_t back;
    memset(&back, 0, sizeof back);
    TEST_ASSERT_EQUAL(AKN_OK, parse_line(line, &back));
    TEST_ASSERT_EQUAL_MEMORY(&r, &back, sizeof r);

    /* A too-small buffer is refused, not truncated. */
    char tiny[8];
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, capture_format(&r, tiny, sizeof tiny));
    /* Garbage does not parse. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, parse_line("not a log line", &back));
}

static void test_log_line_extremes(void)
{
    wifi_capture_rec_t r;
    memset(&r, 0, sizeof r);
    r.channel = 14;
    r.type = 3;
    r.subtype = 15;
    r.rssi = -128;
    memset(r.bssid, 0xFF, 6);
    r.seq = 0xFFFFu;

    char line[WIFI_CAPTURE_LINE];
    TEST_ASSERT_EQUAL(AKN_OK, capture_format(&r, line, sizeof line));
    wifi_capture_rec_t back;
    memset(&back, 0, sizeof back);
    TEST_ASSERT_EQUAL(AKN_OK, parse_line(line, &back));
    TEST_ASSERT_EQUAL_MEMORY(&r, &back, sizeof r);
}

/* AKN-1008's detail view: the newest summary for a BSSID, across a wrapped ring. */
static void test_capture_latest(void)
{
    wifi_capture_t c;
    capture_init(&c);
    TEST_ASSERT_NULL(capture_latest(&c, k_bssid_a));
    for (unsigned int i = 0; i < WIFI_CAPTURE_RING + 3u; i++) {
        wifi_capture_rec_t r;
        memset(&r, 0, sizeof r);
        memcpy(r.bssid, (i % 2u) ? k_bssid_b : k_bssid_a, 6);
        r.seq = (uint16_t)i;
        capture_push(&c, &r);
    }
    /* 67 pushes: the newest is seq 66 (even, A); the newest B is seq 65. */
    TEST_ASSERT_EQUAL_UINT16(WIFI_CAPTURE_RING + 2u, capture_latest(&c, k_bssid_a)->seq);
    TEST_ASSERT_EQUAL_UINT16(WIFI_CAPTURE_RING + 1u, capture_latest(&c, k_bssid_b)->seq);
    static const uint8_t k_other[6] = {1, 2, 3, 4, 5, 6};
    TEST_ASSERT_NULL(capture_latest(&c, k_other));
    TEST_ASSERT_NULL(capture_latest(NULL, k_bssid_a));
    TEST_ASSERT_NULL(capture_latest(&c, NULL));
}

/* AKN-0005: the AP table keeps SSID, channel, PHY, first/last seen and audit. */
static void test_ap_details_and_security(void)
{
    static const uint8_t beacon[] = {
        0x80, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55,
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55,
        0x00, 0x10,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x64, 0x00,
        0x11, 0x00, /* capability: Privacy */
        0x00, 0x03, 'A', 'k', 'n',
        0x01, 0x04, 0x82, 0x84, 0x8B, 0x96, /* 1,2,5.5,11 Mbps: 11b */
        0x03, 0x01, 0x06,
        48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00,
        0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0x00, 0x00,
    };
    dot11_frame_t f;
    TEST_ASSERT_EQUAL(AKN_OK, dot11_parse(beacon, sizeof beacon, &f));
    wifi_survey_t s;
    survey_init(&s);
    survey_set_channel(&s, 6);
    TEST_ASSERT_EQUAL(AKN_OK, survey_add_at(&s, &f, -60, 1000u));
    TEST_ASSERT_EQUAL(AKN_OK, survey_add_at(&s, &f, -45, 3500u));
    TEST_ASSERT_EQUAL_size_t(1, survey_ap_count(&s));
    const wifi_ap_t *ap = survey_ap_at(&s, 0);
    TEST_ASSERT_NOT_NULL(ap);
    TEST_ASSERT_EQUAL_MEMORY("Akn", ap->ssid, 3);
    TEST_ASSERT_EQUAL_UINT8(3, ap->ssid_len);
    TEST_ASSERT_FALSE(ap->hidden);
    TEST_ASSERT_EQUAL_UINT8(6, ap->channel);
    TEST_ASSERT_EQUAL_UINT8(WIFI_BAND_24GHZ, ap->band);
    TEST_ASSERT_EQUAL(WIFI_PHY_11B, (wifi_phy_t)ap->phy);
    TEST_ASSERT_EQUAL_UINT32(2, ap->frames);
    TEST_ASSERT_EQUAL_INT8(-45, ap->rssi_last);
    TEST_ASSERT_EQUAL_INT8(-60, ap->rssi_min);
    TEST_ASSERT_EQUAL_INT8(-45, ap->rssi_max);
    TEST_ASSERT_EQUAL_UINT64(1000u, ap->first_seen_us);
    TEST_ASSERT_EQUAL_UINT64(3500u, ap->last_seen_us);
    TEST_ASSERT_TRUE(ap->has_aps_fields);
    TEST_ASSERT_TRUE(ap->sec_valid);
    TEST_ASSERT_TRUE(ap->sec.has_rsn);
    TEST_ASSERT_EQUAL_STRING("WPA2-PSK", sec_audit_security_str(&ap->sec));
    TEST_ASSERT_EQUAL_STRING("absent", sec_audit_pmf_str(&ap->sec));
    TEST_ASSERT_EQUAL_PTR(ap, survey_find_ap(&s, k_bssid_a));
    TEST_ASSERT_NULL(survey_find_ap(&s, k_bssid_b));
    TEST_ASSERT_NULL(survey_ap_at(&s, 1));
    TEST_ASSERT_EQUAL_size_t(0, survey_ap_count(NULL));

    /* A hidden SSID beacon marks the AP hidden; a later non-empty SSID fills it. */
    static const uint8_t hidden[] = {
        0x80, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF,
        0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF,
        0x00, 0x10,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x64, 0x00,
        0x01, 0x00, /* capability: open */
        0x00, 0x00, /* empty SSID */
        0x03, 0x01, 0x0B,
    };
    TEST_ASSERT_EQUAL(AKN_OK, dot11_parse(hidden, sizeof hidden, &f));
    TEST_ASSERT_EQUAL(AKN_OK, survey_add_at(&s, &f, -70, 4000u));
    const wifi_ap_t *h = survey_find_ap(&s, k_bssid_b);
    TEST_ASSERT_NOT_NULL(h);
    TEST_ASSERT_TRUE(h->hidden);
    TEST_ASSERT_EQUAL_UINT8(0, h->ssid_len);
    TEST_ASSERT_TRUE(h->sec_valid);
    TEST_ASSERT_TRUE(h->sec.open);
    TEST_ASSERT_EQUAL_STRING("open", sec_audit_security_str(&h->sec));

    /* An HT-capable beacon reports 11n. */
    uint8_t ht[sizeof beacon + 2u + 26u];
    memcpy(ht, beacon, sizeof beacon);
    ht[sizeof beacon] = DOT11_IE_HT_CAP;
    ht[sizeof beacon + 1u] = 26u;
    memset(ht + sizeof beacon + 2u, 0, 26u);
    ht[15] = 0xAA;
    ht[21] = 0xAA; /* BSSID last octet -> second AP address */
    TEST_ASSERT_EQUAL(AKN_OK, dot11_parse(ht, sizeof ht, &f));
    TEST_ASSERT_EQUAL(AKN_OK, survey_add_at(&s, &f, -50, 5000u));
    static const uint8_t k_bssid_hat[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0xAA};
    const wifi_ap_t *ap2 = survey_find_ap(&s, k_bssid_hat);
    TEST_ASSERT_NOT_NULL(ap2);
    TEST_ASSERT_EQUAL(WIFI_PHY_11N, (wifi_phy_t)ap2->phy);
}

static void test_ap_clients_tracked_bounded(void)
{
    wifi_survey_t s;
    survey_init(&s);
    survey_set_channel(&s, 6);
    static const uint8_t bssid[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    static const uint8_t c1[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
    static const uint8_t c2[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x02};
    static const uint8_t c3[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x03};
    static const uint8_t c4[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x04};
    static const uint8_t c5[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x05};
    static const uint8_t mc[6] = {0x01, 0x00, 0x5E, 0x00, 0x00, 0x01};
    static const uint8_t bc[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

    dot11_frame_t f;
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_MGMT;
    f.subtype = DOT11_MGMT_BEACON;
    f.has_channel = true;
    f.channel = 6;
    f.addr1 = bssid;
    f.addr2 = bssid;
    f.addr3 = bssid;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -50));

    /* A management frame from client to AP (addr1 = BSSID, addr2 = client). */
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_MGMT;
    f.subtype = DOT11_MGMT_ASSOC_REQ;
    f.addr1 = bssid;
    f.addr2 = c1;
    f.addr3 = bssid;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -55));
    static const uint8_t c6[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x06};
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_MGMT;
    f.subtype = DOT11_MGMT_ASSOC_REQ;
    f.addr1 = bssid;
    f.addr2 = c1;
    f.addr3 = bssid;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -55)); /* duplicate, no new slot */
    (void)c6;

    const wifi_ap_t *ap = survey_find_ap(&s, bssid);
    TEST_ASSERT_NOT_NULL(ap);
    TEST_ASSERT_EQUAL_UINT8(1, ap->client_count);
    TEST_ASSERT_EQUAL_MEMORY(c1, ap->clients[0], 6);

    /* From the AP to a client (addr2 = BSSID, addr1 = client). */
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_MGMT;
    f.subtype = DOT11_MGMT_DEAUTH;
    f.addr1 = c2;
    f.addr2 = bssid;
    f.addr3 = bssid;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -60));
    TEST_ASSERT_EQUAL_UINT8(2, ap->client_count);
    TEST_ASSERT_EQUAL_MEMORY(c2, ap->clients[1], 6);

    /* ToDS and FromDS data frames also pair the AP with its client. */
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_DATA;
    f.to_ds = true;
    f.addr1 = bssid;
    f.addr2 = c3;
    f.addr3 = bssid;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -62));
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_DATA;
    f.from_ds = true;
    f.addr1 = c4;
    f.addr2 = bssid;
    f.addr3 = bssid;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -63));
    TEST_ASSERT_EQUAL_UINT8(WIFI_AP_CLIENTS_MAX, ap->client_count);
    TEST_ASSERT_EQUAL_MEMORY(c3, ap->clients[2], 6);
    TEST_ASSERT_EQUAL_MEMORY(c4, ap->clients[3], 6);

    /* Bounded: a fifth client is dropped; group addresses and the BSSID are ignored. */
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_MGMT;
    f.subtype = DOT11_MGMT_ASSOC_REQ;
    f.addr1 = bssid;
    f.addr2 = c5;
    f.addr3 = bssid;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -64));
    TEST_ASSERT_EQUAL_UINT8(WIFI_AP_CLIENTS_MAX, ap->client_count);
    f.addr2 = mc;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -64));
    f.addr2 = bc;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -64));
    f.addr2 = bssid;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add(&s, &f, -64));
    TEST_ASSERT_EQUAL_UINT8(WIFI_AP_CLIENTS_MAX, ap->client_count);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_channel_stats);
    RUN_TEST(test_current_channel_fallback);
    RUN_TEST(test_distinct_bssids);
    RUN_TEST(test_capture_ring_overwrites_oldest);
    RUN_TEST(test_log_line_round_trip);
    RUN_TEST(test_log_line_extremes);
    RUN_TEST(test_capture_latest);
    RUN_TEST(test_ap_details_and_security);
    RUN_TEST(test_ap_clients_tracked_bounded);
    return UNITY_END();
}
