/*
 * test_net_http_tls.c — pure Network Toolkit HTTP and TLS formatting cores
 * (TASKS.md AKN-0017, ADR-0066): URL/host parsing, GET/HEAD request build,
 * response parsing (status/headers/content-length/chunked/preview/binary),
 * truncation and fuzz-style bounds, and TLS certificate metadata formatting
 * (subject/issuer/validity/SAN/key/summary/chain).
 */
#include <stdlib.h>
#include <string.h>

#include "unity.h"
#include "net_http.h"
#include "net_tls_fmt.h"

void setUp(void)
{}
void tearDown(void)
{}

static void test_url_and_host_port_parse(void)
{
    net_http_request_t r;
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_url("http://example.com/a?b=1", &r));
    TEST_ASSERT_FALSE(r.tls);
    TEST_ASSERT_EQUAL_UINT16(80, r.port);
    TEST_ASSERT_EQUAL_STRING("example.com", r.host);
    TEST_ASSERT_EQUAL_STRING("/a?b=1", r.path);
    TEST_ASSERT_EQUAL(NET_HTTP_METHOD_GET, r.method);

    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_url("https://192.168.1.5:8443/", &r));
    TEST_ASSERT_TRUE(r.tls);
    TEST_ASSERT_EQUAL_UINT16(8443, r.port);
    TEST_ASSERT_EQUAL_STRING("192.168.1.5", r.host);
    TEST_ASSERT_EQUAL_STRING("/", r.path);

    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_url("https://example.com", &r));
    TEST_ASSERT_EQUAL_UINT16(443, r.port);
    TEST_ASSERT_EQUAL_STRING("/", r.path);

    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_url("192.168.1.1", &r));
    TEST_ASSERT_FALSE(r.tls);
    TEST_ASSERT_EQUAL_UINT16(80, r.port);
    TEST_ASSERT_EQUAL_STRING("/", r.path);

    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_url("example.com:8080/x", &r));
    TEST_ASSERT_EQUAL_UINT16(8080, r.port);
    TEST_ASSERT_EQUAL_STRING("/x", r.path);

    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("ftp://example.com/", &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("http://", &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("", &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url(NULL, &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("http://a b/", &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("http://host:0/", &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("http://host:65536/", &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("http://host:/", &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("[::1]/", &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("http://ho..st/", &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("http://host/a b", &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_url("http://host/a\x01", &r));

    char host[NET_HTTP_HOST_MAX];
    uint16_t port = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_host_port("example.com", host, sizeof host, 443u,
                                                       &port));
    TEST_ASSERT_EQUAL_STRING("example.com", host);
    TEST_ASSERT_EQUAL_UINT16(443, port);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_host_port("10.0.0.1:8443", host, sizeof host,
                                                       443u, &port));
    TEST_ASSERT_EQUAL_STRING("10.0.0.1", host);
    TEST_ASSERT_EQUAL_UINT16(8443, port);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_http_parse_host_port("host:0", host, sizeof host, 443u, &port));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_http_parse_host_port("host:1:2", host, sizeof host, 443u, &port));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_http_parse_host_port("", host, sizeof host, 443u, &port));
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, net_http_parse_host_port(
                                             "example.com", host, 5u, 443u, &port));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_http_parse_host_port("example.com", host, sizeof host, 0u, &port));
}

static void test_request_build(void)
{
    net_http_request_t r;
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_url("http://example.com/path?x=1", &r));
    char out[NET_HTTP_REQ_MAX];
    size_t len = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, net_http_build_request(&r, out, sizeof out, &len));
    TEST_ASSERT_EQUAL_UINT32(strlen(out), len);
    TEST_ASSERT_EQUAL_STRING("GET /path?x=1 HTTP/1.1\r\n"
                             "Host: example.com\r\n"
                             "User-Agent: AKN-ONE/1\r\n"
                             "Accept: */*\r\n"
                             "Connection: close\r\n\r\n",
                             out);

    r.method = NET_HTTP_METHOD_HEAD;
    TEST_ASSERT_EQUAL(AKN_OK, net_http_build_request(&r, out, sizeof out, &len));
    TEST_ASSERT_EQUAL_STRING("HEAD /path?x=1 HTTP/1.1\r\n"
                             "Host: example.com\r\n"
                             "User-Agent: AKN-ONE/1\r\n"
                             "Accept: */*\r\n"
                             "Connection: close\r\n\r\n",
                             out);

    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_url("https://example.com:8443/", &r));
    r.method = NET_HTTP_METHOD_GET;
    TEST_ASSERT_EQUAL(AKN_OK, net_http_build_request(&r, out, sizeof out, &len));
    TEST_ASSERT_NOT_NULL(strstr(out, "Host: example.com:8443\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "User-Agent: AKN-ONE/1\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "Connection: close\r\n\r\n"));

    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_url("https://example.com/", &r));
    TEST_ASSERT_EQUAL(AKN_OK, net_http_build_request(&r, out, sizeof out, &len));
    TEST_ASSERT_NOT_NULL(strstr(out, "Host: example.com\r\n"));

    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, net_http_build_request(&r, out, 20u, &len));
    /* CR/LF injection and malformed fields are refused. */
    r = (net_http_request_t){.tls = false,
                             .method = NET_HTTP_METHOD_GET,
                             .host = "bad\r\nHost: x",
                             .port = 80u,
                             .path = "/"};
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_build_request(&r, out, sizeof out, &len));
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_url("http://example.com/", &r));
    r.path[0] = 'x';
    out[0] = 'Z';
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_build_request(&r, out, sizeof out, &len));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_build_request(NULL, out, sizeof out, &len));
}

static void test_response_parse_vectors(void)
{
    const char *raw_small = "HTTP/1.1 200 OK\r\n"
                            "Content-Type: text/plain\r\n"
                            "Content-Length: 5\r\n"
                            "\r\n"
                            "hello";
    net_http_response_t r;
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)raw_small,
                                                      strlen(raw_small), false, true, &r));
    TEST_ASSERT_EQUAL_UINT16(200, r.status);
    TEST_ASSERT_EQUAL_STRING("OK", r.reason);
    TEST_ASSERT_FALSE(r.http10);
    TEST_ASSERT_EQUAL_UINT8(2, r.header_count);
    TEST_ASSERT_EQUAL_STRING("Content-Type: text/plain", r.headers[0]);
    TEST_ASSERT_EQUAL_STRING("Content-Length: 5", r.headers[1]);
    TEST_ASSERT_TRUE(r.has_content_length);
    TEST_ASSERT_EQUAL_UINT32(5, r.content_length);
    TEST_ASSERT_FALSE(r.chunked);
    TEST_ASSERT_FALSE(r.body_binary);
    TEST_ASSERT_TRUE(r.body_complete);
    TEST_ASSERT_FALSE(r.body_preview_only);
    TEST_ASSERT_EQUAL_UINT32(5, r.body_len);
    TEST_ASSERT_EQUAL_UINT32(5, r.body_bytes);
    TEST_ASSERT_EQUAL_MEMORY("hello", r.body, 5u);

    char line[128];
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_status(&r, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("HTTP 200 OK", line);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_header(&r, 1u, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("Content-Length: 5", line);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_format_header(&r, 2u, line, sizeof line));
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_body_summary(&r, false, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("body 5 B", line);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_body_summary(&r, true, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("body 0 B (HEAD)", line);

    /* HTTP/1.0 and empty reason. */
    const char *raw10 = "HTTP/1.0 204\r\n\r\n";
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)raw10, strlen(raw10),
                                                      false, true, &r));
    TEST_ASSERT_EQUAL_UINT16(204, r.status);
    TEST_ASSERT_EQUAL_STRING("", r.reason);
    TEST_ASSERT_TRUE(r.http10);
    TEST_ASSERT_EQUAL_UINT8(0, r.header_count);
    TEST_ASSERT_TRUE(r.body_complete);
    TEST_ASSERT_EQUAL_UINT32(0, r.body_len);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_status(&r, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("HTTP 204", line);

    /* HEAD ignores the body even when the server sends one. */
    const char *raw_head = "HTTP/1.1 200 OK\r\nContent-Length: 123\r\n\r\nignored";
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)raw_head,
                                                      strlen(raw_head), true, true, &r));
    TEST_ASSERT_EQUAL_UINT32(123, r.content_length);
    TEST_ASSERT_EQUAL_UINT32(0, r.body_len);
    TEST_ASSERT_TRUE(r.body_complete);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_body_summary(&r, true, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("body 0 B (HEAD)", line);

    /* Case-insensitive headers, LF-only line endings. */
    const char *raw_lf = "HTTP/1.1 301 Moved\n"
                         "content-length: 2\n"
                         "Location: /x\n"
                         "\n"
                         "ok";
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)raw_lf,
                                                      strlen(raw_lf), false, true, &r));
    TEST_ASSERT_EQUAL_UINT16(301, r.status);
    TEST_ASSERT_EQUAL_UINT32(2, r.content_length);
    TEST_ASSERT_EQUAL_UINT32(2, r.body_len);

    /* Empty reason/malformed status lines. */
    const char *bad1 = "HTTP/1.1 20 OK\r\n\r\n";
    const char *bad2 = "HTTP/2 200 OK\r\n\r\n";
    const char *bad3 = "HTTP/1.1 999 X\r\n\r\n";
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_response(
                                               (const uint8_t *)bad1, strlen(bad1), false,
                                               true, &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_response(
                                               (const uint8_t *)bad2, strlen(bad2), false,
                                               true, &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_response(
                                               (const uint8_t *)bad3, strlen(bad3), false,
                                               true, &r));
    const char *badh = "HTTP/1.1 200 OK\r\nBadHeader\r\n\r\n";
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_response(
                                               (const uint8_t *)badh, strlen(badh), false,
                                               true, &r));
    const char *badcl = "HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n";
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_response(
                                               (const uint8_t *)badcl, strlen(badcl), false,
                                               true, &r));
    const char *badcl2 = "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n"
                         "Content-Length: 5\r\n\r\n";
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_response(
                                               (const uint8_t *)badcl2, strlen(badcl2), false,
                                               true, &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_response(
                                               (const uint8_t *)"", 0u, false, true, &r));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_response(NULL, 10u, false, true, &r));
}

static void test_response_bounds_and_chunked(void)
{
    net_http_response_t r;
    char line[128];

    /* Body longer than the preview cap: honest preview-only marking. */
    char *big = (char *)malloc(NET_HTTP_PREVIEW_MAX + 512u);
    TEST_ASSERT_NOT_NULL(big);
    int hdr = snprintf(big, 128u, "HTTP/1.1 200 OK\r\nContent-Length: %u\r\n\r\n",
                       (unsigned)(NET_HTTP_PREVIEW_MAX + 100u));
    memset(big + hdr, 'A', NET_HTTP_PREVIEW_MAX + 100u);
    TEST_ASSERT_EQUAL(AKN_OK,
                      net_http_parse_response((const uint8_t *)big,
                                              (size_t)hdr + NET_HTTP_PREVIEW_MAX + 100u, false,
                                              true, &r));
    TEST_ASSERT_EQUAL_UINT32(NET_HTTP_PREVIEW_MAX, r.body_len);
    TEST_ASSERT_TRUE(r.body_preview_only);
    TEST_ASSERT_TRUE(r.body_complete);
    TEST_ASSERT_FALSE(r.body_binary);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_body_summary(&r, false, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("body 612 B (preview 512 B)", line);
    free(big);

    /* Content-Length larger than received: incomplete. */
    const char *trunc = "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nabc";
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)trunc,
                                                      strlen(trunc), false, false, &r));
    TEST_ASSERT_FALSE(r.body_complete);
    TEST_ASSERT_EQUAL_UINT32(3, r.body_bytes);
    TEST_ASSERT_EQUAL_INT(3, r.body_len);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_body_summary(&r, false, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("body 3/10 B (incomplete)", line);

    /* Unframed body: complete only at EOF. */
    const char *unframed = "HTTP/1.1 200 OK\r\n\r\nabcdef";
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)unframed,
                                                      strlen(unframed), false, false, &r));
    TEST_ASSERT_FALSE(r.body_complete);
    TEST_ASSERT_EQUAL_UINT32(6, r.body_len);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)unframed,
                                                      strlen(unframed), false, true, &r));
    TEST_ASSERT_TRUE(r.body_complete);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_body_summary(&r, false, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("body 6 B", line);

    /* Binary marker (NUL/control bytes). */
    const uint8_t bin[] = "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nA\0\1B";
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response(bin, sizeof bin - 1u, false, true, &r));
    TEST_ASSERT_TRUE(r.body_binary);
    TEST_ASSERT_EQUAL_UINT32(4, r.body_len);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_body_summary(&r, false, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("binary body 4 B", line);

    /* Chunked complete (small). */
    const char *chunked = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                          "4\r\nWiki\r\n5;ext=1\r\npedia\r\n0\r\n\r\n";
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)chunked,
                                                      strlen(chunked), false, true, &r));
    TEST_ASSERT_TRUE(r.chunked);
    TEST_ASSERT_TRUE(r.body_complete);
    TEST_ASSERT_FALSE(r.chunked_preview_only);
    TEST_ASSERT_EQUAL_UINT32(9, r.body_len);
    TEST_ASSERT_EQUAL_UINT32(9, r.body_bytes);
    TEST_ASSERT_EQUAL_MEMORY("Wikipedia", r.body, 9u);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_body_summary(&r, false, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("body 9 B", line);

    /* Chunked incomplete / stopped at preview: honest "chunked (preview only)". */
    const char *chunk_part = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                             "4\r\nWiki\r\n5\r\npe";
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)chunk_part,
                                                      strlen(chunk_part), false, true, &r));
    TEST_ASSERT_TRUE(r.chunked);
    TEST_ASSERT_FALSE(r.body_complete);
    TEST_ASSERT_TRUE(r.chunked_preview_only);
    TEST_ASSERT_EQUAL_UINT32(6, r.body_len);
    TEST_ASSERT_EQUAL(AKN_OK, net_http_format_body_summary(&r, false, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("body chunked (preview only) 6 B", line);

    /* Chunked with both headers: chunked wins over content-length. */
    const char *both = "HTTP/1.1 200 OK\r\nContent-Length: 99\r\n"
                       "Transfer-Encoding: gzip, chunked\r\n\r\n2\r\nhi\r\n0\r\n\r\n";
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)both, strlen(both),
                                                      false, true, &r));
    TEST_ASSERT_TRUE(r.chunked);
    TEST_ASSERT_EQUAL_UINT32(2, r.body_len);
    TEST_ASSERT_TRUE(r.body_complete);

    /* Chunked > preview is still preview-only; malformed chunk line refused. */
    char *bigchunk = (char *)malloc(4096u);
    TEST_ASSERT_NOT_NULL(bigchunk);
    int n = snprintf(bigchunk, 256u, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                                     "300\r\n");
    memset(bigchunk + n, 'C', 0x300);
    n += 0x300;
    n += snprintf(bigchunk + n, 16u, "\r\n0\r\n\r\n");
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)bigchunk, (size_t)n,
                                                      false, true, &r));
    TEST_ASSERT_TRUE(r.body_complete);
    TEST_ASSERT_TRUE(r.chunked_preview_only);
    TEST_ASSERT_EQUAL_UINT32(NET_HTTP_PREVIEW_MAX, r.body_len);
    TEST_ASSERT_EQUAL_UINT32(0x300, r.body_bytes);
    free(bigchunk);
    const char *badchunk = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                           "zz\r\nhi\r\n0\r\n\r\n";
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_http_parse_response(
                                               (const uint8_t *)badchunk, strlen(badchunk),
                                               false, true, &r));

    /* Too many headers: stored up to the bound, flagged truncated. */
    char many[2048];
    int m = snprintf(many, sizeof many, "HTTP/1.1 200 OK\r\n");
    for (int i = 0; i < 20; i++) {
        m += snprintf(many + m, sizeof many - (size_t)m, "X-H%02d: v\r\n", i);
    }
    m += snprintf(many + m, sizeof many - (size_t)m, "Content-Length: 0\r\n\r\n");
    TEST_ASSERT_EQUAL(AKN_OK, net_http_parse_response((const uint8_t *)many, (size_t)m,
                                                      false, true, &r));
    TEST_ASSERT_EQUAL_UINT8(NET_HTTP_MAX_HEADERS, r.header_count);
    TEST_ASSERT_TRUE(r.headers_truncated);

    /* Every prefix of a valid response either parses cleanly or is rejected. */
    const char *v = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello";
    for (size_t i = 0u; i < strlen(v); i++) {
        akn_err_t e = net_http_parse_response((const uint8_t *)v, i, false, true, &r);
        TEST_ASSERT_TRUE(e == AKN_OK || e == AKN_ERR_INVALID_ARG);
    }
    /* Deterministic fuzz: mutated header bytes never crash or over-read. */
    uint8_t fuzz[64];
    for (unsigned seed = 0u; seed < 200u; seed++) {
        size_t flen = (size_t)(seed % sizeof fuzz);
        for (size_t i = 0u; i < flen; i++) {
            fuzz[i] = (uint8_t)((seed * 31u + i * 17u) & 0xFFu);
        }
        akn_err_t e = net_http_parse_response(fuzz, flen, false, seed % 2u == 0u, &r);
        TEST_ASSERT_TRUE(e == AKN_OK || e == AKN_ERR_INVALID_ARG);
    }
    TEST_ASSERT_EQUAL_STRING("http malformed", net_http_error_str(NET_HTTP_ERR_MALFORMED));
    TEST_ASSERT_EQUAL_STRING("timeout", net_http_error_str(NET_HTTP_ERR_TIMEOUT));
    TEST_ASSERT_EQUAL_STRING("tls", net_http_error_str(NET_HTTP_ERR_TLS));
    TEST_ASSERT_EQUAL_STRING("dns", net_http_error_str(NET_HTTP_ERR_DNS));
    TEST_ASSERT_EQUAL_STRING("connect", net_http_error_str(NET_HTTP_ERR_CONNECT));
    TEST_ASSERT_EQUAL_STRING("stopped", net_http_error_str(NET_HTTP_ERR_STOPPED));
}

static net_tls_time_t t_make(int y, int mo, int d, int h, int mi, int s)
{
    net_tls_time_t t = {.present = true, .year = y, .mon = mo, .day = d,
                        .hour = h, .min = mi, .sec = s};
    return t;
}

static void test_tls_metadata_formatting(void)
{
    net_tls_info_t info;
    net_tls_info_init(&info);
    TEST_ASSERT_TRUE(info.leaf.san_count == 0u);
    TEST_ASSERT_FALSE(info.chain_truncated);

    net_tls_time_t t = t_make(2026, 12, 17, 9, 5, 3);
    char out[256];
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_time(&t, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("2026-12-17 09:05:03 UTC", out);
    t.mon = 13;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_tls_format_time(&t, out, sizeof out));
    t = t_make(2026, 1, 1, 0, 0, 0);
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, net_tls_format_time(&t, out, 8u));
    t.present = false;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_tls_format_time(&t, out, sizeof out));

    net_tls_cert_t *leaf = &info.leaf;
    (void)snprintf(leaf->subject_cn, sizeof leaf->subject_cn, "example.com");
    (void)snprintf(leaf->subject_o, sizeof leaf->subject_o, "Example Org");
    (void)snprintf(leaf->subject_ou, sizeof leaf->subject_ou, "Lab");
    (void)snprintf(leaf->issuer_cn, sizeof leaf->issuer_cn, "Example CA");
    (void)snprintf(leaf->issuer_o, sizeof leaf->issuer_o, "CA Org");
    leaf->not_before = t_make(2026, 1, 1, 0, 0, 0);
    leaf->not_after = t_make(2027, 1, 1, 0, 0, 0);
    leaf->san_count = 2u;
    (void)snprintf(leaf->san_dns[0], NET_TLS_STR_MAX, "example.com");
    (void)snprintf(leaf->san_dns[1], NET_TLS_STR_MAX, "www.example.com");
    leaf->key_type = NET_TLS_KEY_RSA;
    leaf->key_bits = 2048u;

    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_subject(leaf, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("CN=example.com, O=Example Org, OU=Lab", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_issuer(leaf, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("CN=Example CA, O=CA Org", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_san(leaf, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("DNS:example.com, www.example.com", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_key(leaf, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("RSA 2048-bit", out);
    leaf->key_type = NET_TLS_KEY_EC;
    leaf->key_bits = 256u;
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_key(leaf, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("EC 256-bit", out);
    leaf->key_type = NET_TLS_KEY_UNKNOWN;
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_key(leaf, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("unknown key", out);
    leaf->key_type = NET_TLS_KEY_RSA;
    leaf->key_bits = 2048u;

    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_verify(false, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("verify: not verified (inspection)", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_verify(true, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("verify: verified", out);
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, net_tls_format_verify(false, out, 10u));

    /* Validity: valid / not yet valid / expired / clock unknown / unknown. */
    TEST_ASSERT_EQUAL(NET_TLS_VALIDITY_VALID, net_tls_check_validity(leaf, 1790000000ULL));
    TEST_ASSERT_EQUAL(NET_TLS_VALIDITY_EXPIRED, net_tls_check_validity(leaf, 1800000000ULL));
    TEST_ASSERT_EQUAL(NET_TLS_VALIDITY_NOT_YET_VALID,
                      net_tls_check_validity(leaf, 1760000000ULL));
    TEST_ASSERT_EQUAL(NET_TLS_VALIDITY_CLOCK_UNKNOWN, net_tls_check_validity(leaf, 0ULL));
    TEST_ASSERT_EQUAL(NET_TLS_VALIDITY_CLOCK_UNKNOWN, net_tls_check_validity(leaf, 5000000000ULL));
    leaf->not_after.present = false;
    TEST_ASSERT_EQUAL(NET_TLS_VALIDITY_UNKNOWN, net_tls_check_validity(leaf, 1790000000ULL));
    leaf->not_after = t_make(2027, 1, 1, 0, 0, 0);
    TEST_ASSERT_EQUAL_STRING("expired", net_tls_validity_str(NET_TLS_VALIDITY_EXPIRED));
    TEST_ASSERT_EQUAL_STRING("clock unknown",
                             net_tls_validity_str(NET_TLS_VALIDITY_CLOCK_UNKNOWN));
    TEST_ASSERT_EQUAL_STRING("RSA", net_tls_key_type_str(NET_TLS_KEY_RSA));

    /* Summary. */
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_summary(&info, 1790000000ULL, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("CN=example.com | RSA 2048-bit | valid", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_summary(&info, 0ULL, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("CN=example.com | RSA 2048-bit | clock unknown", out);

    /* SAN edge cases. */
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_san(leaf, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("DNS:example.com, www.example.com", out);
    leaf->san_count = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_san(leaf, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("none", out);
    leaf->san_count = 1u;
    leaf->san_truncated = true;
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_san(leaf, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("DNS:example.com...", out);
    leaf->san_truncated = false;
    leaf->san_count = 2u;

    /* Empty DN. */
    net_tls_cert_t empty;
    memset(&empty, 0, sizeof empty);
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_subject(&empty, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("(empty)", out);
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, net_tls_format_subject(&empty, out, 2u));

    /* Chain summary + lines. */
    info.chain_count = 2u;
    (void)snprintf(info.chain[0].subject_cn, NET_TLS_STR_MAX, "Intermediate CA");
    (void)snprintf(info.chain[1].subject_cn, NET_TLS_STR_MAX, "Root CA");
    info.chain[1].self_issued = true;
    TEST_ASSERT_EQUAL_UINT32(3, net_tls_chain_lines(&info));
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_chain_line(&info, 0u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("0 leaf CN=example.com", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_chain_line(&info, 1u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("1 issuer CN=Intermediate CA", out);
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_chain_line(&info, 2u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("2 issuer CN=Root CA", out);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      net_tls_format_chain_line(&info, 3u, out, sizeof out));
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_chain_summary(&info, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING(
        "leaf CN=example.com <- issuer CN=Intermediate CA <- issuer CN=Root CA", out);
    info.chain_truncated = true;
    TEST_ASSERT_EQUAL(AKN_OK, net_tls_format_chain_summary(&info, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING(
        "leaf CN=example.com <- issuer CN=Intermediate CA <- issuer CN=Root CA ...", out);
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, net_tls_format_chain_summary(&info, out, 10u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_url_and_host_port_parse);
    RUN_TEST(test_request_build);
    RUN_TEST(test_response_parse_vectors);
    RUN_TEST(test_response_bounds_and_chunked);
    RUN_TEST(test_tls_metadata_formatting);
    return UNITY_END();
}
