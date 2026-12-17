/*
 * test_ui_wifi_pmkid.c — the real Wi-Fi PMKID / 4-way handshake capture app on
 * the host UI test port at the 240x240 panel (TASKS.md AKN-0009, ADR-0060):
 * survey target/channel/mode/trigger setup, confirmation text with the
 * single-radio note and PMF warning, passive capture from the pinned ring,
 * bounded trigger with the wrapped deauth controller and monitor RX, hashcat
 * 22000 + PCAP export with read-back, storage busy error, user/timeout/error
 * stops, app exit while running and a no-identifier log scan.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_input.h"
#include "akn_storage.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "eapol_core.h"
#include "pcap_writer.h"
#include "survey.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "ui_port_wifi.h"
#include "ui_port_wifi_attack.h"
#include "unity.h"
#include "wpa22000.h"

extern const akn_app_t app_wifi_pmkid;
static const akn_app_t *const k_apps[] = {&app_wifi_pmkid};
static bool s_inited;

static const uint8_t k_ap[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_sta[6] = {0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB};
static const uint8_t k_ap2[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x66};

void setUp(void) {}

void tearDown(void)
{
    (void)akn_ui_pop_to_root();
}

static void frame(void)
{
    akn_ui_tick();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    frame();
}

static void publish_tick(uint64_t now_us)
{
    hal_host_set_now_us(now_us);
    const akn_event_t tick = {.type = AKN_EVT_TICK};
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&tick));
    frame();
}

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

static void hex_encode(const uint8_t *data, size_t len, char *out)
{
    static const char k_hex[] = "0123456789abcdef";
    for (size_t i = 0u; i < len; i++) {
        out[i * 2u] = k_hex[(data[i] >> 4) & 0x0Fu];
        out[i * 2u + 1u] = k_hex[data[i] & 0x0Fu];
    }
    out[len * 2u] = '\0';
}

static size_t make_pmkid_kde(uint8_t *out, uint8_t base)
{
    out[0] = 0xDD;
    out[1] = 0x14;
    out[2] = 0x00;
    out[3] = 0x0F;
    out[4] = 0xAC;
    out[5] = 0x04;
    fill_bytes(out + 6u, 16u, base);
    return 22u;
}

static size_t build_key_frame(bool from_ap, uint16_t key_info, uint64_t replay, uint8_t nonce_base,
                              uint8_t mic_base, const uint8_t *kd, size_t kdlen, uint8_t *out,
                              size_t cap)
{
    size_t hdr = 24u;
    size_t body = 95u + kdlen;
    size_t total = hdr + EAPOL_LLC_SNAP_LEN + EAPOL_HDR_LEN + body;
    TEST_ASSERT_TRUE(total <= cap);
    memset(out, 0, total);
    out[0] = 0x08u;
    out[1] = from_ap ? 0x02u : 0x01u;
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
    eapol[0] = 0x02u;
    eapol[1] = 0x02u;
    wr_be16(eapol + 2u, (uint16_t)body);
    uint8_t *b = eapol + 4u;
    b[0] = 0x02u;
    wr_be16(b + 1u, key_info);
    wr_be64(b + 5u, replay);
    uint8_t nonce[32];
    uint8_t mic[16];
    fill_bytes(nonce, sizeof nonce, nonce_base);
    fill_bytes(mic, sizeof mic, mic_base);
    memcpy(b + 13u, nonce, 32u);
    memcpy(b + 77u, mic, 16u);
    wr_be16(b + 93u, (uint16_t)kdlen);
    if (kdlen > 0u) {
        memcpy(b + 95u, kd, kdlen);
    }
    return total;
}

/* M1 carrying a PMKID KDE (nonce 0x10.., PMKID 0xA0..). */
static size_t make_m1_pmkid(uint8_t *out, size_t cap)
{
    uint8_t kde[22];
    size_t kdlen = make_pmkid_kde(kde, 0xA0u);
    return build_key_frame(true, 0x008Au, 1u, 0x10u, 0x00u, kde, kdlen, out, cap);
}

/* M1 without PMKID (nonce 0x10..) for the handshake pair. */
static size_t make_m1_plain(uint8_t *out, size_t cap)
{
    return build_key_frame(true, 0x008Au, 1u, 0x10u, 0x00u, NULL, 0u, out, cap);
}

/* M2 from STA (nonce 0x30.., MIC 0x40..). */
static size_t make_m2(uint8_t *out, size_t cap)
{
    return build_key_frame(false, 0x010Au, 1u, 0x30u, 0x40u, NULL, 0u, out, cap);
}

static void set_survey_two(void)
{
    wifi_survey_t s;
    survey_init(&s);
    s.ap_count = 2u;
    memcpy(s.aps[0].bssid, k_ap, 6u);
    memcpy(s.aps[0].ssid, "AKN-Test", 8u);
    s.aps[0].ssid_len = 8u;
    s.aps[0].channel = 6u;
    s.aps[0].has_aps_fields = true;
    s.aps[0].client_count = 1u;
    memcpy(s.aps[0].clients[0], k_sta, 6u);
    memcpy(s.aps[1].bssid, k_ap2, 6u);
    memcpy(s.aps[1].ssid, "CafeNet", 7u);
    s.aps[1].ssid_len = 7u;
    s.aps[1].channel = 11u;
    s.aps[1].has_aps_fields = true;
    ui_port_wifi_set_survey(&s);
}

static void begin(void)
{
    if (!s_inited) {
        ui_port_narrow_begin();
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
        s_inited = true;
    }
    hal_host_set_now_us(0);
    ui_port_wifi_reset();
    ui_port_wifi_attack_reset();
    ui_port_worker_inline(true);
    ui_port_storage_clear_files();
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    ui_port_reset_records();
    set_survey_two();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("pmkid"));
    frame();
}

static void assert_setup_footer(void)
{
    ui_port_narrow_assert_text("footer", &gfx_font_mono10, AKN_THEME_TEXT_X, 216,
                               "single radio: no AP mode", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("footer", &gfx_font_mono10, AKN_THEME_TEXT_X, 228,
                               "cracking is a PC task", AKN_THEME_FG, AKN_THEME_BG);
}

static void read_file(const char *name, uint8_t *buf, size_t cap, size_t *out_len)
{
    akn_file_t *f = NULL;
    TEST_ASSERT_EQUAL(AKN_OK, akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_READ, &f));
    size_t total = 0u;
    while (total < cap) {
        size_t got = 0u;
        TEST_ASSERT_EQUAL(AKN_OK, akn_storage_read(f, buf + total, cap - total, &got));
        if (got == 0u) {
            break;
        }
        total += got;
    }
    (void)akn_storage_close(f);
    *out_len = total;
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void assert_pcap(const char *name, const uint8_t *const *frames, const size_t *lens,
                        size_t count)
{
    uint8_t buf[1024];
    size_t len = 0u;
    read_file(name, buf, sizeof buf, &len);
    size_t expected = PCAP_GLOBAL_HEADER_LEN;
    for (size_t i = 0u; i < count; i++) {
        expected += PCAP_PACKET_HEADER_LEN + lens[i];
    }
    TEST_ASSERT_EQUAL_size_t(expected, len);
    static const uint8_t k_gh[] = {
        0xD4, 0xC3, 0xB2, 0xA1, 0x02, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x2A, 0x09, 0x00, 0x00, 0x69, 0x00, 0x00, 0x00,
    };
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_gh, buf, sizeof k_gh);
    size_t off = PCAP_GLOBAL_HEADER_LEN;
    for (size_t i = 0u; i < count; i++) {
        TEST_ASSERT_EQUAL_UINT32((uint32_t)lens[i], rd_le32(buf + off + 8u));
        TEST_ASSERT_EQUAL_UINT32((uint32_t)lens[i], rd_le32(buf + off + 12u));
        TEST_ASSERT_EQUAL_UINT8_ARRAY(frames[i], buf + off + PCAP_PACKET_HEADER_LEN, lens[i]);
        off += PCAP_PACKET_HEADER_LEN + lens[i];
    }
}

static void assert_no_identifiers_in_log(void)
{
    static const char *const bad[] = {"AKN-Test", "CafeNet", "00:11", "001122", "667788",
                                      "a0a1a2", "414b4e", "404142"};
    for (size_t i = 0u; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        for (size_t k = 0u; k < sizeof bad / sizeof bad[0]; k++) {
            TEST_ASSERT_NULL_MESSAGE(strstr(line, bad[k]), line);
        }
    }
}

static void go_start_row(void)
{
    press(AKN_KEY_UP); /* row 0 wraps to row 4 (Start capture) */
}

static void test_setup_options_passive_pmkid_export(void)
{
    begin();
    ui_port_narrow_assert_inside("setup", true);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Target", "AKN-Test", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 6", false, false);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Mode", "Passive", false, false);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Trigger", "-", false, false);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Start capture", "OK", false, false);
    assert_setup_footer();

    /* Target cycles the survey APs and adopts their channel. */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Target", "CafeNet", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 11", false, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Target", "AKN-Test", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 6", false, false);

    /* Channel wraps 1..14. */
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 6", true, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 5", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 6", true, false);

    /* Mode toggles; trigger duration cycles 1/2/3 s and is inert in passive. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Mode", "Trigger", true, false);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Trigger", "2s", false, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Trigger", "3s", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Trigger", "1s", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Trigger", "2s", true, false);
    press(AKN_KEY_UP);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Mode", "Passive", true, false);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Trigger", "-", false, false);

    /* Passive confirmation names SSID/channel/BSSID and the honest lines. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Start capture", "OK", true, false);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm", "Start capture?",
        "SSID AKN-Test ch=6\nBSSID 00:11:22:33:44:55\npassive capture (no TX)\n"
        "same radio: no AP mode",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_BACK); /* cancel */
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: start cancelled"));
    TEST_ASSERT_EQUAL_UINT8(0u, ui_port_wifi_pinned_channel());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());

    /* Confirm: passive uses the pinned survey receiver, no attack port. */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm", "Start capture?",
        "SSID AKN-Test ch=6\nBSSID 00:11:22:33:44:55\npassive capture (no TX)\n"
        "same radio: no AP mode",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);
    TEST_ASSERT_EQUAL_UINT8(6u, ui_port_wifi_pinned_channel());
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_wifi_attack_opens());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_starts());
    TEST_ASSERT_EQUAL_INT(0, ui_port_wifi_stops());
    ui_port_narrow_assert_inside("running", true);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "CAPTURE ch=6 passive", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "SSID AKN-Test", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "BSSID 00:11:22:33:44:55", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "frames 0 eapol 0", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68, "type -",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80, "path -",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "BACK stops now", AKN_THEME_FG, AKN_THEME_BG);
    assert_setup_footer();

    /* Inject M1 with a PMKID on the pinned ring: capture completes and saves. */
    uint8_t f1[256];
    size_t l1 = make_m1_pmkid(f1, sizeof f1);
    TEST_ASSERT_EQUAL(AKN_OK, ui_port_wifi_ring_push(f1, l1, -42, 6u, 1000000u));
    publish_tick(1000000u);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT8(0u, ui_port_wifi_pinned_channel());
    ui_port_narrow_assert_inside("stopped", true);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "CAPTURE stopped", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "STOPPED: captured", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "SSID AKN-Test", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "BSSID 00:11:22:33:44:55", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "frames 1 eapol 1", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "type PMKID", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "path captures/", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "AKN-Test_4455_pmkid_0001.22000", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 116,
                               "cracking is a PC task", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 128,
                               "OK/BACK: setup", AKN_THEME_FG, AKN_THEME_BG);
    assert_setup_footer();

    /* Exact hashcat 22000 line + newline. */
    TEST_ASSERT_EQUAL_STRING(
        "WPA*01*a0a1a2a3a4a5a6a7a8a9aaabacadaeaf*001122334455*66778899aabb*"
        "414b4e2d54657374***\n",
        ui_port_storage_file("AKN-Test_4455_pmkid_0001.22000"));
    TEST_ASSERT_NOT_NULL(ui_port_storage_file("AKN-Test_4455_pmkid_0001.pcap"));
    const uint8_t *frames1[] = {f1};
    const size_t lens1[] = {l1};
    assert_pcap("AKN-Test_4455_pmkid_0001.pcap", frames1, lens1, 1u);
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: saved type=pmkid read back match"));
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: stop reason=captured frames=1 eapol=1"));

    /* Back to setup keeps the survey service; leaving the app stops it. */
    press(AKN_KEY_BACK);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Target", "AKN-Test", true, false);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: closed"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_starts());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops());
    assert_no_identifiers_in_log();
}

static void test_passive_user_stop_and_exit_while_running(void)
{
    begin();
    go_start_row();
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT8(6u, ui_port_wifi_pinned_channel());

    /* BACK stops a passive capture immediately (no file written). */
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT8(0u, ui_port_wifi_pinned_channel());
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "STOPPED: user", AKN_THEME_FG, AKN_THEME_BG);
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: stop reason=user frames=0 eapol=0"));
    press(AKN_KEY_BACK); /* stopped -> setup (row resets to Target) */
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Target", "AKN-Test", true, false);

    /* Start again and leave the app while running: on_stop closes and unpins. */
    go_start_row();
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_pop_to_root());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT8(0u, ui_port_wifi_pinned_channel());
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: stop reason=user"));
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: closed"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops());
    assert_no_identifiers_in_log();
}

static void test_trigger_handshake_export(void)
{
    begin();
    press(AKN_KEY_DOWN);  /* Channel */
    press(AKN_KEY_DOWN);  /* Mode */
    press(AKN_KEY_RIGHT); /* Trigger */
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Mode", "Trigger", true, false);
    press(AKN_KEY_DOWN);  /* Trigger duration row */
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Trigger", "2s", true, false);
    press(AKN_KEY_DOWN);  /* Start capture */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm", "Start capture?",
        "SSID AKN-Test ch=6\nBSSID 00:11:22:33:44:55\nbounded deauth 2s client\n"
        "WPA3/802.11w PMF blocks deauth\nsame radio: no AP mode",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_BACK);
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_wifi_attack_opens());
    TEST_ASSERT_EQUAL_INT(0, ui_port_wifi_stops());
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: start cancelled"));

    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm", "Start capture?",
        "SSID AKN-Test ch=6\nBSSID 00:11:22:33:44:55\nbounded deauth 2s client\n"
        "WPA3/802.11w PMF blocks deauth\nsame radio: no AP mode",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_attack_opens());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_monitor_on());
    TEST_ASSERT_EQUAL_UINT8(6u, ui_port_wifi_attack_channel());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops()); /* single radio: survey yields */
    TEST_ASSERT_TRUE(ui_port_wifi_attack_tick_running());
    ui_port_narrow_assert_inside("running", true);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "TRIGGER ch=6 2s", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "SSID AKN-Test", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "BSSID 00:11:22:33:44:55", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "frames 0 eapol 0", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68, "type -",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80, "path -",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "deauth 0/2s", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "TX ok: 0  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 116,
                               "BACK stops now", AKN_THEME_FG, AKN_THEME_BG);
    assert_setup_footer();

    /* First tick sends the targeted deauth: addr1 client, addr2/3 BSSID, reason 7. */
    publish_tick(1000000u);
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_attack_tx_count());
    TEST_ASSERT_EQUAL_size_t(26u, ui_port_wifi_attack_last_len());
    const uint8_t *frame = ui_port_wifi_attack_last_frame();
    TEST_ASSERT_EQUAL_UINT8(0xC0u, frame[0]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, frame[1]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_sta, frame + 4u, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ap, frame + 10u, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ap, frame + 16u, 6u);
    TEST_ASSERT_EQUAL_UINT8(0x07u, frame[24]);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "deauth 1/2s", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "TX ok: 1  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* Inject M1 (no PMKID) + M2: handshake pairs and exports. */
    uint8_t f1[256];
    uint8_t f2[256];
    size_t l1 = make_m1_plain(f1, sizeof f1);
    size_t l2 = make_m2(f2, sizeof f2);
    ui_port_wifi_attack_rx_push(f1, l1, -40, 6u, 1000100u);
    ui_port_wifi_attack_rx_push(f2, l2, -41, 6u, 1000200u);
    publish_tick(1100000u);

    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_attack_closes());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "STOPPED: captured", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "frames 2 eapol 2", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "type handshake", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "path captures/", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "AKN-Test_4455_hs_0001.22000", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 116,
                               "TX ok: 1  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* Exact WPA*02 line: MIC M2, AP/STA, ESSID hex, ANonce M1, M2 EAPOL, pair 00. */
    char mic_hex[33];
    char anonce_hex[65];
    char eapol_hex[2u * 256u + 1u];
    uint8_t want_mic[16];
    uint8_t want_anonce[32];
    fill_bytes(want_mic, sizeof want_mic, 0x40u);
    fill_bytes(want_anonce, sizeof want_anonce, 0x10u);
    hex_encode(want_mic, sizeof want_mic, mic_hex);
    hex_encode(want_anonce, sizeof want_anonce, anonce_hex);
    hex_encode(f2 + 32u, 4u + 95u, eapol_hex);
    char expected[WPA22000_LINE_MAX];
    (void)snprintf(expected, sizeof expected,
                   "WPA*02*%s*001122334455*66778899aabb*414b4e2d54657374*%s*%s*00\n", mic_hex,
                   anonce_hex, eapol_hex);
    TEST_ASSERT_EQUAL_STRING(expected, ui_port_storage_file("AKN-Test_4455_hs_0001.22000"));
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: saved type=hs read back match"));
    const uint8_t *frames2[] = {f1, f2};
    const size_t lens2[] = {l1, l2};
    assert_pcap("AKN-Test_4455_hs_0001.pcap", frames2, lens2, 2u);

    /* Return to setup restarts the survey service (single radio free again). */
    press(AKN_KEY_BACK);
    TEST_ASSERT_EQUAL_INT(2, ui_port_wifi_starts());
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Target", "AKN-Test", true, false);
    press(AKN_KEY_BACK);
    TEST_ASSERT_EQUAL_INT(2, ui_port_wifi_stops());
    assert_no_identifiers_in_log();
}

static void test_trigger_broadcast_and_timeout_done(void)
{
    begin();
    press(AKN_KEY_RIGHT); /* target CafeNet, ch 11, no known client */
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Target", "CafeNet", true, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT); /* Trigger */
    press(AKN_KEY_DOWN);  /* Trigger row */
    press(AKN_KEY_DOWN);  /* Start */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm", "Start capture?",
        "SSID CafeNet ch=11\nBSSID 00:11:22:33:44:66\nbounded deauth 2s bcast\n"
        "WPA3/802.11w PMF blocks deauth\nsame radio: no AP mode",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);
    TEST_ASSERT_EQUAL_UINT8(11u, ui_port_wifi_attack_channel());

    /* First tick: broadcast deauth (Address 1 = FF:FF:FF:FF:FF:FF). */
    publish_tick(250000u);
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_attack_tx_count());
    const uint8_t *frame = ui_port_wifi_attack_last_frame();
    static const uint8_t kBcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(kBcast, frame + 4u, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ap2, frame + 10u, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ap2, frame + 16u, 6u);

    /* Past the 2 s duration: trigger done, then a 3 s grace listening window. */
    publish_tick(2250000u);
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_tick_running());
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "TX ok: 1  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "BACK stops now", AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(5250000u);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_attack_closes());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "STOPPED: no handshake", AKN_THEME_FG, AKN_THEME_BG);
    /* No capture file was written. */
    TEST_ASSERT_NULL(ui_port_storage_file("CafeNet_4466_hs_0001.22000"));
}

static void test_trigger_open_failure_and_exit_while_running(void)
{
    begin();
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_wifi_attack_fail_open(AKN_ERR_IO);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("alert", "Capture error", "radio error: I/O error",
                                 "OK: close");
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_wifi_attack_opens());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: radio open failed"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops());
    press(AKN_KEY_OK); /* close alert */
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: closed"));
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_wifi_attack_closes());

    /* Fresh run: leaving the app mid-trigger stops the burst and closes the radio. */
    begin();
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_pop_to_root());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_attack_closes());
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: stop reason=user"));
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: closed"));
    assert_no_identifiers_in_log();
}

static void test_storage_exported_error_path(void)
{
    begin();
    ui_port_storage_set(AKN_STORAGE_EXPORTED, 0u, 0u);
    go_start_row();
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    uint8_t f1[256];
    size_t l1 = make_m1_pmkid(f1, sizeof f1);
    TEST_ASSERT_EQUAL(AKN_OK, ui_port_wifi_ring_push(f1, l1, -42, 6u, 1000000u));
    publish_tick(1000000u);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_NULL(ui_port_storage_file("AKN-Test_4455_pmkid_0001.22000"));
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: save failed: Busy"));
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "type PMKID", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "save err: Busy", AKN_THEME_ERROR, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "cracking is a PC task", AKN_THEME_FG, AKN_THEME_BG);
    assert_no_identifiers_in_log();
}

static void test_no_target_ap_refused(void)
{
    begin();
    /* Empty survey: target none and start is refused before any dialog/radio. */
    ui_port_wifi_reset();
    ui_port_wifi_attack_reset();
    wifi_survey_t empty;
    survey_init(&empty);
    ui_port_wifi_set_survey(&empty);
    /* Re-launch to snapshot the empty survey. */
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_pop_to_root());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("pmkid"));
    frame();
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Target", "none", true, false);
    go_start_row();
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("alert", "No target AP", "Run the survey first.", "OK: close");
    press(AKN_KEY_OK);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_starts());
    assert_no_identifiers_in_log();
}

static void test_trigger_tx_failure_warning(void)
{
    begin();
    press(AKN_KEY_DOWN);  /* Channel */
    press(AKN_KEY_DOWN);  /* Mode */
    press(AKN_KEY_RIGHT); /* Trigger */
    press(AKN_KEY_DOWN);  /* Trigger row */
    press(AKN_KEY_DOWN);  /* Start capture */
    press(AKN_KEY_OK);
    ui_port_wifi_attack_fail_tx(AKN_ERR_IO);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_tick_running());
    publish_tick(250000u);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_attack_closes());
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "STOPPED: error", AKN_THEME_ERROR, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "TX ok: 0  err: 1", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 116,
                               "TX failing: I/O error", AKN_THEME_ERROR, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 128,
                               "(radio mode/policy)", AKN_THEME_ERROR, AKN_THEME_BG);
    TEST_ASSERT_TRUE(ui_port_log_contains("pmkid: TX failing: I/O error (radio mode/policy)"));
    assert_no_identifiers_in_log();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_setup_options_passive_pmkid_export);
    RUN_TEST(test_passive_user_stop_and_exit_while_running);
    RUN_TEST(test_trigger_handshake_export);
    RUN_TEST(test_trigger_broadcast_and_timeout_done);
    RUN_TEST(test_trigger_open_failure_and_exit_while_running);
    RUN_TEST(test_trigger_tx_failure_warning);
    RUN_TEST(test_storage_exported_error_path);
    RUN_TEST(test_no_target_ap_refused);
    return UNITY_END();
}
