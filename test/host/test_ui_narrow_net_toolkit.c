/*
 * test_ui_narrow_net_toolkit.c — the Network Toolkit app on the 240x240
 * panel (TASKS.md AKN-0016, AKN-1602): connect/editor/dialog, connecting,
 * tools, ping setup/result, ARP list, port scan setup/result, DNS result and
 * the subnet calculator, all drawn inside the panel whole.
 */
#include <stdbool.h>
#include <stddef.h>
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
#include "net_dns_codec.h"
#include "ui_port.h"
#include "ui_port_net_toolkit.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const akn_app_t app_net_toolkit;
static const akn_app_t *const k_apps[] = {&app_net_toolkit};
static bool s_inited;

#define X AKN_THEME_TEXT_X

static void frame(void)
{
    akn_ui_tick();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    frame();
    frame();
}

static void publish_tick(void)
{
    const akn_event_t e = {.type = AKN_EVT_TICK};
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&e));
    frame();
}

static void begin(void)
{
    hal_host_set_now_us(0);
    if (!s_inited) {
        ui_port_narrow_begin();
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
        s_inited = true;
    }
    ui_port_net_toolkit_reset();
    ui_port_worker_inline(true);
    ui_port_worker_stop_after(0);
    ui_port_storage_clear_files();
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("nettool"));
    frame();
}

void setUp(void)
{
    (void)s_inited;
}

void tearDown(void)
{
    ui_port_worker_stop_after(0);
    (void)akn_ui_pop_to_root();
}

static void assert_footer(const char *screen, const char *l1, const char *l2)
{
    ui_port_narrow_assert_text(screen, &gfx_font_mono10, X, 216, l1, AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text(screen, &gfx_font_mono10, X, 228, l2, AKN_THEME_FG,
                               AKN_THEME_BG);
}

static void test_connect_tools_and_subnet_screens(void)
{
    begin();
    ui_port_narrow_assert_inside("connect", true);
    ui_port_narrow_assert_row("connect", 0, X, "SSID", "LabNet", true, false);
    ui_port_narrow_assert_row("connect", 1, X, "Password", "open", false, false);
    ui_port_narrow_assert_row("connect", 2, X, "Connect", "OK", false, false);
    assert_footer("connect", "single radio: STA only", "no Wi-Fi attack apps at once");

    /* SSID editor. */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("editor", true);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, X, 20, "SSID (1-32)",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, X, 34, "LabNet[_]", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, X, 50, "len 6/32", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, X, 66, "L/R move U/D char",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, X, 78, "OK add/del", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, X, 90, "BACK save", AKN_THEME_FG,
                               AKN_THEME_BG);
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, X, 34, "LabNet[a]", AKN_THEME_FG,
                               AKN_THEME_BG);
    press(AKN_KEY_BACK);
    ui_port_narrow_assert_row("connect", 0, X, "SSID", "LabNeta", true, false);

    /* Connect dialog. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "dialog", "Connect Wi-Fi",
        "connect to LabNeta\nsingle radio: STA only - Wi-Fi attack apps cannot run at the same "
        "time",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK); /* confirm */
    ui_port_narrow_assert_inside("connecting", true);
    ui_port_narrow_assert_text("connecting", &gfx_font_mono10, X, 20, "connecting",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("connecting", &gfx_font_mono10, X, 32, "SSID LabNeta",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("connecting", &gfx_font_mono10, X, 44, "single radio: STA only",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("connecting", &gfx_font_mono10, X, 56, "BACK cancels",
                               AKN_THEME_FG, AKN_THEME_BG);

    ui_port_net_toolkit_complete_connect(0xC0A80132u, 24u, 0xC0A80101u);
    publish_tick();
    ui_port_narrow_assert_inside("tools", true);
    ui_port_narrow_assert_row("tools", 0, X, "Status", "192.168.1.50", true, false);
    ui_port_narrow_assert_row("tools", 1, X, "Ping sweep", NULL, false, false);
    ui_port_narrow_assert_row("tools", 2, X, "ARP table", NULL, false, false);
    ui_port_narrow_assert_row("tools", 3, X, "Port scan", NULL, false, false);
    ui_port_narrow_assert_row("tools", 4, X, "DNS lookup", NULL, false, false);
    ui_port_narrow_assert_row("tools", 5, X, "Subnet calc", NULL, false, false);
    ui_port_narrow_assert_row("tools", 6, X, "Save results", NULL, false, false);
    ui_port_narrow_assert_row("tools", 7, X, "Disconnect", NULL, false, false);
    assert_footer("tools", "single radio: STA only", "no Wi-Fi attack apps at once");

    /* Subnet calculator (tools row 5). */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("subnet", true);
    ui_port_narrow_assert_row("subnet", 0, X, "Address", "192.168.1.50", true, false);
    ui_port_narrow_assert_row("subnet", 1, X, "Mask", "255.255.255.0", false, false);
    ui_port_narrow_assert_text("subnet", &gfx_font_mono10, X, 68, "Network  192.168.1.0",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("subnet", &gfx_font_mono10, X, 80, "Broadcast 192.168.1.255",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("subnet", &gfx_font_mono10, X, 92,
                               "Range 192.168.1.1-192.168.1.254", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("subnet", &gfx_font_mono10, X, 104, "Hosts 254", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("subnet", &gfx_font_mono10, X, 116, "Mask 255.255.255.0",
                               AKN_THEME_FG, AKN_THEME_BG);
    assert_footer("subnet", "OK edit", "BACK tools");
}

static void test_scan_and_result_screens(void)
{
    begin();
    /* Connect quickly (default SSID). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    ui_port_net_toolkit_complete_connect(0xC0A80132u, 24u, 0xC0A80101u);
    publish_tick();

    /* Ping setup + result. */
    press(AKN_KEY_DOWN); /* row 1 */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("ping setup", true);
    ui_port_narrow_assert_row("ping setup", 0, X, "Subnet", "192.168.1.0/24", true, false);
    ui_port_narrow_assert_row("ping setup", 1, X, "Start sweep", "OK", false, false);
    assert_footer("ping setup", "max 254 hosts (min /24)", "BACK tools");
    static const uint32_t ips[] = {0xC0A80101u, 0xC0A80105u};
    static const uint32_t rtts[] = {12000u, 500u};
    ui_port_net_toolkit_set_live(ips, rtts, 2u);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("ping result", true);
    ui_port_narrow_assert_text("ping result", &gfx_font_mono10, X, 20, "PING RESULT",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("ping result", &gfx_font_mono10, X, 32, "done  live 2/254",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("ping result", &gfx_font_mono10, X, 48, "192.168.1.1  12 ms",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("ping result", &gfx_font_mono10, X, 60, "192.168.1.5  <1 ms",
                               AKN_THEME_FG, AKN_THEME_BG);
    assert_footer("ping result", "UP/DN scroll", "OK/BACK tools");
    press(AKN_KEY_OK); /* -> tools row 1 */

    /* ARP table. */
    static const akn_net_arp_entry_t arp[] = {
        {.ip = 0xC0A80101u, .mac = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55}},
    };
    ui_port_net_toolkit_set_arp(arp, 1u);
    press(AKN_KEY_DOWN); /* row 2 */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("arp", true);
    ui_port_narrow_assert_text("arp", &gfx_font_mono10, X, 20, "ARP TABLE", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("arp", &gfx_font_mono10, X, 32, "entries 1", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("arp", &gfx_font_mono10, X, 48,
                               "192.168.1.1 00:11:22:33:44:55", AKN_THEME_FG, AKN_THEME_BG);
    assert_footer("arp", "UP/DN scroll", "OK/BACK tools");
    press(AKN_KEY_BACK); /* -> tools row 2 */

    /* Port scan setup + result. */
    press(AKN_KEY_DOWN); /* row 3 */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("port setup", true);
    ui_port_narrow_assert_row("port setup", 0, X, "Target IP", "192.168.1.1", true, false);
    ui_port_narrow_assert_row("port setup", 1, X, "Ports", "1-1024", false, false);
    ui_port_narrow_assert_row("port setup", 2, X, "Start scan", "OK", false, false);
    assert_footer("port setup", "max 1024 ports", "BACK tools");
    static const uint16_t ports[] = {80u, 443u};
    ui_port_net_toolkit_set_open_ports(ports, 2u);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("port result", true);
    ui_port_narrow_assert_text("port result", &gfx_font_mono10, X, 20, "PORT RESULT",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("port result", &gfx_font_mono10, X, 32, "done  open 2/1024",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("port result", &gfx_font_mono10, X, 48, "192.168.1.1:80 http",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("port result", &gfx_font_mono10, X, 60, "192.168.1.1:443 https",
                               AKN_THEME_FG, AKN_THEME_BG);
    assert_footer("port result", "UP/DN scroll", "OK/BACK tools");
    press(AKN_KEY_OK); /* -> tools row 3 */

    /* DNS A result. */
    press(AKN_KEY_DOWN); /* row 4 */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("dns setup", true);
    ui_port_narrow_assert_row("dns setup", 0, X, "Name", "example.com", true, false);
    ui_port_narrow_assert_row("dns setup", 1, X, "Type", "A", false, false);
    ui_port_narrow_assert_row("dns setup", 2, X, "Lookup", "OK", false, false);
    assert_footer("dns setup", "UDP/53 timeout 3 s", "BACK tools");
    net_dns_response_t resp;
    memset(&resp, 0, sizeof resp);
    resp.rcode = NET_DNS_RCODE_OK;
    resp.answer_count = 1u;
    resp.types[0] = NET_DNS_A;
    resp.ttl[0] = 300u;
    resp.data[0].a = 0xC0000207u;
    ui_port_net_toolkit_set_dns(&resp, AKN_OK);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("dns result", true);
    ui_port_narrow_assert_text("dns result", &gfx_font_mono10, X, 20, "DNS RESULT",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns result", &gfx_font_mono10, X, 32, "A rcode OK", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dns result", &gfx_font_mono10, X, 48, "192.0.2.7 ttl 300",
                               AKN_THEME_FG, AKN_THEME_BG);
    assert_footer("dns result", "UP/DN scroll", "OK/BACK tools");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_connect_tools_and_subnet_screens);
    RUN_TEST(test_scan_and_result_screens);
    return UNITY_END();
}
