/*
 * test_ui_net_toolkit.c — the real Network Toolkit app on the host UI test
 * port (TASKS.md AKN-0016): SSID/password editors, confirmed station connect
 * and errors, disconnect/app-exit radio idle, ping sweep + ARP + save,
 * bounded port scan, DNS A/AAAA/PTR, subnet calculator, storage refusal,
 * stop path and no identifiers in console logs.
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
#include "akn_ui.h"
#include "net_dns_codec.h"
#include "ui_port.h"
#include "ui_port_net_toolkit.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const akn_app_t app_net_toolkit;
static const akn_app_t *const k_apps[] = {&app_net_toolkit};
static bool s_inited;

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
    if (!s_inited) {
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
        s_inited = true;
    }
    hal_host_set_now_us(0);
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
{}
void tearDown(void)
{
    ui_port_worker_stop_after(0);
    (void)akn_ui_pop_to_root();
    frame();
}

static void draw_dialog_confirm(void)
{
    press(AKN_KEY_OK);
}

static void connect_now(void)
{
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* Connect row -> dialog */
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Connect Wi-Fi\""));
    draw_dialog_confirm();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: connecting"));
    ui_port_net_toolkit_complete_connect(0xC0A80132u, 24u, 0xC0A80101u);
    publish_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: connected"));
}

/* In an open text editor: replace the current text `old` with `next` using
 * the field alphabet (DOWN appends alphabet[0], then steps to the char). */
static void editor_replace(const char *old, const char *next, const char *alphabet)
{
    for (size_t i = 0u; i < strlen(old); i++) {
        press(AKN_KEY_LEFT);
        press(AKN_KEY_OK); /* delete at cursor */
    }
    size_t alen = strlen(alphabet);
    for (const char *p = next; *p != '\0'; p++) {
        press(AKN_KEY_RIGHT); /* cursor to end */
        press(AKN_KEY_DOWN);  /* append alphabet[0] */
        const char *at = strchr(alphabet, *p);
        TEST_ASSERT_NOT_NULL(at);
        size_t idx = (size_t)(at - alphabet);
        for (size_t k = 0u; k < idx; k++) {
            press(AKN_KEY_DOWN);
        }
    }
    TEST_ASSERT_NOT_EQUAL(0, strlen(next));
    (void)alen;
}

static void assert_no_identifiers(void)
{
    static const char *const bad[] = {
        "LabNet", "192.168.1.50", "192.168.1.1", "example.com",
        "192.0.2.7", "00:11:22", "5.1.168.192", "labpass",
    };
    for (size_t i = 0u; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        for (size_t k = 0u; k < sizeof bad / sizeof bad[0]; k++) {
            TEST_ASSERT_NULL_MESSAGE(strstr(line, bad[k]), line);
        }
    }
}

static void test_connect_errors_and_disconnect(void)
{
    begin();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: open"));
    TEST_ASSERT_EQUAL_INT(0, ui_port_net_toolkit_opens());

    /* Connect row -> dialog, cancel. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Connect Wi-Fi\""));
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: cancel"));
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: connect cancelled"));
    TEST_ASSERT_EQUAL_INT(0, ui_port_net_toolkit_opens());

    /* Confirm -> connecting; BACK cancels and closes the radio. */
    press(AKN_KEY_OK);
    draw_dialog_confirm();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: connecting"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_net_toolkit_opens());
    TEST_ASSERT_TRUE(ui_port_net_toolkit_is_open());
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: connect cancelled"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_net_toolkit_closes());
    TEST_ASSERT_FALSE(ui_port_net_toolkit_is_open());

    /* Confirm -> connected. */
    press(AKN_KEY_OK);
    draw_dialog_confirm();
    TEST_ASSERT_EQUAL_INT(2, ui_port_net_toolkit_opens());
    ui_port_net_toolkit_complete_connect(0xC0A80132u, 24u, 0xC0A80101u);
    publish_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: connected"));

    /* Remote loss: reported, closed, back to connect. */
    ui_port_net_toolkit_remote_disconnect();
    publish_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: disconnected"));
    TEST_ASSERT_EQUAL_INT(2, ui_port_net_toolkit_closes());
    TEST_ASSERT_FALSE(ui_port_net_toolkit_is_open());

    /* Wrong password failure. */
    press(AKN_KEY_OK); /* s_conn_row stays on Connect */
    draw_dialog_confirm();
    TEST_ASSERT_EQUAL_INT(3, ui_port_net_toolkit_opens());
    ui_port_net_toolkit_fail_connect(AKN_NET_ERR_WRONG_PASSWORD);
    publish_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: connect failed: wrong password"));
    TEST_ASSERT_EQUAL_INT(3, ui_port_net_toolkit_closes());

    /* Radio open failure. */
    ui_port_net_toolkit_fail_open(AKN_ERR_IO);
    press(AKN_KEY_OK);
    draw_dialog_confirm();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: connect refused: I/O error"));
    TEST_ASSERT_EQUAL_INT(3, ui_port_net_toolkit_opens());

    /* Password editor: a 1-char password is refused before the dialog. */
    press(AKN_KEY_UP); /* Connect -> Password row */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: edit password"));
    press(AKN_KEY_OK); /* append 'a' */
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: password len=1"));
    press(AKN_KEY_DOWN); /* Password -> Connect row */
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: connect refused: password 8-63 or open"));
    TEST_ASSERT_FALSE(ui_port_log_contains("dialog: open"));

    /* App exit from the connect screen leaves the radio idle. */
    ui_port_log_clear();
    press(AKN_KEY_BACK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop nettool"));
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: closed"));
    TEST_ASSERT_FALSE(ui_port_net_toolkit_is_open());
    assert_no_identifiers();
}

static void test_ping_arp_save_and_stop(void)
{
    begin();
    connect_now();
    TEST_ASSERT_EQUAL_INT(1, ui_port_net_toolkit_opens());

    /* Ping setup: a /23 is refused (bounded host count). */
    press(AKN_KEY_DOWN); /* Tools row 1: Ping sweep */
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* Subnet editor */
    press(AKN_KEY_LEFT); /* last char '4' -> '3' => 192.168.1.0/23 */
    press(AKN_KEY_UP);
    press(AKN_KEY_BACK); /* save */
    press(AKN_KEY_DOWN); /* Start sweep */
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: ping refused: subnet larger than /24"));
    TEST_ASSERT_EQUAL_INT(0, ui_port_net_toolkit_pings());

    /* Restore the /24 and sweep with two live hosts. */
    press(AKN_KEY_UP); /* Subnet row */
    press(AKN_KEY_OK);
    editor_replace("192.168.1.0/23", "192.168.1.0/24", "0123456789./");
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: cidr len=14"));

    static const uint32_t live_ips[] = {0xC0A80101u, 0xC0A80105u};
    static const uint32_t live_rtts[] = {12000u, 500u};
    ui_port_net_toolkit_set_live(live_ips, live_rtts, 2u);
    press(AKN_KEY_DOWN); /* Start sweep */
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: ping start targets=254"));
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: ping done probed=254 live=2 timeout=252"));
    TEST_ASSERT_EQUAL_INT(254, ui_port_net_toolkit_pings());
    press(AKN_KEY_OK); /* result -> tools (selection stays Ping sweep row 1) */

    /* ARP table. */
    static const akn_net_arp_entry_t arp[] = {
        {.ip = 0xC0A80101u, .mac = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55}},
        {.ip = 0xC0A80105u, .mac = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF}},
    };
    ui_port_net_toolkit_set_arp(arp, 2u);
    press(AKN_KEY_DOWN); /* Tools row 2: ARP table */
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: arp entries=2"));
    press(AKN_KEY_BACK); /* back to tools */

    /* Save report (row 8) to captures/net_0001.txt. */
    for (int i = 0; i < 6; i++) {
        press(AKN_KEY_DOWN);
    }
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: saved net_0001.txt"));
    const char *saved = ui_port_storage_file("net_0001.txt");
    TEST_ASSERT_NOT_NULL(saved);
    TEST_ASSERT_NOT_NULL(strstr(saved, "akn-net 1\n"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "local 192.168.1.50\n"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "ping 192.168.1.0/24 probes 254 live 2 timeouts 252\n"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "host 192.168.1.1 12 ms\n"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "host 192.168.1.5 <1 ms\n"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "entry 192.168.1.1 00:11:22:33:44:55\n"));

    /* Stop path: the worker stops after two probes. */
    for (int i = 0; i < 7; i++) {
        press(AKN_KEY_UP); /* row 8 -> row 1 */
    }
    press(AKN_KEY_OK); /* Ping setup (row resets to Subnet) */
    press(AKN_KEY_DOWN); /* Start sweep */
    ui_port_worker_stop_after(2);
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: ping stopped probed=2 live=1"));
    ui_port_worker_stop_after(0);
    press(AKN_KEY_OK); /* stopped result -> tools */

    /* Leaving the app closes the radio. */
    ui_port_log_clear();
    press(AKN_KEY_BACK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop nettool"));
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: closed"));
    TEST_ASSERT_FALSE(ui_port_net_toolkit_is_open());
    TEST_ASSERT_EQUAL_INT(1, ui_port_net_toolkit_closes());
    assert_no_identifiers();
}

static void test_port_dns_subnet_and_storage(void)
{
    begin();
    connect_now();

    /* Port scan 1-1024 with two open ports. */
    for (int i = 0; i < 3; i++) {
        press(AKN_KEY_DOWN); /* row 3: Port scan */
    }
    press(AKN_KEY_OK);
    static const uint16_t open_ports[] = {80u, 443u};
    ui_port_net_toolkit_set_open_ports(open_ports, 2u);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* Start scan */
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: port start ports=1024"));
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: port done scanned=1024 open=2"));
    TEST_ASSERT_EQUAL_INT(1024, ui_port_net_toolkit_tcp_scans());
    press(AKN_KEY_OK); /* result -> tools row 3 */

    /* DNS A. */
    press(AKN_KEY_DOWN); /* row 4: DNS lookup */
    press(AKN_KEY_OK);
    net_dns_response_t resp;
    memset(&resp, 0, sizeof resp);
    resp.rcode = NET_DNS_RCODE_OK;
    resp.answer_count = 1u;
    resp.types[0] = NET_DNS_A;
    resp.ttl[0] = 300u;
    resp.data[0].a = 0xC0000207u;
    ui_port_net_toolkit_set_dns(&resp, AKN_OK);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* Lookup */
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: dns start type=A"));
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: dns done type=A answers=1 rcode=OK"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_net_toolkit_dns_lookups());
    TEST_ASSERT_EQUAL(NET_DNS_A, ui_port_net_toolkit_last_dns_type());
    TEST_ASSERT_EQUAL_STRING("example.com", ui_port_net_toolkit_last_dns_name());
    press(AKN_KEY_OK); /* result -> tools row 4 */

    /* DNS AAAA via type cycle. */
    press(AKN_KEY_OK); /* DNS setup, row 0 */
    press(AKN_KEY_DOWN); /* Type row */
    press(AKN_KEY_OK);   /* A -> AAAA */
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: dns type=AAAA"));
    memset(&resp, 0, sizeof resp);
    resp.rcode = NET_DNS_RCODE_OK;
    resp.answer_count = 1u;
    resp.types[0] = NET_DNS_AAAA;
    resp.ttl[0] = 60u;
    static const uint8_t v6[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                                   0,    0,    0,    0,    0, 0, 0, 1};
    memcpy(resp.data[0].aaaa, v6, 16u);
    ui_port_net_toolkit_set_dns(&resp, AKN_OK);
    press(AKN_KEY_DOWN); /* Lookup */
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: dns done type=AAAA answers=1 rcode=OK"));
    TEST_ASSERT_EQUAL(NET_DNS_AAAA, ui_port_net_toolkit_last_dns_type());
    press(AKN_KEY_OK); /* result -> tools row 4 */

    /* DNS PTR: cycle to PTR, enter an IPv4 and check the reverse name. */
    press(AKN_KEY_OK);   /* DNS setup */
    press(AKN_KEY_DOWN); /* Type */
    press(AKN_KEY_OK);   /* AAAA -> PTR */
    press(AKN_KEY_UP);   /* Name */
    press(AKN_KEY_OK);   /* editor */
    editor_replace("example.com", "192.168.1.5", "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._");
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: dns len=11"));
    memset(&resp, 0, sizeof resp);
    resp.rcode = NET_DNS_RCODE_OK;
    resp.answer_count = 1u;
    resp.types[0] = NET_DNS_PTR;
    resp.ttl[0] = 120u;
    (void)snprintf(resp.data[0].ptr, sizeof resp.data[0].ptr, "host.lab");
    ui_port_net_toolkit_set_dns(&resp, AKN_OK);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* Lookup */
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: dns done type=PTR answers=1 rcode=OK"));
    TEST_ASSERT_EQUAL(NET_DNS_PTR, ui_port_net_toolkit_last_dns_type());
    TEST_ASSERT_EQUAL_STRING("5.1.168.192.in-addr.arpa",
                             ui_port_net_toolkit_last_dns_name());
    press(AKN_KEY_OK); /* result -> tools row 4 */

    /* DNS failure (timeout) shown/logged. */
    press(AKN_KEY_OK);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* already PTR; Lookup */
    ui_port_net_toolkit_set_dns(NULL, AKN_ERR_TIMEOUT);
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: dns failed: Timeout"));
    press(AKN_KEY_OK); /* result -> tools row 4 */

    /* Subnet calculator: default from the connected address/prefix. */
    for (int i = 0; i < 3; i++) {
        press(AKN_KEY_DOWN); /* row 4 -> row 7: Subnet calc */
    }
    press(AKN_KEY_OK);
    /* Invalid mask: change the last digit of 255.255.255.0 to 1. */
    press(AKN_KEY_DOWN); /* Mask row */
    press(AKN_KEY_OK);   /* editor */
    press(AKN_KEY_LEFT);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_BACK); /* save -> bad mask, no crash */
    /* Restore 255.255.255.0. */
    press(AKN_KEY_OK);
    press(AKN_KEY_LEFT);
    press(AKN_KEY_UP);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK); /* back to tools row 5 */

    /* Save report (row 8) with the subnet section. */
    press(AKN_KEY_DOWN);
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: saved net_0001.txt"));
    const char *saved = ui_port_storage_file("net_0001.txt");
    TEST_ASSERT_NOT_NULL(saved);
    TEST_ASSERT_NOT_NULL(strstr(saved, "subnet 192.168.1.0/24 network 192.168.1.0 "
                                       "broadcast 192.168.1.255 range 192.168.1.1-192.168.1.254 "
                                       "hosts 254\n"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "portscan 192.168.1.1 scanned 1024 open 2\n"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "port 192.168.1.1:80 http\n"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "port 192.168.1.1:443 https\n"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "dns PTR error Timeout\n"));

    /* Storage exported / absent refusal. */
    ui_port_storage_set(AKN_STORAGE_EXPORTED, 0u, 0u);
    ui_port_log_clear();
    press(AKN_KEY_OK); /* Save results (row 6 still selected) */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "nettool: save refused: storage busy: exported over USB"));
    ui_port_storage_set(AKN_STORAGE_ABSENT, 0u, 0u);
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: save refused: no card"));

    /* Disconnect row returns to connect and closes the radio. */
    press(AKN_KEY_DOWN); /* row 7: Disconnect */
    ui_port_log_clear();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: disconnected"));
    TEST_ASSERT_FALSE(ui_port_net_toolkit_is_open());
    TEST_ASSERT_EQUAL_INT(1, ui_port_net_toolkit_closes());
    assert_no_identifiers();
}


static void http_fake_ok(akn_net_http_result_t *r)
{
    memset(r, 0, sizeof *r);
    r->error = NET_HTTP_ERR_NONE;
    r->response.status = 200;
    (void)snprintf(r->response.reason, sizeof r->response.reason, "OK");
    r->response.header_count = 2u;
    (void)snprintf(r->response.headers[0], sizeof r->response.headers[0],
                   "Content-Type: text/plain");
    (void)snprintf(r->response.headers[1], sizeof r->response.headers[1],
                   "Content-Length: 5");
    r->response.has_content_length = true;
    r->response.content_length = 5u;
    memcpy(r->response.body, "hello", 5u);
    r->response.body_len = 5u;
    r->response.body_bytes = 5u;
    r->response.body_complete = true;
}

static void tls_fake_ok(akn_net_tls_result_t *r)
{
    memset(r, 0, sizeof *r);
    r->error = NET_HTTP_ERR_NONE;
    r->info.verify_skipped = true;
    (void)snprintf(r->info.leaf.subject_cn, sizeof r->info.leaf.subject_cn, "cert.lab");
    (void)snprintf(r->info.leaf.issuer_cn, sizeof r->info.leaf.issuer_cn, "issuer.lab");
    r->info.leaf.not_before =
        (net_tls_time_t){.present = true, .year = 2000, .mon = 1, .day = 1,
                         .hour = 0, .min = 0, .sec = 0};
    r->info.leaf.not_after =
        (net_tls_time_t){.present = true, .year = 2099, .mon = 1, .day = 1,
                         .hour = 0, .min = 0, .sec = 0};
    r->info.leaf.san_count = 1u;
    (void)snprintf(r->info.leaf.san_dns[0], sizeof r->info.leaf.san_dns[0], "san.lab");
    r->info.leaf.key_type = NET_TLS_KEY_RSA;
    r->info.leaf.key_bits = 2048u;
    r->info.chain_count = 1u;
    (void)snprintf(r->info.chain[0].subject_cn, sizeof r->info.chain[0].subject_cn,
                   "issuer.lab");
}

static void test_http_and_tls_tools(void)
{
    begin();
    connect_now();

    /* Tools row 5: HTTP GET/HEAD. URL editor, method toggle, dialog cancel. */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* URL editor */
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: edit http url"));
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: http url len=19"));
    press(AKN_KEY_DOWN); /* Method */
    press(AKN_KEY_OK);   /* GET -> HEAD */
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: http method=HEAD"));
    press(AKN_KEY_DOWN); /* Request */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"HTTP request\""));
    press(AKN_KEY_BACK); /* cancel */
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: http cancelled"));
    TEST_ASSERT_EQUAL_INT(0, ui_port_net_toolkit_http_requests());

    /* Confirm HEAD with a canned 200 response. */
    akn_net_http_result_t hr;
    http_fake_ok(&hr);
    ui_port_net_toolkit_set_http(&hr, AKN_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"HTTP request\""));
    draw_dialog_confirm();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: http start method=HEAD"));
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: http done status=200 bytes=5"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_net_toolkit_http_requests());
    TEST_ASSERT_EQUAL(NET_HTTP_METHOD_HEAD, ui_port_net_toolkit_last_http_method());
    TEST_ASSERT_EQUAL_STRING("192.168.1.1", ui_port_net_toolkit_last_http_host());
    TEST_ASSERT_EQUAL_STRING("/", ui_port_net_toolkit_last_http_path());
    TEST_ASSERT_EQUAL_UINT16(80, ui_port_net_toolkit_last_http_port());
    TEST_ASSERT_FALSE(ui_port_net_toolkit_last_http_tls());
    TEST_ASSERT_FALSE(ui_port_log_contains("192.168.1.1"));
    TEST_ASSERT_FALSE(ui_port_log_contains("hello"));
    press(AKN_KEY_OK); /* result -> tools row 5 */

    /* Stop path: the worker cancels the request. */
    press(AKN_KEY_OK);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* Request */
    press(AKN_KEY_OK);
    ui_port_worker_stop_after(1);
    draw_dialog_confirm();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: http stopped"));
    TEST_ASSERT_TRUE(ui_port_net_toolkit_http_stopped());
    ui_port_worker_stop_after(0);
    press(AKN_KEY_OK); /* stopped result -> tools row 5 */

    /* Failure classification (timeout). */
    akn_net_http_result_t hfail;
    memset(&hfail, 0, sizeof hfail);
    hfail.error = NET_HTTP_ERR_TIMEOUT;
    ui_port_net_toolkit_set_http(&hfail, AKN_OK);
    press(AKN_KEY_OK);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    draw_dialog_confirm();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: http failed: timeout"));
    press(AKN_KEY_OK); /* error result -> tools row 5 */

    /* Tools row 6: TLS inspect. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* host editor */
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: edit tls host"));
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: tls host len=15"));
    press(AKN_KEY_DOWN); /* Inspect */
    akn_net_tls_result_t tr;
    tls_fake_ok(&tr);
    ui_port_net_toolkit_set_tls(&tr, AKN_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"TLS inspect\""));
    draw_dialog_confirm();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: tls start verify=inspection"));
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: tls done chain=2 key=RSA verify=inspection"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_net_toolkit_tls_inspects());
    TEST_ASSERT_EQUAL_STRING("192.168.1.1", ui_port_net_toolkit_last_tls_host());
    TEST_ASSERT_EQUAL_UINT16(443, ui_port_net_toolkit_last_tls_port());
    TEST_ASSERT_FALSE(ui_port_log_contains("cert.lab"));
    TEST_ASSERT_FALSE(ui_port_log_contains("issuer.lab"));
    TEST_ASSERT_FALSE(ui_port_log_contains("san.lab"));
    press(AKN_KEY_OK); /* result -> tools row 6 */

    /* TLS error classification. */
    akn_net_tls_result_t tfail;
    memset(&tfail, 0, sizeof tfail);
    tfail.error = NET_HTTP_ERR_TLS;
    ui_port_net_toolkit_set_tls(&tfail, AKN_OK);
    press(AKN_KEY_OK);
    press(AKN_KEY_DOWN); /* Inspect */
    press(AKN_KEY_OK);
    draw_dialog_confirm();
    TEST_ASSERT_TRUE(ui_port_log_contains("nettool: tls failed: tls"));
    press(AKN_KEY_OK); /* error result -> tools row 6 */

    /* Leaving the app closes the station. */
    press(AKN_KEY_BACK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop nettool"));
    TEST_ASSERT_FALSE(ui_port_net_toolkit_is_open());
    assert_no_identifiers();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_connect_errors_and_disconnect);
    RUN_TEST(test_ping_arp_save_and_stop);
    RUN_TEST(test_port_dns_subnet_and_storage);
    RUN_TEST(test_http_and_tls_tools);
    return UNITY_END();
}
