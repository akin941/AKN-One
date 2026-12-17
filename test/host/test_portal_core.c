/*
 * test_portal_core.c — pure captive-portal templates, form parsing, HTML
 * escaping and capture-line formatting (portal_core.h, TASKS.md AKN-0008,
 * ADR-0059). Pure core, host-only.
 */
#include <string.h>

#include "portal_core.h"
#include "unity.h"

static void test_template_names_and_render(void)
{
    TEST_ASSERT_EQUAL_STRING("Wi-Fi login", portal_template_name(PORTAL_TEMPLATE_WIFI_LOGIN));
    TEST_ASSERT_EQUAL_STRING("router update", portal_template_name(PORTAL_TEMPLATE_ROUTER_UPDATE));
    TEST_ASSERT_EQUAL_STRING("wifi_login", portal_template_slug(PORTAL_TEMPLATE_WIFI_LOGIN));
    TEST_ASSERT_EQUAL_STRING("router_update",
                             portal_template_slug(PORTAL_TEMPLATE_ROUTER_UPDATE));
    TEST_ASSERT_EQUAL_STRING("?", portal_template_name((portal_template_t)7));

    char html[PORTAL_HTML_MAX];
    size_t len = 0u;
    for (unsigned t = 0u; t < PORTAL_TEMPLATE_COUNT; t++) {
        TEST_ASSERT_EQUAL(AKN_OK, portal_template_render((portal_template_t)t, html, sizeof html,
                                                         &len));
        TEST_ASSERT_EQUAL_UINT32((uint32_t)strlen(html), (uint32_t)len);
        TEST_ASSERT_NOT_NULL(strstr(html, "method=\"post\""));
        TEST_ASSERT_NOT_NULL(strstr(html, "action=\"/submit\""));
        TEST_ASSERT_NOT_NULL(strstr(html, "name=\"username\""));
        TEST_ASSERT_NOT_NULL(strstr(html, "name=\"password\""));
    }
    char small[24];
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE,
                      portal_template_render(PORTAL_TEMPLATE_WIFI_LOGIN, small, sizeof small, &len));
    TEST_ASSERT_EQUAL_STRING("", small);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      portal_template_render((portal_template_t)9, html, sizeof html, NULL));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_template_render(PORTAL_TEMPLATE_WIFI_LOGIN,
                                                                  NULL, 10u, NULL));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_template_render(PORTAL_TEMPLATE_WIFI_LOGIN,
                                                                  html, 0u, NULL));
}

static void test_form_parse_valid(void)
{
    portal_form_t f;
    const char *body = "username=ali%63e+1&password=p%40ss%26word&empty=&dup=a&dup=b";
    TEST_ASSERT_EQUAL(AKN_OK, portal_form_parse(body, strlen(body), &f));
    TEST_ASSERT_EQUAL_UINT8(5u, f.count);
    TEST_ASSERT_EQUAL_STRING("username", f.fields[0].name);
    TEST_ASSERT_EQUAL_STRING("alice 1", f.fields[0].value);
    TEST_ASSERT_EQUAL_STRING("password", f.fields[1].name);
    TEST_ASSERT_EQUAL_STRING("p@ss&word", f.fields[1].value);
    TEST_ASSERT_EQUAL_STRING("empty", f.fields[2].name);
    TEST_ASSERT_EQUAL_STRING("", f.fields[2].value);
    TEST_ASSERT_NOT_NULL(portal_form_get(&f, "password"));
    TEST_ASSERT_EQUAL_STRING("a", portal_form_get(&f, "dup")->value); /* first match */
    TEST_ASSERT_NULL(portal_form_get(&f, "nope"));
    TEST_ASSERT_NULL(portal_form_get(NULL, "x"));
    TEST_ASSERT_NULL(portal_form_get(&f, NULL));

    /* Max field count (8) and max name/value lengths still parse. */
    char big[PORTAL_FORM_MAX_BODY];
    size_t pos = 0u;
    for (int i = 0; i < 8; i++) {
        pos += (size_t)snprintf(&big[pos], sizeof big - pos, "%sf%da=%db", i ? "&" : "", i, i);
    }
    TEST_ASSERT_EQUAL(AKN_OK, portal_form_parse(big, pos, &f));
    TEST_ASSERT_EQUAL_UINT8(8u, f.count);

    char n24[25];
    memset(n24, 'x', 24u);
    n24[24] = '\0';
    char v64[65];
    memset(v64, 'y', 64u);
    v64[64] = '\0';
    char edge[128];
    int n = snprintf(edge, sizeof edge, "%s=%s", n24, v64);
    TEST_ASSERT_EQUAL(AKN_OK, portal_form_parse(edge, (size_t)n, &f));
    TEST_ASSERT_EQUAL_STRING(n24, f.fields[0].name);
    TEST_ASSERT_EQUAL_STRING(v64, f.fields[0].value);
}

static void assert_form_rejected(const char *body)
{
    portal_form_t f;
    memset(&f, 0x5A, sizeof f);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_form_parse(body, strlen(body), &f));
    TEST_ASSERT_EQUAL_UINT8(0u, f.count); /* zeroed on error */
}

static void test_form_parse_rejects(void)
{
    assert_form_rejected("");
    assert_form_rejected("novalue");
    assert_form_rejected("a=1&");
    assert_form_rejected("a=1&&b=2");
    assert_form_rejected("=1");
    assert_form_rejected("a=1&bad%2=2");
    assert_form_rejected("a=1&bad%GG=2");
    assert_form_rejected("a=%00");
    assert_form_rejected("bad name=1");
    assert_form_rejected("bad/name=1");
    assert_form_rejected("a=1&a2=2&a3=3&a4=4&a5=5&a6=6&a7=7&a8=8&a9=9");

    char longname[PORTAL_FIELD_NAME_MAX + 4u];
    memset(longname, 'n', PORTAL_FIELD_NAME_MAX + 2u);
    longname[PORTAL_FIELD_NAME_MAX + 2u] = '\0';
    char buf[128];
    int n = snprintf(buf, sizeof buf, "%s=1", longname);
    portal_form_t f;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_form_parse(buf, (size_t)n, &f));

    char longval[PORTAL_FIELD_VALUE_MAX + 8u];
    memset(longval, 'v', PORTAL_FIELD_VALUE_MAX + 4u);
    longval[PORTAL_FIELD_VALUE_MAX + 4u] = '\0';
    n = snprintf(buf, sizeof buf, "k=%s", longval);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_form_parse(buf, (size_t)n, &f));

    /* Body over the bound is refused even if it looks like fields. */
    char *big = (char *)"a=1&b=2";
    portal_form_t g;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      portal_form_parse(big, PORTAL_FORM_MAX_BODY + 1u, &g));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_form_parse(NULL, 3u, &g));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_form_parse("a=1", 3u, NULL));
}

static void test_html_escape(void)
{
    char out[64];
    TEST_ASSERT_EQUAL(AKN_OK, portal_html_escape("<a href=\"x\">&'</a>", out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("&lt;a href=&quot;x&quot;&gt;&amp;&#39;&lt;/a&gt;", out);
    TEST_ASSERT_EQUAL(AKN_OK, portal_html_escape("plain", out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("plain", out);
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, portal_html_escape("<<", out, 5u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_html_escape(NULL, out, sizeof out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_html_escape("x", NULL, 4u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_html_escape("x", out, 0u));
}

static void test_capture_format(void)
{
    portal_capture_t c;
    memset(&c, 0, sizeof c);
    c.timestamp_ms = 123456u;
    (void)snprintf(c.client_ip, sizeof c.client_ip, "%s", "192.168.4.2");
    c.form.count = 2u;
    (void)snprintf(c.form.fields[0].name, sizeof c.form.fields[0].name, "%s", "username");
    (void)snprintf(c.form.fields[0].value, sizeof c.form.fields[0].value, "%s", "a\"b\\c");
    (void)snprintf(c.form.fields[1].name, sizeof c.form.fields[1].name, "%s", "password");
    c.form.fields[1].value[0] = 0x01;
    c.form.fields[1].value[1] = 'x';
    c.form.fields[1].value[2] = 0x7F;
    c.form.fields[1].value[3] = '\0';

    char line[PORTAL_CAPTURE_LINE_MAX];
    TEST_ASSERT_EQUAL(AKN_OK, portal_capture_format(&c, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING(
        "timestamp=123456 client=192.168.4.2 fields=2 username=\"a\\\"b\\\\c\" "
        "password=\"\\x01x\\x7f\"",
        line);
    TEST_ASSERT_NULL(strchr(line, '\n'));

    /* Exact buffer sizing: NUL needs one more byte than the text. */
    char exact[128];
    size_t need = strlen(line) + 1u;
    TEST_ASSERT_EQUAL(AKN_OK, portal_capture_format(&c, exact, need));
    TEST_ASSERT_EQUAL_STRING(line, exact);
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, portal_capture_format(&c, exact, need - 1u));
    TEST_ASSERT_EQUAL_STRING("", exact);

    /* Invalid client address or field name is refused. */
    portal_capture_t bad = c;
    (void)snprintf(bad.client_ip, sizeof bad.client_ip, "%s", "a b");
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_capture_format(&bad, line, sizeof line));
    bad = c;
    (void)snprintf(bad.client_ip, sizeof bad.client_ip, "%s", "");
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_capture_format(&bad, line, sizeof line));
    bad = c;
    (void)snprintf(bad.form.fields[0].name, sizeof bad.form.fields[0].name, "%s", "bad name");
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_capture_format(&bad, line, sizeof line));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_capture_format(NULL, line, sizeof line));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_capture_format(&c, NULL, 128u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_capture_format(&c, line, 0u));
}

void setUp(void) {}
void tearDown(void) {}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_template_names_and_render);
    RUN_TEST(test_form_parse_valid);
    RUN_TEST(test_form_parse_rejects);
    RUN_TEST(test_html_escape);
    RUN_TEST(test_capture_format);
    return UNITY_END();
}
