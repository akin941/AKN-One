/*
 * test_net_toolkit.c — pure Network Toolkit cores (TASKS.md AKN-0016):
 * IPv4 subnet math and sweep plan, bounded port-scan plan/results, DNS
 * A/AAAA/PTR query/response codec, connection state machine, operation
 * state machine with external now_us and callbacks, result formatting and
 * the `akn-net 1` report.
 */
#include <string.h>

#include "unity.h"
#include "net_conn.h"
#include "net_dns_codec.h"
#include "net_fmt.h"
#include "net_op.h"
#include "net_portscan.h"
#include "net_report.h"
#include "net_subnet.h"

void setUp(void)
{}
void tearDown(void)
{}

static void test_ipv4_and_masks(void)
{
    uint32_t ip = 0u;
    TEST_ASSERT_TRUE(net_ipv4_parse("192.168.1.10", &ip));
    TEST_ASSERT_EQUAL_HEX32(0xC0A8010Au, ip);
    char out[16];
    TEST_ASSERT_EQUAL(AKN_OK, net_ipv4_format(ip, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("192.168.1.10", out);
    TEST_ASSERT_FALSE(net_ipv4_parse("192.168.1", &ip));
    TEST_ASSERT_FALSE(net_ipv4_parse("192.168.1.256", &ip));
    TEST_ASSERT_FALSE(net_ipv4_parse("192.168.01.1", &ip));
    TEST_ASSERT_FALSE(net_ipv4_parse("1.2.3.4 ", &ip));
    TEST_ASSERT_FALSE(net_ipv4_parse(NULL, &ip));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_ipv4_format(ip, out, 7));

    uint32_t mask = 0u;
    TEST_ASSERT_TRUE(net_mask_parse("255.255.255.0", &mask));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF00u, mask);
    TEST_ASSERT_TRUE(net_mask_valid(0u));
    TEST_ASSERT_TRUE(net_mask_valid(0x80000000u));
    TEST_ASSERT_FALSE(net_mask_valid(0xFF00FF00u));
    TEST_ASSERT_EQUAL_UINT8(24, net_prefix_from_mask(mask));
    TEST_ASSERT_EQUAL_UINT8(0xFF, net_prefix_from_mask(0xFF00FF00u));
    TEST_ASSERT_FALSE(net_mask_parse("255.0.255.0", &mask));

    uint8_t prefix = 0u;
    TEST_ASSERT_TRUE(net_prefix_or_mask_parse("24", &prefix, &mask));
    TEST_ASSERT_EQUAL_UINT8(24, prefix);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFF00u, mask);
    TEST_ASSERT_TRUE(net_prefix_or_mask_parse("255.255.0.0", &prefix, &mask));
    TEST_ASSERT_EQUAL_UINT8(16, prefix);
    TEST_ASSERT_FALSE(net_prefix_or_mask_parse("33", &prefix, &mask));
    TEST_ASSERT_FALSE(net_prefix_or_mask_parse("x", &prefix, &mask));
}

static void test_subnet_math(void)
{
    net_subnet_t s;
    TEST_ASSERT_EQUAL(AKN_OK, net_subnet_from_cidr("192.168.1.10/24", &s));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80100u, s.network);
    TEST_ASSERT_EQUAL_HEX32(0xC0A801FFu, s.broadcast);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, s.first_host);
    TEST_ASSERT_EQUAL_HEX32(0xC0A801FEu, s.last_host);
    TEST_ASSERT_EQUAL_UINT8(24, s.prefix);
    TEST_ASSERT_EQUAL_UINT32(254, s.host_count);

    TEST_ASSERT_EQUAL(AKN_OK, net_subnet_from_cidr("10.0.0.4/30", &s));
    TEST_ASSERT_EQUAL_HEX32(0x0A000004u, s.network);
    TEST_ASSERT_EQUAL_HEX32(0x0A000007u, s.broadcast);
    TEST_ASSERT_EQUAL_HEX32(0x0A000005u, s.first_host);
    TEST_ASSERT_EQUAL_HEX32(0x0A000006u, s.last_host);
    TEST_ASSERT_EQUAL_UINT32(2, s.host_count);

    TEST_ASSERT_EQUAL(AKN_OK, net_subnet_from_cidr("10.0.0.0/31", &s));
    TEST_ASSERT_EQUAL_HEX32(0x0A000000u, s.first_host);
    TEST_ASSERT_EQUAL_HEX32(0x0A000001u, s.last_host);
    TEST_ASSERT_EQUAL_UINT32(2, s.host_count);

    TEST_ASSERT_EQUAL(AKN_OK, net_subnet_from_cidr("10.1.2.3", &s));
    TEST_ASSERT_EQUAL_UINT8(32, s.prefix);
    TEST_ASSERT_EQUAL_UINT32(1, s.host_count);

    TEST_ASSERT_EQUAL(AKN_OK, net_subnet_from_mask("172.16.5.9", "255.255.0.0", &s));
    TEST_ASSERT_EQUAL_HEX32(0xAC100000u, s.network);
    TEST_ASSERT_EQUAL_UINT32(65534, s.host_count);
    TEST_ASSERT_EQUAL(AKN_OK, net_subnet_from_mask("172.16.5.9", "20", &s));
    TEST_ASSERT_EQUAL_UINT8(20, s.prefix);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_subnet_from_cidr("bad/24", &s));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_subnet_from_cidr("1.2.3.4/33", &s));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_subnet_from_mask("1.2.3.4", "x", &s));
}

static void test_sweep_plan_and_result(void)
{
    net_subnet_t s;
    TEST_ASSERT_EQUAL(AKN_OK, net_subnet_from_cidr("192.168.1.0/24", &s));
    net_sweep_plan_t p;
    TEST_ASSERT_EQUAL(AKN_OK, net_sweep_plan_init(&p, &s, NET_TOOLKIT_MAX_SWEEP_HOSTS));
    TEST_ASSERT_EQUAL_UINT32(254, p.total);
    TEST_ASSERT_EQUAL_UINT32(254, net_sweep_plan_remaining(&p));
    uint32_t ip = 0u;
    TEST_ASSERT_TRUE(net_sweep_plan_next(&p, &ip));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, ip);
    uint32_t last = 0u;
    for (uint32_t i = 1u; i < 254u; i++) {
        TEST_ASSERT_TRUE(net_sweep_plan_next(&p, &last));
    }
    TEST_ASSERT_EQUAL_HEX32(0xC0A801FEu, last);
    TEST_ASSERT_FALSE(net_sweep_plan_next(&p, &ip));
    TEST_ASSERT_EQUAL_UINT32(0, net_sweep_plan_remaining(&p));

    /* max_hosts clamps; a /23 is rejected (larger than /24). */
    TEST_ASSERT_EQUAL(AKN_OK, net_sweep_plan_init(&p, &s, 10u));
    TEST_ASSERT_EQUAL_UINT32(10, p.total);
    net_subnet_t big;
    TEST_ASSERT_EQUAL(AKN_OK, net_subnet_from_cidr("192.168.0.0/23", &big));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_sweep_plan_init(&p, &big, 254u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_sweep_plan_init(&p, &s, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_sweep_plan_init(&p, &s, 255u));

    net_sweep_result_t r;
    net_sweep_result_init(&r);
    TEST_ASSERT_TRUE(net_sweep_result_add(&r, 0xC0A80101u, 1200u));
    TEST_ASSERT_EQUAL_UINT32(1, r.live);
    TEST_ASSERT_EQUAL_UINT32(1, r.count);
    TEST_ASSERT_EQUAL_UINT32(1200, r.hosts[0].rtt_us);
    for (uint32_t i = 1u; i < NET_TOOLKIT_MAX_LIVE_HOSTS + 3u; i++) {
        (void)net_sweep_result_add(&r, 0xC0A80101u + i, 1000u);
    }
    TEST_ASSERT_EQUAL_UINT32(NET_TOOLKIT_MAX_LIVE_HOSTS, r.count);
    TEST_ASSERT_EQUAL_UINT32(NET_TOOLKIT_MAX_LIVE_HOSTS + 3u, r.live);
}

static void test_port_scan_plan(void)
{
    uint16_t a = 0u;
    uint16_t b = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, net_portscan_parse_range("80", &a, &b));
    TEST_ASSERT_EQUAL_UINT16(80, a);
    TEST_ASSERT_EQUAL_UINT16(80, b);
    TEST_ASSERT_EQUAL(AKN_OK, net_portscan_parse_range("1-1024", &a, &b));
    TEST_ASSERT_EQUAL_UINT16(1, a);
    TEST_ASSERT_EQUAL_UINT16(1024, b);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_portscan_parse_range("0-10", &a, &b));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_portscan_parse_range("10-5", &a, &b));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_portscan_parse_range("1-65536", &a, &b));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_portscan_parse_range("1-", &a, &b));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_portscan_parse_range("", &a, &b));

    net_portscan_plan_t p;
    TEST_ASSERT_EQUAL(AKN_OK, net_portscan_plan_init(&p, 0xC0A80101u, 1u, 1024u, 300u, 1024u));
    TEST_ASSERT_EQUAL_UINT16(1024, p.total);
    uint16_t port = 0u;
    TEST_ASSERT_TRUE(net_portscan_plan_next(&p, &port));
    TEST_ASSERT_EQUAL_UINT16(1, port);
    TEST_ASSERT_EQUAL_UINT16(1023, net_portscan_plan_remaining(&p));
    /* Short plan respects max_ports. */
    TEST_ASSERT_EQUAL(AKN_OK, net_portscan_plan_init(&p, 0xC0A80101u, 20u, 30u, 300u, 4u));
    TEST_ASSERT_EQUAL_UINT16(4, p.total);
    for (uint16_t i = 20u; i < 24u; i++) {
        TEST_ASSERT_TRUE(net_portscan_plan_next(&p, &port));
        TEST_ASSERT_EQUAL_UINT16(i, port);
    }
    TEST_ASSERT_FALSE(net_portscan_plan_next(&p, &port));
    /* Bounds. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_portscan_plan_init(&p, 0xC0A80101u, 1u, 1025u, 300u, 1024u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_portscan_plan_init(&p, 0xC0A80101u, 1u, 10u, 49u, 1024u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_portscan_plan_init(&p, 0xC0A80101u, 1u, 10u, 2001u, 1024u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_portscan_plan_init(&p, 0xC0A80101u, 1u, 10u, 300u, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_portscan_plan_init(&p, 0u, 1u, 10u, 300u, 1024u));

    net_portscan_result_t r;
    net_portscan_result_init(&r);
    TEST_ASSERT_TRUE(net_portscan_result_record(&r, 0xC0A80101u, 80u, NET_PORT_OPEN));
    TEST_ASSERT_TRUE(net_portscan_result_record(&r, 0xC0A80101u, 81u, NET_PORT_CLOSED));
    TEST_ASSERT_TRUE(net_portscan_result_record(&r, 0xC0A80101u, 82u, NET_PORT_TIMEOUT));
    TEST_ASSERT_TRUE(net_portscan_result_record(&r, 0xC0A80101u, 83u, NET_PORT_ERROR));
    TEST_ASSERT_EQUAL_UINT32(4, r.scanned);
    TEST_ASSERT_EQUAL_UINT32(1, r.open);
    TEST_ASSERT_EQUAL_UINT32(1, r.closed);
    TEST_ASSERT_EQUAL_UINT32(1, r.timeouts);
    TEST_ASSERT_EQUAL_UINT32(1, r.errors);
    TEST_ASSERT_EQUAL_UINT32(1, r.count);
    TEST_ASSERT_EQUAL_UINT16(80, r.ports[0].port);
    for (uint32_t i = 0u; i < NET_TOOLKIT_OPEN_PORTS_MAX + 2u; i++) {
        (void)net_portscan_result_record(&r, 0xC0A80101u, 443u, NET_PORT_OPEN);
    }
    TEST_ASSERT_EQUAL_UINT32(NET_TOOLKIT_OPEN_PORTS_MAX, r.count);
    TEST_ASSERT_EQUAL_UINT32(1u + NET_TOOLKIT_OPEN_PORTS_MAX + 2u, r.open);
}

static void test_dns_query_and_response(void)
{
    static const uint8_t k_query[] = {
        0x12, 0x34, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x07, 'e',  'x',  'a',  'm',  'p',  'l',  'e',
        0x03, 'c',  'o',  'm',  0x00,
        0x00, 0x01, 0x00, 0x01,
    };
    uint8_t q[NET_DNS_MAX_MSG];
    size_t len = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, net_dns_build_query("example.com", NET_DNS_A, 0x1234u, q, sizeof q,
                                                  &len));
    TEST_ASSERT_EQUAL_UINT32(sizeof k_query, len);
    TEST_ASSERT_EQUAL_MEMORY(k_query, q, sizeof k_query);

    TEST_ASSERT_EQUAL(AKN_OK,
                      net_dns_build_query("example.com.", NET_DNS_AAAA, 0x1234u, q, sizeof q,
                                          &len));
    TEST_ASSERT_EQUAL_UINT8(0, q[len - 4u]);
    TEST_ASSERT_EQUAL_UINT8(28, q[len - 3u]);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_dns_build_query("bad..name", NET_DNS_A, 1u, q, sizeof q, &len));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_dns_build_query("bad name", NET_DNS_A, 1u, q, sizeof q, &len));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_dns_build_query("example.com", NET_DNS_PTR, 1u, q, 10u, &len));

    char ptr[NET_DNS_MAX_NAME];
    TEST_ASSERT_EQUAL(AKN_OK, net_dns_ptr_name(0xC0A80105u, ptr, sizeof ptr));
    TEST_ASSERT_EQUAL_STRING("5.1.168.192.in-addr.arpa", ptr);

    static const uint8_t k_resp_a[] = {
        0x12, 0x34, 0x81, 0x80, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
        0x07, 'e',  'x',  'a',  'm',  'p',  'l',  'e',
        0x03, 'c',  'o',  'm',  0x00, 0x00, 0x01, 0x00, 0x01,
        0xC0, 0x0C, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x01, 0x2C, 0x00, 0x04,
        0xC0, 0x00, 0x02, 0x07,
    };
    net_dns_response_t r;
    TEST_ASSERT_EQUAL(AKN_OK,
                      net_dns_parse_response(k_resp_a, sizeof k_resp_a, 0x1234u, &r));
    TEST_ASSERT_EQUAL_HEX16(0x1234u, r.id);
    TEST_ASSERT_EQUAL_INT16(NET_DNS_RCODE_OK, r.rcode);
    TEST_ASSERT_EQUAL_UINT8(1, r.answer_count);
    TEST_ASSERT_EQUAL(NET_DNS_A, r.types[0]);
    TEST_ASSERT_EQUAL_UINT32(300, r.ttl[0]);
    TEST_ASSERT_EQUAL_HEX32(0xC0000207u, r.data[0].a);
    char val[NET_DNS_MAX_NAME];
    TEST_ASSERT_EQUAL(AKN_OK, net_fmt_dns_value(&r, 0u, val, sizeof val));
    TEST_ASSERT_EQUAL_STRING("192.0.2.7", val);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_dns_parse_response(k_resp_a, sizeof k_resp_a, 0x9999u, &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_dns_parse_response(k_resp_a, sizeof k_resp_a - 1u, 0x1234u, &r));

    /* NXDOMAIN, no answers. */
    uint8_t nx[sizeof k_resp_a];
    memcpy(nx, k_resp_a, sizeof nx);
    nx[3] = 0x83u;
    nx[6] = 0x00u;
    nx[7] = 0x00u;
    size_t nxlen = 12u + 13u + 4u;
    TEST_ASSERT_EQUAL(AKN_OK, net_dns_parse_response(nx, nxlen, 0x1234u, &r));
    TEST_ASSERT_EQUAL_INT16(NET_DNS_RCODE_NXDOMAIN, r.rcode);
    TEST_ASSERT_EQUAL_UINT8(0, r.answer_count);

    /* AAAA answer. */
    uint8_t aaaa[sizeof k_resp_a + 12u];
    size_t n = 12u + 13u + 4u;
    memset(aaaa, 0, sizeof aaaa);
    memcpy(aaaa, k_resp_a, 12u);
    memcpy(aaaa + 12u, k_resp_a + 12u, 17u);
    aaaa[6] = 0x00u;
    aaaa[7] = 0x01u;
    aaaa[n++] = 0xC0u;
    aaaa[n++] = 0x0Cu;
    aaaa[n++] = 0x00u;
    aaaa[n++] = 0x1Cu;
    aaaa[n++] = 0x00u;
    aaaa[n++] = 0x01u;
    aaaa[n++] = 0x00u;
    aaaa[n++] = 0x00u;
    aaaa[n++] = 0x00u;
    aaaa[n++] = 0x3Cu;
    aaaa[n++] = 0x00u;
    aaaa[n++] = 16u;
    static const uint8_t k_v6[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                                     0,    0,    0,    0,    0, 0, 0, 1};
    memcpy(aaaa + n, k_v6, 16u);
    n += 16u;
    TEST_ASSERT_EQUAL(AKN_OK, net_dns_parse_response(aaaa, n, 0u, &r));
    TEST_ASSERT_EQUAL(NET_DNS_AAAA, r.types[0]);
    TEST_ASSERT_EQUAL_UINT8(16, r.data_len[0]);
    TEST_ASSERT_EQUAL(AKN_OK, net_fmt_dns_value(&r, 0u, val, sizeof val));
    TEST_ASSERT_EQUAL_STRING("2001:db8:0:0:0:0:0:1", val);

    /* PTR answer whose RDATA is a compression pointer into the question. */
    uint8_t ptrmsg[sizeof k_resp_a];
    memcpy(ptrmsg, k_resp_a, sizeof ptrmsg);
    ptrmsg[6] = 0x00u;
    ptrmsg[7] = 0x01u;
    ptrmsg[nxlen] = 0xC0u;
    ptrmsg[nxlen + 1u] = 0x0Cu;
    ptrmsg[nxlen + 2u] = 0x00u;
    ptrmsg[nxlen + 3u] = 0x0Cu;
    ptrmsg[nxlen + 4u] = 0x00u;
    ptrmsg[nxlen + 5u] = 0x01u;
    ptrmsg[nxlen + 6u] = 0x00u;
    ptrmsg[nxlen + 7u] = 0x00u;
    ptrmsg[nxlen + 8u] = 0x00u;
    ptrmsg[nxlen + 9u] = 0x3Cu;
    ptrmsg[nxlen + 10u] = 0x00u;
    ptrmsg[nxlen + 11u] = 0x02u;
    ptrmsg[nxlen + 12u] = 0xC0u;
    ptrmsg[nxlen + 13u] = 0x0Cu;
    TEST_ASSERT_EQUAL(AKN_OK,
                      net_dns_parse_response(ptrmsg, nxlen + 14u, 0x1234u, &r));
    TEST_ASSERT_EQUAL(NET_DNS_PTR, r.types[0]);
    TEST_ASSERT_EQUAL_STRING("example.com", r.data[0].ptr);
    TEST_ASSERT_EQUAL_STRING("A", net_dns_type_name(NET_DNS_A));
    TEST_ASSERT_EQUAL_STRING("AAAA", net_dns_type_name(NET_DNS_AAAA));
    TEST_ASSERT_EQUAL_STRING("PTR", net_dns_type_name(NET_DNS_PTR));
    TEST_ASSERT_EQUAL_STRING("NXDOMAIN", net_dns_rcode_name(NET_DNS_RCODE_NXDOMAIN));
}

static void test_formatting(void)
{
    TEST_ASSERT_EQUAL_STRING("ssh", net_service_hint(22));
    TEST_ASSERT_EQUAL_STRING("https", net_service_hint(443));
    TEST_ASSERT_EQUAL_STRING("unknown", net_service_hint(65000));
    char out[48];
    TEST_ASSERT_EQUAL(AKN_OK, net_fmt_rtt(400u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("<1 ms", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_fmt_rtt(12300u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("12 ms", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_fmt_rtt(12600u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("13 ms", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_fmt_live_host(0xC0A80105u, 12000u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("192.168.1.5  12 ms", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_fmt_open_port(0xC0A80105u, 443u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("192.168.1.5:443 https", out);
    static const uint8_t mac[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    TEST_ASSERT_EQUAL(AKN_OK, net_fmt_arp_entry(0xC0A80105u, mac, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("192.168.1.5 aa:bb:cc:dd:ee:ff", out);
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, net_fmt_rtt(12000u, out, 4u));
}

static void test_connection_state(void)
{
    TEST_ASSERT_EQUAL(AKN_OK, net_conn_validate_ssid("LabNet", 6u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_conn_validate_ssid("", 0u));
    char longssid[34];
    memset(longssid, 'A', sizeof longssid);
    longssid[33] = '\0';
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_conn_validate_ssid(longssid, 33u));
    TEST_ASSERT_EQUAL(AKN_OK, net_conn_validate_password(""));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_conn_validate_password("short"));
    TEST_ASSERT_EQUAL(AKN_OK, net_conn_validate_password("labpass123"));
    TEST_ASSERT_EQUAL(NET_CONN_ERR_WRONG_PASSWORD, net_conn_reason_to_error(202));
    TEST_ASSERT_EQUAL(NET_CONN_ERR_WRONG_PASSWORD, net_conn_reason_to_error(15));
    TEST_ASSERT_EQUAL(NET_CONN_ERR_NO_AP, net_conn_reason_to_error(201));
    TEST_ASSERT_EQUAL(NET_CONN_ERR_TIMEOUT, net_conn_reason_to_error(200));
    TEST_ASSERT_EQUAL(NET_CONN_ERR_NONE, net_conn_reason_to_error(8));

    net_conn_t c;
    net_conn_init(&c, 0u);
    TEST_ASSERT_EQUAL_UINT32(NET_CONN_TIMEOUT_MS, c.timeout_ms);
    net_conn_init(&c, 5000u);
    TEST_ASSERT_EQUAL(NET_CONN_IDLE, c.state);
    TEST_ASSERT_EQUAL(NET_CONN_ERR_NONE, net_conn_begin(&c, 1000u));
    TEST_ASSERT_EQUAL(NET_CONN_CONNECTING, c.state);
    TEST_ASSERT_EQUAL(NET_CONN_ERR_NONE, c.error);
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, net_conn_begin(&c, 2000u));
    TEST_ASSERT_EQUAL(NET_CONN_CONNECTING, net_conn_tick(&c, 5000999u));
    TEST_ASSERT_EQUAL(NET_CONN_FAILED, net_conn_tick(&c, 5001000u));
    TEST_ASSERT_EQUAL(NET_CONN_ERR_TIMEOUT, c.error);

    net_conn_init(&c, 5000u);
    TEST_ASSERT_EQUAL(AKN_OK, net_conn_begin(&c, 100u));
    net_conn_on_connected(&c, 200u);
    TEST_ASSERT_EQUAL(NET_CONN_CONNECTED, c.state);
    net_conn_on_disconnected(&c, 300u, 202);
    TEST_ASSERT_EQUAL(NET_CONN_DISCONNECTED, c.state);
    TEST_ASSERT_EQUAL(NET_CONN_ERR_WRONG_PASSWORD, c.error);

    net_conn_init(&c, 5000u);
    TEST_ASSERT_EQUAL(AKN_OK, net_conn_begin(&c, 100u));
    net_conn_on_disconnected(&c, 200u, 201);
    TEST_ASSERT_EQUAL(NET_CONN_FAILED, c.state);
    TEST_ASSERT_EQUAL(NET_CONN_ERR_NO_AP, c.error);
    TEST_ASSERT_EQUAL_STRING("wrong password", net_conn_error_str(NET_CONN_ERR_WRONG_PASSWORD));
    TEST_ASSERT_EQUAL_STRING("connecting", net_conn_state_str(NET_CONN_CONNECTING));
}

typedef struct {
    int sends;
    int replies;
    bool last_ok;
    uint32_t last_rtt;
    uint32_t last_ip;
    net_op_target_t sent[NET_OP_MAX_TARGETS];
    akn_err_t send_err;
} op_ctx_t;

static akn_err_t op_send(void *ctx, const net_op_target_t *t, uint64_t now_us)
{
    (void)now_us;
    op_ctx_t *c = ctx;
    if (c->send_err != AKN_OK) {
        return c->send_err;
    }
    if (c->sends < (int)NET_OP_MAX_TARGETS) {
        c->sent[c->sends] = *t;
    }
    c->sends++;
    return AKN_OK;
}

static void op_reply_cb(void *ctx, const net_op_target_t *t, bool ok, uint32_t rtt_us)
{
    op_ctx_t *c = ctx;
    c->replies++;
    c->last_ok = ok;
    c->last_rtt = rtt_us;
    c->last_ip = t->ip;
}

static void test_operation_state_machine(void)
{
    static const net_op_target_t k_targets[] = {
        {.ip = 0xC0A80101u, .port = 80u},
        {.ip = 0xC0A80102u, .port = 443u},
    };
    net_op_t op;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_op_init(&op, k_targets, 0u, 100u, 0u, 5000u, op_send, op_reply_cb, NULL));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_op_init(&op, k_targets, 2u, 5u, 0u, 5000u, op_send, op_reply_cb, NULL));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_op_init(&op, k_targets, 2u, 100u, 0u, 500u, op_send, op_reply_cb, NULL));

    op_ctx_t ctx;
    memset(&ctx, 0, sizeof ctx);
    TEST_ASSERT_EQUAL(AKN_OK,
                      net_op_init(&op, k_targets, 2u, 100u, 0u, 5000u, op_send, op_reply_cb,
                                  &ctx));
    TEST_ASSERT_EQUAL(NET_OP_IDLE, net_op_tick(&op, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, net_op_start(&op, 1000u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, net_op_start(&op, 1000u));
    TEST_ASSERT_EQUAL(NET_OP_RUNNING, net_op_tick(&op, 1000u));
    TEST_ASSERT_EQUAL_INT(1, ctx.sends);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, ctx.sent[0].ip);
    TEST_ASSERT_EQUAL(NET_OP_RUNNING, net_op_tick(&op, 1500u)); /* in flight */
    TEST_ASSERT_EQUAL_INT(1, ctx.sends);
    TEST_ASSERT_TRUE(net_op_reply(&op, 2000u, true, 450u));
    TEST_ASSERT_EQUAL_INT(1, ctx.replies);
    TEST_ASSERT_TRUE(ctx.last_ok);
    TEST_ASSERT_EQUAL_UINT32(450, ctx.last_rtt);
    TEST_ASSERT_EQUAL_UINT32(1, op.ok);
    TEST_ASSERT_EQUAL_UINT32(1, op.done);
    TEST_ASSERT_EQUAL(NET_OP_RUNNING, net_op_tick(&op, 2000u));
    TEST_ASSERT_EQUAL_INT(2, ctx.sends);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80102u, ctx.sent[1].ip);
    /* No reply: per-target timeout at 102000 us resolves it and completes. */
    TEST_ASSERT_EQUAL(NET_OP_RUNNING, net_op_tick(&op, 50000u));
    TEST_ASSERT_EQUAL(NET_OP_DONE, net_op_tick(&op, 102000u));
    TEST_ASSERT_EQUAL_INT(2, ctx.replies);
    TEST_ASSERT_FALSE(ctx.last_ok);
    TEST_ASSERT_EQUAL_UINT32(2, op.done);
    TEST_ASSERT_EQUAL_UINT32(1, op.timeouts);
    TEST_ASSERT_FALSE(net_op_reply(&op, 1400u, true, 10u));
    TEST_ASSERT_EQUAL(NET_OP_DONE, net_op_tick(&op, 5000u));

    /* Stop path. */
    memset(&ctx, 0, sizeof ctx);
    TEST_ASSERT_EQUAL(AKN_OK,
                      net_op_init(&op, k_targets, 2u, 100u, 0u, 5000u, op_send, op_reply_cb,
                                  &ctx));
    TEST_ASSERT_EQUAL(AKN_OK, net_op_start(&op, 0u));
    (void)net_op_tick(&op, 0u);
    TEST_ASSERT_TRUE(net_op_stop(&op, 10u));
    TEST_ASSERT_FALSE(net_op_stop(&op, 20u));
    TEST_ASSERT_EQUAL(NET_OP_STOPPED, net_op_tick(&op, 5000u));

    /* Overall duration cap. */
    memset(&ctx, 0, sizeof ctx);
    TEST_ASSERT_EQUAL(AKN_OK,
                      net_op_init(&op, k_targets, 2u, 5000u, 0u, 1000u, op_send, op_reply_cb,
                                  &ctx));
    TEST_ASSERT_EQUAL(AKN_OK, net_op_start(&op, 0u));
    TEST_ASSERT_EQUAL(NET_OP_RUNNING, net_op_tick(&op, 0u));
    TEST_ASSERT_EQUAL(NET_OP_TIMEOUT, net_op_tick(&op, 1000001u));

    /* Send failure counts and completes a single-target op. */
    memset(&ctx, 0, sizeof ctx);
    ctx.send_err = AKN_ERR_IO;
    TEST_ASSERT_EQUAL(AKN_OK,
                      net_op_init(&op, k_targets, 1u, 100u, 0u, 5000u, op_send, op_reply_cb,
                                  &ctx));
    TEST_ASSERT_EQUAL(AKN_OK, net_op_start(&op, 0u));
    TEST_ASSERT_EQUAL(NET_OP_DONE, net_op_tick(&op, 0u));
    TEST_ASSERT_EQUAL_UINT32(1, op.done);
    TEST_ASSERT_EQUAL_UINT32(1, op.errors);
    TEST_ASSERT_EQUAL_INT(1, ctx.replies);
    TEST_ASSERT_EQUAL_STRING("stopped", net_op_state_str(NET_OP_STOPPED));
}

static void test_report_format_and_names(void)
{
    net_report_t r;
    net_report_init(&r);
    TEST_ASSERT_FALSE(net_report_has_data(&r));
    r.has_local = true;
    r.local_ip = 0xC0A80132u;
    r.has_subnet = true;
    TEST_ASSERT_EQUAL(AKN_OK, net_subnet_from_cidr("192.168.1.10/24", &r.subnet));
    r.has_ping = true;
    r.ping_subnet = r.subnet;
    net_sweep_result_init(&r.ping);
    r.ping.probes = 254u;
    r.ping.timeouts = 253u;
    TEST_ASSERT_TRUE(net_sweep_result_add(&r.ping, 0xC0A80101u, 12000u));
    r.has_arp = true;
    r.arp_count = 1u;
    r.arp[0].ip = 0xC0A80101u;
    static const uint8_t mac[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    memcpy(r.arp[0].mac, mac, 6u);
    r.has_ports = true;
    r.port_host = 0xC0A80101u;
    net_portscan_result_init(&r.ports);
    TEST_ASSERT_TRUE(net_portscan_result_record(&r.ports, 0xC0A80101u, 443u, NET_PORT_OPEN));
    r.has_dns = true;
    r.dns_type = NET_DNS_A;
    r.dns_ok = true;
    r.dns.rcode = NET_DNS_RCODE_OK;
    r.dns.answer_count = 1u;
    r.dns.types[0] = NET_DNS_A;
    r.dns.ttl[0] = 300u;
    r.dns.data[0].a = 0xC0000207u;

    char out[1024];
    size_t len = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, net_report_format(&r, out, sizeof out, &len));
    TEST_ASSERT_EQUAL_UINT32(strlen(out), len);
    TEST_ASSERT_NOT_NULL(strstr(out, "akn-net 1\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "local 192.168.1.50\n"));
    TEST_ASSERT_NOT_NULL(
        strstr(out, "subnet 192.168.1.0/24 network 192.168.1.0 broadcast 192.168.1.255 "
                    "range 192.168.1.1-192.168.1.254 hosts 254\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "ping 192.168.1.0/24 probes 254 live 1 timeouts 253\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "host 192.168.1.1 12 ms\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "entry 192.168.1.1 00:11:22:33:44:55\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "portscan 192.168.1.1 scanned 1 open 1\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "port 192.168.1.1:443 https\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "dns A rcode OK answers 1\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "answer A 192.0.2.7 300\n"));
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, net_report_format(&r, out, 32u, &len));

    char name[16];
    net_report_next_name(0u, name, sizeof name);
    TEST_ASSERT_EQUAL_STRING("net_0001.txt", name);
    net_report_next_name(41u, name, sizeof name);
    TEST_ASSERT_EQUAL_STRING("net_0042.txt", name);
    uint32_t num = 0u;
    TEST_ASSERT_TRUE(net_report_parse_name("net_0042.txt", &num));
    TEST_ASSERT_EQUAL_UINT32(42, num);
    TEST_ASSERT_FALSE(net_report_parse_name("wifi_0042.txt", &num));
    TEST_ASSERT_FALSE(net_report_parse_name("net_abc.txt", &num));
    TEST_ASSERT_FALSE(net_report_parse_name("net_0001.bin", &num));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ipv4_and_masks);
    RUN_TEST(test_subnet_math);
    RUN_TEST(test_sweep_plan_and_result);
    RUN_TEST(test_port_scan_plan);
    RUN_TEST(test_dns_query_and_response);
    RUN_TEST(test_formatting);
    RUN_TEST(test_connection_state);
    RUN_TEST(test_operation_state_machine);
    RUN_TEST(test_report_format_and_names);
    return UNITY_END();
}
