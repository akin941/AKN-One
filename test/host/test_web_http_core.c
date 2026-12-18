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
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_OK, web_route_lookup(WEB_METHOD_POST, "/logout", &h));
    TEST_ASSERT_EQUAL_INT(WEB_HANDLER_LOGOUT_POST, h);
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_OK, web_route_lookup(WEB_METHOD_GET, "/files", &h));
    TEST_ASSERT_EQUAL_INT(WEB_HANDLER_FILES_GET, h);
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_OK, web_route_lookup(WEB_METHOD_GET, "/file", &h));
    TEST_ASSERT_EQUAL_INT(WEB_HANDLER_FILE_GET, h);
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_OK, web_route_lookup(WEB_METHOD_GET, "/api/status", &h));
    TEST_ASSERT_EQUAL_INT(WEB_HANDLER_STATUS_GET, h);
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_OK, web_route_lookup(WEB_METHOD_GET, "/app.js", &h));
    TEST_ASSERT_EQUAL_INT(WEB_HANDLER_APP_JS, h);
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_METHOD, web_route_lookup(WEB_METHOD_POST, "/", &h));
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_NONE, web_route_lookup(WEB_METHOD_GET, "/nope", &h));
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_METHOD, web_route_lookup(WEB_METHOD_OTHER, "/login", &h));
    TEST_ASSERT_EQUAL_INT(WEB_ROUTE_METHOD, web_route_lookup(WEB_METHOD_GET, "/logout", &h));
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
                                "style-src 'unsafe-inline'; script-src 'self'; "
                                "connect-src 'self'\r\n"));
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


/* ---- AKN-0038: pages, files, download, status and logout ------------------------------- */

static bool s_fake_mounted = true;

typedef struct {
    web_file_dir_t dir;
    const char *name;
    uint32_t size;
    const char *data;
} fake_file_t;

static const fake_file_t k_fake_files[] = {
    {WEB_FILE_DIR_CAPTURES, "portal_0001.txt", 5u, "hello"},
    {WEB_FILE_DIR_CAPTURES, "node_pmkid_0001.22000", 3u, "WPA"},
    {WEB_FILE_DIR_CAPTURES, "wps_result_0002.txt", 4u, "PIN!"},
    {WEB_FILE_DIR_CAPTURES, "big.22000", 300000u, "x"},
    {WEB_FILE_DIR_CAPTURES, "secret.txt", 3u, "bad"},
    {WEB_FILE_DIR_LOGS, "wifi_0041.txt", 4u, "wifi"},
    {WEB_FILE_DIR_LOGS, "uart_0001.log", 4u, "uart"},
    {WEB_FILE_DIR_LOGS, "akn.log", 3u, "bad"},
};

static web_store_status_t fake_list(void *ctx, web_file_dir_t dir, web_file_visit_fn visit,
                                    void *vctx)
{
    (void)ctx;
    if (!s_fake_mounted) {
        return WEB_STORE_UNAVAILABLE;
    }
    for (size_t i = 0; i < sizeof k_fake_files / sizeof k_fake_files[0]; i++) {
        if (k_fake_files[i].dir == dir) {
            if (!visit(dir, k_fake_files[i].name, k_fake_files[i].size, vctx)) {
                break;
            }
        }
    }
    return WEB_STORE_OK;
}

static web_store_status_t fake_read(void *ctx, web_file_dir_t dir, const char *name, char *buf,
                                    size_t cap, size_t *out_len)
{
    (void)ctx;
    if (!s_fake_mounted) {
        return WEB_STORE_UNAVAILABLE;
    }
    for (size_t i = 0; i < sizeof k_fake_files / sizeof k_fake_files[0]; i++) {
        if (k_fake_files[i].dir == dir && strcmp(k_fake_files[i].name, name) == 0) {
            uint32_t sz = k_fake_files[i].size;
            if (sz > cap) {
                return WEB_STORE_TOO_LARGE;
            }
            memcpy(buf, k_fake_files[i].data, sz);
            *out_len = sz;
            return WEB_STORE_OK;
        }
    }
    return WEB_STORE_NOT_FOUND;
}

static const web_http_services_t k_fake_services = {
    .ctx = NULL,
    .status_extra = NULL,
    .survey = NULL,
    .list = fake_list,
    .read = fake_read,
};

static size_t raw_request(const char *raw, uint64_t now_ms, const web_status_t *st)
{
    return web_http_handle(&s_ctx, now_ms, raw, strlen(raw), st, s_resp, sizeof s_resp);
}

static void login_and_get(char *session, size_t session_cap)
{
    beforeEach();
    char csrf[64];
    char cookie[64];
    get_login_form(csrf, sizeof csrf, cookie, sizeof cookie);
    login_post(cookie, csrf, k_pw, 1000u);
    TEST_ASSERT_TRUE(find_header_value(s_resp, "Set-Cookie: ", "aknweb=", session, session_cap));
}

static void get_with_cookie(const char *target, const char *session, uint64_t now_ms,
                            const web_status_t *st)
{
    char raw[1024];
    int len = snprintf(raw, sizeof raw,
                       "GET %s HTTP/1.1\r\nHost: 192.168.4.1\r\nCookie: aknweb=%s\r\n\r\n",
                       target, session);
    TEST_ASSERT_GREATER_THAN(0, len);
    size_t n = raw_request(raw, now_ms, st);
    TEST_ASSERT_GREATER_THAN(0u, n);
}

static void test_file_name_whitelist(void)
{
    web_file_dir_t dir = WEB_FILE_DIR_LOGS;
    TEST_ASSERT_TRUE(web_file_name_valid("portal_0001.txt", &dir));
    TEST_ASSERT_EQUAL_INT(WEB_FILE_DIR_CAPTURES, dir);
    TEST_ASSERT_TRUE(web_file_name_valid("wps_result_0003.txt", &dir));
    TEST_ASSERT_EQUAL_INT(WEB_FILE_DIR_CAPTURES, dir);
    TEST_ASSERT_TRUE(web_file_name_valid("node_pmkid_0002.22000", &dir));
    TEST_ASSERT_TRUE(web_file_name_valid("Home_1234_hs_0001.22000", &dir));
    TEST_ASSERT_EQUAL_INT(WEB_FILE_DIR_CAPTURES, dir);
    TEST_ASSERT_TRUE(web_file_name_valid("wifi_0041.txt", &dir));
    TEST_ASSERT_EQUAL_INT(WEB_FILE_DIR_LOGS, dir);
    TEST_ASSERT_TRUE(web_file_name_valid("uart_0001.log", &dir));
    TEST_ASSERT_EQUAL_INT(WEB_FILE_DIR_LOGS, dir);

    TEST_ASSERT_FALSE(web_file_name_valid(NULL, &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("../portal_0001.txt", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("captures/portal_0001.txt", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("/etc/passwd", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("..\\portal_0001.txt", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("portal_0001.txt.tmp", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid(".portal_0001.txt", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("..22000", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("portal_0001.txt ", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("portal_0001.t%74", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("portal_\xc3\xbc.txt", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("akn.log", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("secret.txt", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid("portal_0001.txt/", &dir));
    TEST_ASSERT_FALSE(web_file_name_valid(
        "portal_00000000000000000000000000000001.txt", &dir));
    /* Embedded NUL: query decoding rejects it, so the name never reaches here. */
    TEST_ASSERT_EQUAL_STRING("captures", web_file_dir_name(WEB_FILE_DIR_CAPTURES));
    TEST_ASSERT_EQUAL_STRING("logs", web_file_dir_name(WEB_FILE_DIR_LOGS));
}

static void test_files_list_and_download(void)
{
    char session[64];
    login_and_get(session, sizeof session);
    web_http_set_services(&s_ctx, &k_fake_services);
    s_fake_mounted = true;

    /* Unauthenticated listing redirects to /login. */
    size_t n = request("GET", "/files", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 303 See Other\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Location: /login\r\n"));

    get_with_cookie("/files", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 200 OK\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "authorised lab only — local network"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "portal_0001.txt"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "node_pmkid_0001.22000"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "wps_result_0002.txt"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "wifi_0041.txt"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "uart_0001.log"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "href=\"/file?name=portal_0001.txt\""));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "over 256 KB limit"));
    TEST_ASSERT_NULL(strstr(s_resp, "secret.txt"));
    TEST_ASSERT_NULL(strstr(s_resp, "akn.log"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "script-src 'self'"));

    /* Whitelisted download: octet-stream attachment with the raw bytes. */
    get_with_cookie("/file?name=portal_0001.txt", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 200 OK\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Content-Type: application/octet-stream\r\n"));
    TEST_ASSERT_NOT_NULL(
        strstr(s_resp, "Content-Disposition: attachment; filename=\"portal_0001.txt\"\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Content-Length: 5\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "\r\n\r\nhello"));
    TEST_ASSERT_NULL(strstr(s_resp, "Content-Type: text/html"));

    get_with_cookie("/file?name=wifi_0041.txt", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 200 OK\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "\r\n\r\nwifi"));

    /* Missing, non-whitelisted and traversal names are 404. */
    get_with_cookie("/file?name=portal_9999.txt", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 404 Not Found\r\n") == s_resp);
    get_with_cookie("/file?name=secret.txt", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 404 Not Found\r\n") == s_resp);
    get_with_cookie("/file?name=..%2Fportal_0001.txt", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 404 Not Found\r\n") == s_resp);
    get_with_cookie("/file?name=%2Fetc%2Fpasswd", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 404 Not Found\r\n") == s_resp);
    get_with_cookie("/file?name=portal_0001.txt%00.txt", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 404 Not Found\r\n") == s_resp);
    get_with_cookie("/file?name=portal_0001.txt%20", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 404 Not Found\r\n") == s_resp);
    get_with_cookie("/file?name=", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 404 Not Found\r\n") == s_resp);

    /* Over the 256 KB cap is 413. */
    get_with_cookie("/file?name=big.22000", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 413 Payload Too Large\r\n") == s_resp);

    /* Without a mounted volume: listing says so, download is 503. */
    s_fake_mounted = false;
    get_with_cookie("/files", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 200 OK\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Storage unavailable"));
    get_with_cookie("/file?name=portal_0001.txt", session, 2000u, NULL);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 503 Service Unavailable\r\n") == s_resp);

    /* /file requires auth and only GET. */
    s_fake_mounted = true;
    n = request("GET", "/file?name=portal_0001.txt", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 303 See Other\r\n") == s_resp);
    n = request("POST", "/file?name=portal_0001.txt", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 405 Method Not Allowed\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Allow: GET\r\n"));
    (void)n;
}

static void test_dashboard_survey_cards_and_js(void)
{
    char session[64];
    login_and_get(session, sizeof session);

    web_status_t st;
    memset(&st, 0, sizeof st);
    (void)snprintf(st.fw_version, sizeof st.fw_version, "v1.0");
    (void)snprintf(st.fw_commit, sizeof st.fw_commit, "abc1234");
    (void)snprintf(st.board, sizeof st.board, "devkitc1-kit");
    st.uptime_s = 5u;
    st.heap_free = 1000u;
    st.clients = 2u;
    st.diag_valid = true;
    st.cpu_load_pct = 7u;
    st.heap_min = 800u;
    st.task_count = 9u;
    st.fps_x10 = 305u;
    (void)snprintf(st.storage_state, sizeof st.storage_state, "mounted");
    st.storage_mounted = true;
    st.storage_total_kb = 2048u;
    st.storage_free_kb = 1024u;

    /* No survey data: honest message, radio-ownership note. */
    get_with_cookie("/", session, 2000u, &st);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 200 OK\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "No survey data — run WiFi: Survey on the device."));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "id=\"v-uptime\""));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "id=\"v-clients\""));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "<div class=\"v\" id=\"v-clients\">2</div>"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "System</h2>"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "30.5"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "mounted — 1024 KB free of 2048 KB"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "<script src=\"/app.js\" defer></script>"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "<noscript><meta http-equiv=\"refresh\" content=\"5\">"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Read-only Web UI"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "action=\"/logout\""));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Helper-node status is not reported"));
    TEST_ASSERT_NULL(strstr(s_resp, "<script>"));
    TEST_ASSERT_NULL(strstr(s_resp, "onclick="));

    /* Test the exact Node card shape. */
    (void)snprintf(st.node_status, sizeof st.node_status, "node ok");
    get_with_cookie("/", session, 2000u, &st);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "node ok"));

    /* Survey card: table rows escaped, no scan trigger. */
    memset(&s_ctx.survey, 0, sizeof s_ctx.survey);
    s_ctx.survey.available = true;
    (void)snprintf(s_ctx.survey.source, sizeof s_ctx.survey.source, "logs/wifi_0041.txt");
    s_ctx.survey.count = 2u;
    (void)snprintf(s_ctx.survey.aps[0].ssid, sizeof s_ctx.survey.aps[0].ssid, "<Lab>Net");
    (void)snprintf(s_ctx.survey.aps[0].bssid, sizeof s_ctx.survey.aps[0].bssid,
                   "00:11:22:33:44:55");
    s_ctx.survey.aps[0].channel = 6u;
    s_ctx.survey.aps[0].rssi = -42;
    (void)snprintf(s_ctx.survey.aps[0].security, sizeof s_ctx.survey.aps[0].security,
                   "WPA2/3-Personal");
    (void)snprintf(s_ctx.survey.aps[0].wps, sizeof s_ctx.survey.aps[0].wps, "absent");
    (void)snprintf(s_ctx.survey.aps[0].pmf, sizeof s_ctx.survey.aps[0].pmf, "required");
    s_ctx.survey.aps[1].hidden = true;
    (void)snprintf(s_ctx.survey.aps[1].bssid, sizeof s_ctx.survey.aps[1].bssid,
                   "aa:bb:cc:dd:ee:ff");
    s_ctx.survey.aps[1].channel = 11u;
    s_ctx.survey.aps[1].rssi = -70;
    (void)snprintf(s_ctx.survey.aps[1].security, sizeof s_ctx.survey.aps[1].security,
                   "WPA3-SAE");
    (void)snprintf(s_ctx.survey.aps[1].wps, sizeof s_ctx.survey.aps[1].wps, "enabled");
    (void)snprintf(s_ctx.survey.aps[1].pmf, sizeof s_ctx.survey.aps[1].pmf, "required");
    get_with_cookie("/", session, 2000u, &st);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 200 OK\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Last survey"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Saved: logs/wifi_0041.txt"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "&lt;Lab&gt;Net"));
    TEST_ASSERT_NULL(strstr(s_resp, "<Lab>Net"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "00:11:22:33:44:55"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "-42 dBm"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "WPA2/3-Personal"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "WPA3-SAE"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "required"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "(hidden)"));
    TEST_ASSERT_NULL(strstr(s_resp, "No survey data"));

    /* External JS is public, same-origin and carries the CSP. */
    size_t n = request("GET", "/app.js", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_GREATER_THAN(0u, n);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 200 OK\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Content-Type: application/javascript; charset=utf-8"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "script-src 'self'; connect-src 'self'"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "/api/status"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "setInterval(tick,4000)"));
    TEST_ASSERT_NULL(strstr(s_resp, "http://"));
    TEST_ASSERT_NULL(strstr(s_resp, "https://"));
}

static void test_api_status_and_logout(void)
{
    char session[64];
    login_and_get(session, sizeof session);

    /* Unauthenticated API call is 401 JSON. */
    size_t n = request("GET", "/api/status", NULL, NULL, s_resp, sizeof s_resp);
    TEST_ASSERT_GREATER_THAN(0u, n);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 401 Unauthorized\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Content-Type: application/json\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "{\"error\":\"unauthorized\"}"));

    web_status_t st;
    memset(&st, 0, sizeof st);
    st.uptime_s = 77u;
    st.heap_free = 4242u;
    st.clients = 3u;
    get_with_cookie("/api/status", session, 5000u, &st);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 200 OK\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Content-Type: application/json\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "\"uptime_s\":77"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "\"heap_free\":4242"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "\"clients\":3"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "\"last_request\":{\"status\":401,\"age_s\":4}"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Cache-Control: no-store\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "X-Content-Type-Options: nosniff\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "X-Frame-Options: DENY\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "script-src 'self'"));

    /* Session CSRF lives in the dashboard logout form. */
    get_with_cookie("/", session, 5000u, &st);
    char csrf[64];
    TEST_ASSERT_TRUE(extract_csrf_hidden(s_resp, csrf, sizeof csrf));
    TEST_ASSERT_EQUAL_size_t(32u, strlen(csrf));

    /* Logout without the session CSRF is 403; with it the cookie is cleared. */
    char raw[1024];
    char body[128];
    (void)snprintf(body, sizeof body, "_csrf=bad&password=x");
    int len = snprintf(raw, sizeof raw,
                       "POST /logout HTTP/1.1\r\nHost: x\r\nCookie: aknweb=%s\r\n"
                       "Content-Length: %zu\r\n\r\n%s",
                       session, strlen(body), body);
    size_t rn = raw_request(raw, 6000u, &st);
    TEST_ASSERT_GREATER_THAN(0u, rn);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 403 Forbidden\r\n") == s_resp);

    (void)snprintf(body, sizeof body, "_csrf=%s", csrf);
    len = snprintf(raw, sizeof raw,
                   "POST /logout HTTP/1.1\r\nHost: x\r\nCookie: aknweb=%s\r\n"
                   "Content-Length: %zu\r\n\r\n%s",
                   session, strlen(body), body);
    rn = raw_request(raw, 6000u, &st);
    TEST_ASSERT_GREATER_THAN(0u, rn);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 303 See Other\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Location: /login\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Set-Cookie: aknweb=; Path=/; HttpOnly; SameSite=Strict; "
                                        "Max-Age=0\r\n"));

    /* The old session cookie no longer opens the dashboard. */
    get_with_cookie("/", session, 7000u, &st);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 303 See Other\r\n") == s_resp);
    TEST_ASSERT_NOT_NULL(strstr(s_resp, "Location: /login\r\n"));

    /* /api/status after logout is 401 again. */
    get_with_cookie("/api/status", session, 7000u, &st);
    TEST_ASSERT_TRUE(strstr(s_resp, "HTTP/1.1 401 Unauthorized\r\n") == s_resp);
    (void)len;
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
    RUN_TEST(test_file_name_whitelist);
    RUN_TEST(test_files_list_and_download);
    RUN_TEST(test_dashboard_survey_cards_and_js);
    RUN_TEST(test_api_status_and_logout);
    return UNITY_END();
}
