/*
 * test_web_http_core.c — host tests for the pure Web UI HTTP core
 * (TASKS.md AKN-0037, ADR-0085): bounded parser, route table, query/form
 * decoding, session cookie, login attempt lockout, CSRF on POST, response
 * security headers, HTML/JSON escaping, fixed pages and secret generation.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "web_http_core.h"

static uint32_t s_rng_state;

static uint32_t rng_test(void *ctx)
{
    (void)ctx;
    s_rng_state = s_rng_state * 1664525u + 1013904223u;
    return s_rng_state;
}

void setUp(void) {}
void tearDown(void) {}

static const char *k_pw = "LAB23456";
static web_http_ctx_t s_ctx;
static char s_resp[8192];

static void beforeEach(void)
{
    s_rng_state = 0x12345678u;
    TEST_ASSERT_EQUAL(AKN_OK, web_http_init(&s_ctx, k_pw, rng_test, NULL));
    memset(s_resp, 0, sizeof s_resp);
}

static size_t request(const char *method, const char *target, const char *cookie,
                      const char *body, char *out, size_t cap)
{
    char raw[2048];
    size_t o = 0u;
    o += (size_t)snprintf(raw + o, sizeof raw - o, "%s %s HTTP/1.1\r\nHost: 192.168.4.1\r\n",
                          method, target);
    if (cookie != NULL) {
        o += (size_t)snprintf(raw + o, sizeof raw - o, "Cookie: %s\r\n", cookie);
    }
    if (body != NULL) {
        o += (size_t)snprintf(raw + o, sizeof raw - o,
                              "Content-Type: application/x-www-form-urlencoded\r\n"
                              "Content-Length: %zu\r\n",
                              strlen(body));
    }
    o += (size_t)snprintf(raw + o, sizeof raw - o, "\r\n");
    if (body != NULL) {
        o += (size_t)snprintf(raw + o, sizeof raw - o, "%s", body);
    }
    return web_http_handle(&s_ctx, 1000u, raw, o, NULL, out, cap);
}

static bool find_header_value(const char *resp, const char *header, const char *prefix,
                              char *out, size_t cap)
{
    const char *line = strstr(resp, header);
    if (line == NULL) {
        return false;
    }
    line += strlen(header);
    line += strlen(prefix);
    const char *end = strstr(line, "\r\n");
    if (end == NULL) {
        return false;
    }
    const char *semi = strchr(line, ';');
    if (semi != NULL && semi < end) {
        end = semi;
    }
    size_t n = (size_t)(end - line);
    if (n + 1u > cap) {
        return false;
    }
    memcpy(out, line, n);
    out[n] = '\0';
    return true;
}

static bool extract_csrf_hidden(const char *resp, char *out, size_t cap)
{
    const char *p = strstr(resp, "name=\"_csrf\" value=\"");
    if (p == NULL) {
        return false;
    }
    p += strlen("name=\"_csrf\" value=\"");
    const char *end = strchr(p, '"');
    if (end == NULL) {
        return false;
    }
    size_t n = (size_t)(end - p);
    if (n + 1u > cap) {
        return false;
    }
    memcpy(out, p, n);
    out[n] = '\0';
    return true;
}

static void get_login_form(char *csrf, size_t csrf_cap, char *cookie, size_t cookie_cap)
{
    size_t n = request("GET", "/login", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_GREATER_THAN(0u, n);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "HTTP/1.1 200 OK"));
    TEST_ASSERT_TRUE(extract_csrf_hidden(s_resp, csrf, csrf_cap));
    TEST_ASSERT_TRUE(find_header_value(s_resp, "Set-Cookie: ", "akncsrf=", cookie, cookie_cap));
}

static void test_parse_valid_get_and_query(void)
{
    web_request_t req;
    const char *raw = "GET /login?next=%2Fhome&x=1+2 HTTP/1.1\r\nHost: 192.168.4.1\r\n"
                      "Cookie: a=1; akncsrf=deadbeef\r\n\r\n";
    TEST_ASSERT_EQUAL_INT(WEB_PARSE_OK,
                          web_http_parse(raw, strlen(raw), &req));
    TEST_ASSERT_EQUAL_INT(WEB_METHOD_GET, req.method);
    TEST_ASSERT_EQUAL_STRING("/login", req.path);
    TEST_ASSERT_EQUAL_STRING("next=%2Fhome&x=1+2", req.query);
    TEST_ASSERT_TRUE(req.has_cookie);
    TEST_ASSERT_EQUAL_UINT32(0u, req.content_length);
    char v[32];
    TEST_ASSERT_TRUE(web_query_get(&req, "next", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("/home", v);
    TEST_ASSERT_TRUE(web_query_get(&req, "x", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("1 2", v);
    TEST_ASSERT_FALSE(web_query_get(&req, "missing", v, sizeof v));
    TEST_ASSERT_TRUE(web_cookie_get(req.cookie, "akncsrf", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("deadbeef", v);
    TEST_ASSERT_TRUE(web_cookie_get(req.cookie, "a", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("1", v);
    TEST_ASSERT_FALSE(web_cookie_get(req.cookie, "nope", v, sizeof v));
}

static void test_parse_post_body_and_incomplete(void)
{
    const char *head = "POST /login HTTP/1.1\r\nContent-Length: 10\r\n\r\n";
    web_request_t req;
    size_t hlen = strlen(head);
    TEST_ASSERT_EQUAL_INT(WEB_PARSE_INCOMPLETE, web_http_parse(head, hlen, &req));
    const char *full = "POST /login HTTP/1.1\r\nContent-Length: 10\r\n\r\npw=abc&x=y";
    TEST_ASSERT_EQUAL_INT(WEB_PARSE_OK, web_http_parse(full, strlen(full), &req));
    TEST_ASSERT_EQUAL_INT(WEB_METHOD_POST, req.method);
    TEST_ASSERT_EQUAL_UINT32(10u, req.content_length);
    TEST_ASSERT_EQUAL_size_t(10u, req.body_len);
    char v[16];
    TEST_ASSERT_TRUE(web_form_get(req.body, req.body_len, "pw", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("abc", v);
    TEST_ASSERT_TRUE(web_form_get(req.body, req.body_len, "x", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("y", v);
}

static void test_parse_rejects_bad_requests(void)
{
    web_request_t req;
    const char *bad_lines[] = {
        "GET / HTTP/1.0\r\n\r\n",
        "GET /\r\n\r\n",
        "GET  / HTTP/1.1\r\n\r\n",
        "GET http://x/ HTTP/1.1\r\n\r\n",
        "GET / HTTP/1.1\r\nBadHeader\r\n\r\n",
        "GET / HTTP/1.1\r\n Content-Length: 1\r\n\r\n",
        "POST / HTTP/1.1\r\nContent-Length: abc\r\n\r\n",
        "POST / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nx",
        "POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n",
        "GET /%ZZ HTTP/1.1\r\n\r\n",
    };
    for (size_t i = 0; i < sizeof bad_lines / sizeof bad_lines[0]; i++) {
        web_parse_status_t ps = web_http_parse(bad_lines[i], strlen(bad_lines[i]), &req);
        TEST_ASSERT_MESSAGE(ps == WEB_PARSE_BAD, bad_lines[i]);
    }
    /* Other methods parse as OTHER (route answers 405). */
    const char *put = "PUT / HTTP/1.1\r\n\r\n";
    TEST_ASSERT_EQUAL_INT(WEB_PARSE_OK, web_http_parse(put, strlen(put), &req));
    TEST_ASSERT_EQUAL_INT(WEB_METHOD_OTHER, req.method);
}

static void test_parse_limits_headers_and_sizes(void)
{
    web_request_t req;
    /* 17 headers -> 431. */
    char big[4096];
    size_t o = (size_t)snprintf(big, sizeof big, "GET / HTTP/1.1\r\n");
    for (int i = 0; i < 17; i++) {
        o += (size_t)snprintf(big + o, sizeof big - o, "X-H%d: v\r\n", i);
    }
    o += (size_t)snprintf(big + o, sizeof big - o, "\r\n");
    TEST_ASSERT_EQUAL_INT(WEB_PARSE_TOO_MANY_HEADERS, web_http_parse(big, o, &req));

    /* Exactly 16 headers is fine. */
    o = (size_t)snprintf(big, sizeof big, "GET / HTTP/1.1\r\n");
    for (int i = 0; i < 16; i++) {
        o += (size_t)snprintf(big + o, sizeof big - o, "X-H%d: v\r\n", i);
    }
    o += (size_t)snprintf(big + o, sizeof big - o, "\r\n");
    TEST_ASSERT_EQUAL_INT(WEB_PARSE_OK, web_http_parse(big, o, &req));

    /* Header block larger than 8 KB -> 431. */
    char huge[WEB_HTTP_MAX_REQUEST + 64];
    memset(huge, 'A', sizeof huge);
    memcpy(huge, "GET / HTTP/1.1\r\n", 16);
    TEST_ASSERT_EQUAL_INT(WEB_PARSE_HEADER_TOO_LARGE,
                          web_http_parse(huge, WEB_HTTP_MAX_REQUEST, &req));

    /* Body over 1 KB -> 413. */
    const char *cl_big = "POST /login HTTP/1.1\r\nContent-Length: 1025\r\n\r\n";
    TEST_ASSERT_EQUAL_INT(WEB_PARSE_BODY_TOO_LARGE, web_http_parse(cl_big, strlen(cl_big), &req));

    /* Header block + body over 8 KB -> 413. */
    static char total_big[9000];
    const char *hdr = "POST /login HTTP/1.1\r\nX-Pad: ";
    size_t hlen = strlen(hdr);
    memcpy(total_big, hdr, hlen);
    memset(total_big + hlen, 'b', 7500u);
    const char *tail = "\r\nContent-Length: 1024\r\n\r\n";
    memcpy(total_big + hlen + 7500u, tail, strlen(tail));
    size_t total_len = hlen + 7500u + strlen(tail) + 1024u;
    TEST_ASSERT_GREATER_THAN(WEB_HTTP_MAX_REQUEST - 1024, total_len);
    TEST_ASSERT_EQUAL_INT(WEB_PARSE_BODY_TOO_LARGE,
                          web_http_parse(total_big, total_len, &req));
}

static void test_route_table(void)
{
    web_handler_t h = WEB_HANDLER_COUNT;
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_OK, web_route_lookup(WEB_METHOD_GET, "/", &h));
    TEST_ASSERT_EQUAL_INT(WEB_HANDLER_HOME, h);
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_OK, web_route_lookup(WEB_METHOD_GET, "/login", &h));
    TEST_ASSERT_EQUAL_INT(WEB_HANDLER_LOGIN_GET, h);
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_OK, web_route_lookup(WEB_METHOD_POST, "/login", &h));
    TEST_ASSERT_EQUAL_INT(WEB_HANDLER_LOGIN_POST, h);
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_METHOD, web_route_lookup(WEB_METHOD_POST, "/", &h));
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_NONE, web_route_lookup(WEB_METHOD_GET, "/nope", &h));
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_METHOD, web_route_lookup(WEB_METHOD_OTHER, "/login", &h));
}

static void test_escape_helpers(void)
{
    char out[64];
    TEST_ASSERT_EQUAL_size_t(strlen("&lt;a&gt;&amp;&quot;&#39;"),
                             web_html_escape("<a>&\"'", out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("&lt;a&gt;&amp;&quot;&#39;", out);
    TEST_ASSERT_TRUE(web_html_escape("abcdef", out, 4u) == 3u);
    TEST_ASSERT_EQUAL_STRING("abc", out);

    TEST_ASSERT_EQUAL_size_t(strlen("a\\\"b\\\\c\\n\\u0001"),
                             web_json_escape("a\"b\\c\n\x01", out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("a\\\"b\\\\c\\n\\u0001", out);
    TEST_ASSERT_TRUE(web_json_escape("abcdef", out, 4u) == 3u);
    TEST_ASSERT_EQUAL_STRING("abc", out);
}

static void test_response_builder_headers(void)
{
    web_response_opts_t opts = {.set_cookie = "aknweb=abc; Path=/; HttpOnly",
                                .location = "/",
                                .retry_after = "60",
                                .allow = "GET, POST"};
    size_t n = web_response_build(s_resp, sizeof s_resp, 303, "", 0u, &opts);
    TEST_ASSERT_GREATER_THAN(0u, n);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 303 See Other\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Content-Type: text/html; charset=utf-8\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Content-Length: 0\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Cache-Control: no-store\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "X-Content-Type-Options: nosniff\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "X-Frame-Options: DENY\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp,
                                "Content-Security-Policy: default-src 'none'; "
                                "style-src 'unsafe-inline'\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Set-Cookie: aknweb=abc; Path=/; HttpOnly\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Location: /\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Retry-After: 60\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Allow: GET, POST\r\n"));
    TEST_ASSERT_EQUAL_size_t(n, strlen(s_resp));

    /* Small buffers fail cleanly instead of truncating. */
    TEST_ASSERT_EQUAL_size_t(0u, web_response_build(s_resp, 16u, 200, "x", 1u, NULL));
    s_resp[0] = 'z';
    TEST_ASSERT_EQUAL_size_t(0u, web_response_build(s_resp, 1u, 200, "x", 1u, NULL));
    TEST_ASSERT_EQUAL_CHAR('\0', s_resp[0]);

    size_t n2 = web_response_build(s_resp, sizeof s_resp, 200, "hi", 2u, NULL);
    TEST_ASSERT_GREATER_THAN(0u, n2);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "HTTP/1.1 200 OK\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Content-Length: 2\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "\r\n\r\nhi"));
}

static void test_secret_and_token_helpers(void)
{
    char secret[16];
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      web_secret_generate(secret, 8u, rng_test, NULL)); /* too small for NUL */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, web_secret_generate(secret, sizeof secret, NULL, NULL));
    TEST_ASSERT_EQUAL(AKN_OK, web_secret_generate(secret, sizeof secret, rng_test, NULL));
    TEST_ASSERT_EQUAL_size_t(WEB_SECRET_LEN, strlen(secret));
    TEST_ASSERT_TRUE(web_secret_valid(secret));
    for (size_t i = 0u; i < WEB_SECRET_LEN; i++) {
        TEST_ASSERT_NULL(strchr("IO01", secret[i]));
        TEST_ASSERT_NOT_NULL(strchr(WEB_SECRET_ALPHABET, secret[i]));
    }
    TEST_ASSERT_FALSE(web_secret_valid("short"));
    TEST_ASSERT_FALSE(web_secret_valid("AAAAAAA0"));
    TEST_ASSERT_FALSE(web_secret_valid("AAAAAAAA1"));
    TEST_ASSERT_FALSE(web_secret_valid(NULL));

    char tok[WEB_HTTP_TOKEN_LEN];
    web_token_generate(tok, rng_test, NULL);
    TEST_ASSERT_EQUAL_size_t(32u, strlen(tok));
    for (size_t i = 0u; i < 32u; i++) {
        TEST_ASSERT_TRUE((tok[i] >= '0' && tok[i] <= '9') || (tok[i] >= 'a' && tok[i] <= 'f'));
    }
}

static void test_home_requires_login_and_login_page(void)
{
    beforeEach();
    size_t n = request("GET", "/", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_GREATER_THAN(0u, n);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 303 See Other\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Location: /login\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Content-Length: 0\r\n"));
    TEST_ASSERT_EQUAL_UINT32(1u, s_ctx.requests);
    TEST_ASSERT_EQUAL_UINT16(303u, s_ctx.last_status);

    n = request("GET", "/login", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_GREATER_THAN(0u, n);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 200 OK\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "authorised lab only — local network"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "action=\"/login\""));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "type=\"password\""));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Cache-Control: no-store\r\n"));
    char csrf[64];
    char cookie[64];
    TEST_ASSERT_TRUE(extract_csrf_hidden(s_resp, csrf, sizeof csrf));
    TEST_ASSERT_EQUAL_size_t(32u, strlen(csrf));
    TEST_ASSERT_TRUE(find_header_value(s_resp, "Set-Cookie: ", "akncsrf=", cookie, sizeof cookie));
    TEST_ASSERT_EQUAL_STRING(csrf, cookie);
    TEST_ASSERT_NULL(strstr(s_resp, k_pw));
    TEST_ASSERT_NULL(strstr(s_resp, "/login?"));
}

static void login_post(const char *cookie_csrf, const char *form_csrf, const char *password,
                       uint64_t now_ms)
{
    char cookie[96] = "";
    if (cookie_csrf != NULL) {
        (void)snprintf(cookie, sizeof cookie, "akncsrf=%s", cookie_csrf);
    }
    char body[256] = "";
    if (form_csrf != NULL && password != NULL) {
        (void)snprintf(body, sizeof body, "_csrf=%s&password=%s", form_csrf, password);
    } else if (form_csrf != NULL) {
        (void)snprintf(body, sizeof body, "_csrf=%s", form_csrf);
    } else if (password != NULL) {
        (void)snprintf(body, sizeof body, "password=%s", password);
    }
    char raw[1024];
    int len = snprintf(raw, sizeof raw,
                       "POST /login HTTP/1.1\r\nHost: 192.168.4.1\r\n"
                       "Content-Type: application/x-www-form-urlencoded\r\n"
                       "Content-Length: %zu\r\n",
                       strlen(body));
    TEST_ASSERT_GREATER_THAN(0, len);
    if (cookie[0] != '\0') {
        len += snprintf(raw + len, sizeof raw - (size_t)len, "Cookie: %s\r\n", cookie);
    }
    len += snprintf(raw + len, sizeof raw - (size_t)len, "\r\n%s", body);
    TEST_ASSERT_TRUE(len > 0 && (size_t)len < sizeof raw);
    size_t n = web_http_handle(&s_ctx, now_ms, raw, (size_t)len, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_GREATER_THAN(0u, n);
}

static void test_csrf_required_on_login_post(void)
{
    beforeEach();
    char csrf[64];
    char cookie[64];
    get_login_form(csrf, sizeof csrf, cookie, sizeof cookie);

    login_post(NULL, NULL, k_pw, 1000u);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 403 Forbidden\r\n") == s_resp);
    TEST_ASSERT_EQUAL_UINT32(0u, s_ctx.fails);

    login_post(cookie, NULL, k_pw, 1000u);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 403 Forbidden\r\n") == s_resp);

    login_post(NULL, csrf, k_pw, 1000u);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 403 Forbidden\r\n") == s_resp);

    login_post("00000000000000000000000000000000", csrf, k_pw, 1000u);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 403 Forbidden\r\n") == s_resp);
    TEST_ASSERT_EQUAL_UINT32(0u, s_ctx.fails);
    TEST_ASSERT_EQUAL_UINT16(403u, s_ctx.last_status);
}

static void test_login_success_cookie_and_dashboard(void)
{
    beforeEach();
    char csrf[64];
    char cookie[64];
    get_login_form(csrf, sizeof csrf, cookie, sizeof cookie);
    login_post(cookie, csrf, k_pw, 1000u);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 303 See Other\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Location: /\r\n"));
    char session[64];
    TEST_ASSERT_TRUE(find_header_value(s_resp, "Set-Cookie: ", "aknweb=", session, sizeof session));
    TEST_ASSERT_EQUAL_size_t(32u, strlen(session));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "; Path=/; HttpOnly; SameSite=Strict\r\n"));
    TEST_ASSERT_NULL(strstr(s_resp, k_pw));
    TEST_ASSERT_EQUAL_UINT32(0u, s_ctx.fails);

    /* Dashboard with the session cookie. */
    char ck[96];
    (void)snprintf(ck, sizeof ck, "aknweb=%s", session);
    web_status_t st;
    memset(&st, 0, sizeof st);
    (void)snprintf(st.fw_version, sizeof st.fw_version, "v1.0-3-gabc1234");
    (void)snprintf(st.fw_commit, sizeof st.fw_commit, "abc1234");
    (void)snprintf(st.board, sizeof st.board, "devkitc1-kit");
    st.uptime_s = 3661u;
    st.heap_free = 123456u;
    char raw[512];
    int len = snprintf(raw, sizeof raw,
                       "GET / HTTP/1.1\r\nHost: 192.168.4.1\r\nCookie: %s\r\n\r\n", ck);
    size_t n = web_http_handle(&s_ctx, 2000u, raw, (size_t)len, &st, s_resp, sizeof s_resp);
    TEST_ASSERT_GREATER_THAN(0u, n);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 200 OK\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "authorised lab only — local network"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "v1.0-3-gabc1234"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "abc1234"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "1h 1m 1s"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "123456 B"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "devkitc1-kit"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "<div class=\"k\">Node</div><div class=\"v\">—</div>"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Single radio: Web UI owns the Wi-Fi radio"));
    TEST_ASSERT_NULL(strstr(s_resp, k_pw));

    /* Status values are HTML-escaped. */
    (void)snprintf(st.board, sizeof st.board, "<script>&");
    len = snprintf(raw, sizeof raw,
                   "GET / HTTP/1.1\r\nHost: x\r\nCookie: %s\r\n\r\n", ck);
    n = web_http_handle(&s_ctx, 2000u, raw, (size_t)len, &st, s_resp, sizeof s_resp);
    TEST_ASSERT_GREATER_THAN(0u, n);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "&lt;script&gt;&amp;"));
    TEST_ASSERT_NULL(strstr(s_resp, "<script>"));

    /* Node status when present is rendered. */
    (void)snprintf(st.node_status, sizeof st.node_status, "node 1 ok");
    n = web_http_handle(&s_ctx, 2000u, raw, (size_t)len, &st, s_resp, sizeof s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "node 1 ok"));

    /* Logged-in GET /login redirects to /. */
    len = snprintf(raw, sizeof raw,
                   "GET /login HTTP/1.1\r\nHost: x\r\nCookie: %s\r\n\r\n", ck);
    n = web_http_handle(&s_ctx, 2000u, raw, (size_t)len, &st, s_resp, sizeof s_resp);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 303 See Other\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Location: /\r\n"));

    /* A wrong session cookie is not authenticated. */
    len = snprintf(raw, sizeof raw,
                   "GET / HTTP/1.1\r\nHost: x\r\nCookie: aknweb=00000000000000000000000000000000\r\n\r\n");
    n = web_http_handle(&s_ctx, 2000u, raw, (size_t)len, &st, s_resp, sizeof s_resp);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 303 See Other\r\n") == s_resp);
}

static void test_lockout_after_five_failures(void)
{
    beforeEach();
    char csrf[64];
    char cookie[64];
    get_login_form(csrf, sizeof csrf, cookie, sizeof cookie);
    for (uint32_t i = 0u; i < WEB_AUTH_MAX_FAILS; i++) {
        login_post(cookie, csrf, "WRONGPW1", 1000u + i * 100u);
        if (i < WEB_AUTH_MAX_FAILS - 1u) {
            TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 401 Unauthorized\r\n") == s_resp);
            TEST_ASSERT_NOT_NULL(strstr(s_resp, "Invalid password."));
            TEST_ASSERT_EQUAL_UINT32(i + 1u, s_ctx.fails);
        }
    }
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 429 Too Many Requests\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Retry-After: 60\r\n"));
    TEST_ASSERT_EQUAL_UINT16(429u, s_ctx.last_status);
    TEST_ASSERT_TRUE(s_ctx.locked);
    TEST_ASSERT_EQUAL_UINT64(1000u + 4u * 100u + WEB_AUTH_LOCKOUT_MS, s_ctx.lock_until_ms);

    /* Correct password is refused during the lock (and does not extend it). */
    login_post(cookie, csrf, k_pw, 1000u + 4u * 100u + 30000u);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 429 Too Many Requests\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Retry-After: 30\r\n"));
    TEST_ASSERT_TRUE(s_ctx.session_token[0] == '\0');
    TEST_ASSERT_EQUAL_UINT64(1000u + 4u * 100u + WEB_AUTH_LOCKOUT_MS, s_ctx.lock_until_ms);

    /* After the lock expires the same CSRF works and login succeeds. */
    login_post(cookie, csrf, k_pw, 1000u + 4u * 100u + WEB_AUTH_LOCKOUT_MS);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 303 See Other\r\n") == s_resp);
    TEST_ASSERT_FALSE(s_ctx.locked);
    TEST_ASSERT_EQUAL_UINT32(0u, s_ctx.fails);
    TEST_ASSERT_TRUE(strlen(s_ctx.session_token) == 32u);

    /* After a successful login the old anonymous CSRF is consumed. */
    s_ctx.session_token[0] = '\0';
    login_post(cookie, csrf, k_pw, 80000u);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 403 Forbidden\r\n") == s_resp);

    /* One more wrong password after the lock expiry starts a new 5-attempt window. */
    char csrf2[64];
    char cookie2[64];
    get_login_form(csrf2, sizeof csrf2, cookie2, sizeof cookie2);
    TEST_ASSERT_EQUAL_size_t(32u, strlen(csrf2));
    login_post(cookie2, csrf2, "WRONGPW1", 90000u);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 401 Unauthorized\r\n") == s_resp);
    TEST_ASSERT_EQUAL_UINT32(1u, s_ctx.fails);
}

static void test_error_routes_and_parse_responses(void)
{
    beforeEach();
    size_t n = request("GET", "/missing", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_GREATER_THAN(0u, n);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 404 Not Found\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "authorised lab only — local network"));

    n = request("POST", "/", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 405 Method Not Allowed\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Allow: GET\r\n"));

    n = request("GET", "/login", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_GREATER_THAN(0u, n);
    n = request("PUT", "/login", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 405 Method Not Allowed\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Allow: GET, POST\r\n"));

    /* Raw malformed / oversized requests map to 400 / 431 / 413. */
    const char *bad = "GARBAGE\r\n\r\n";
    n = web_http_handle(&s_ctx, 1000u, bad, strlen(bad), NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 400 Bad Request\r\n") == s_resp);

    const char *bigcl = "POST /login HTTP/1.1\r\nContent-Length: 2048\r\n\r\n";
    n = web_http_handle(&s_ctx, 1000u, bigcl, strlen(bigcl), NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 413 Payload Too Large\r\n") == s_resp);

    char many[2048];
    size_t o = (size_t)snprintf(many, sizeof many, "GET / HTTP/1.1\r\n");
    for (int i = 0; i < 17; i++) {
        o += (size_t)snprintf(many + o, sizeof many - o, "X-%d: v\r\n", i);
    }
    o += (size_t)snprintf(many + o, sizeof many - o, "\r\n");
    n = web_http_handle(&s_ctx, 1000u, many, o, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 431 Request Header Fields Too Large\r\n") ==
                     s_resp);

    /* Oversized response buffer returns 0. */
    char tiny[32];
    n = web_http_handle(&s_ctx, 1000u, "GET /login HTTP/1.1\r\n\r\n", 23u, NULL, tiny,
                        sizeof tiny);
    TEST_ASSERT_EQUAL_size_t(0u, n);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_parse_valid_get_and_query);
    RUN_TEST(test_parse_post_body_and_incomplete);
    RUN_TEST(test_parse_rejects_bad_requests);
    RUN_TEST(test_parse_limits_headers_and_sizes);
    RUN_TEST(test_route_table);
    RUN_TEST(test_escape_helpers);
    RUN_TEST(test_response_builder_headers);
    RUN_TEST(test_secret_and_token_helpers);
    RUN_TEST(test_home_requires_login_and_login_page);
    RUN_TEST(test_csrf_required_on_login_post);
    RUN_TEST(test_login_success_cookie_and_dashboard);
    RUN_TEST(test_lockout_after_five_failures);
    RUN_TEST(test_error_routes_and_parse_responses);
    return UNITY_END();
}
