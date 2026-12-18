/*
 * test_web_server_core.c — host tests for the Web UI connection loop
 * (TASKS.md AKN-0037, ADR-0085): an in-memory bidirectional fake network
 * (test writes request bytes into a connection, reads response bytes out),
 * covering complete/fragmented requests, the 8-second deadline, the 4-client
 * cap, status provider, close_all and an end-to-end login + dashboard flow
 * through the real HTTP core.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "web_http_core.h"
#include "web_server_core.h"

#define FAKE_MAX_FDS 8
#define FAKE_RX_CAP  16384
#define FAKE_TX_CAP  8192
#define FAKE_PENDING 8

typedef struct {
    bool active;
    bool peer_closed;
    bool server_closed;
    char rx[FAKE_RX_CAP];
    size_t rx_len;
    size_t rx_pos;
    char tx[FAKE_TX_CAP];
    size_t tx_len;
} fake_conn_t;

typedef struct {
    fake_conn_t conns[FAKE_MAX_FDS];
    int next_fd;
    int pending[FAKE_PENDING];
    size_t pending_count;
    uint64_t now_ms;
    bool accept_ready;
} fake_net_t;

static fake_net_t s_net;
static char s_req_bufs[WEB_SERVER_MAX_CLIENTS * WEB_HTTP_MAX_REQUEST];
static char s_resp_buf[WEB_HTTP_RESPONSE_MAX];
static web_server_t s_server;
static uint32_t s_rng_state;
static int s_status_calls;

void setUp(void) {}
void tearDown(void) {}

static uint32_t rng_test(void *ctx)
{
    (void)ctx;
    s_rng_state = s_rng_state * 1664525u + 1013904223u;
    return s_rng_state;
}

static void status_fn(void *ctx, web_status_t *out)
{
    (void)ctx;
    s_status_calls++;
    memset(out, 0, sizeof *out);
    (void)snprintf(out->fw_version, sizeof out->fw_version, "vtest");
    (void)snprintf(out->fw_commit, sizeof out->fw_commit, "abc1234");
    (void)snprintf(out->board, sizeof out->board, "devkitc1-kit");
    out->uptime_s = 5u;
    out->heap_free = 999u;
}

static int fake_accept(void *ctx)
{
    fake_net_t *n = (fake_net_t *)ctx;
    if (!n->accept_ready || n->pending_count == 0u) {
        return -1;
    }
    int fd = n->pending[0];
    for (size_t i = 1u; i < n->pending_count; i++) {
        n->pending[i - 1u] = n->pending[i];
    }
    n->pending_count--;
    return fd;
}

static long fake_recv(void *ctx, int fd, void *buf, size_t len)
{
    fake_net_t *n = (fake_net_t *)ctx;
    if (fd < 0 || fd >= FAKE_MAX_FDS || !n->conns[fd].active) {
        return 0;
    }
    fake_conn_t *c = &n->conns[fd];
    if (c->rx_pos >= c->rx_len) {
        if (c->peer_closed) {
            return 0;
        }
        return WEB_NET_AGAIN;
    }
    size_t avail = c->rx_len - c->rx_pos;
    size_t take = avail < len ? avail : len;
    memcpy(buf, c->rx + c->rx_pos, take);
    c->rx_pos += take;
    return (long)take;
}

static long fake_send(void *ctx, int fd, const void *buf, size_t len)
{
    fake_net_t *n = (fake_net_t *)ctx;
    if (fd < 0 || fd >= FAKE_MAX_FDS || !n->conns[fd].active) {
        return -1;
    }
    fake_conn_t *c = &n->conns[fd];
    if (c->tx_len + len > sizeof c->tx) {
        return -1;
    }
    memcpy(c->tx + c->tx_len, buf, len);
    c->tx_len += len;
    return (long)len;
}

static void fake_close(void *ctx, int fd)
{
    fake_net_t *n = (fake_net_t *)ctx;
    if (fd >= 0 && fd < FAKE_MAX_FDS) {
        if (n->conns[fd].active) {
            n->conns[fd].server_closed = true;
        }
        n->conns[fd].active = false;
    }
}

static void fake_wait(void *ctx, uint32_t timeout_ms)
{
    (void)ctx;
    (void)timeout_ms;
}

static uint64_t fake_now(void *ctx)
{
    return ((fake_net_t *)ctx)->now_ms;
}

static web_net_ops_t s_ops = {
    .ctx = NULL,
    .accept = fake_accept,
    .recv = fake_recv,
    .send = fake_send,
    .close = fake_close,
    .wait = fake_wait,
    .now_ms = fake_now,
};

static void reset_fake(void)
{
    memset(&s_net, 0, sizeof s_net);
    s_net.accept_ready = true;
    s_net.now_ms = 1000u;
    s_ops.ctx = &s_net;
    s_rng_state = 0x9e3779b9u;
    s_status_calls = 0;
    TEST_ASSERT_EQUAL(AKN_OK,
                      web_server_init(&s_server, "LAB23456", rng_test, NULL, s_req_bufs,
                                      s_resp_buf, sizeof s_resp_buf, status_fn, NULL));
    s_ops.ctx = &s_net;
}

static int connect_client(void)
{
    int fd = s_net.next_fd++;
    TEST_ASSERT_TRUE(fd < FAKE_MAX_FDS);
    fake_conn_t *c = &s_net.conns[fd];
    memset(c, 0, sizeof *c);
    c->active = true;
    TEST_ASSERT_TRUE(s_net.pending_count < FAKE_PENDING);
    s_net.pending[s_net.pending_count++] = fd;
    return fd;
}

static void write_request(int fd, const char *data)
{
    fake_conn_t *c = &s_net.conns[fd];
    size_t len = strlen(data);
    TEST_ASSERT_TRUE(c->rx_len + len <= sizeof c->rx);
    memcpy(c->rx + c->rx_len, data, len);
    c->rx_len += len;
}

static void step(void)
{
    web_server_step(&s_server, &s_ops);
}

static void read_response(int fd, char *out, size_t cap)
{
    fake_conn_t *c = &s_net.conns[fd];
    TEST_ASSERT_TRUE(c->tx_len < cap);
    memcpy(out, c->tx, c->tx_len);
    out[c->tx_len] = '\0';
}

static void test_complete_login_request(void)
{
    reset_fake();
    int fd = connect_client();
    write_request(fd, "GET /login HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n");
    step();
    char out[FAKE_TX_CAP];
    read_response(fd, out, sizeof out);
    TEST_ASSERT_NOT_NULL(strstr(out, "HTTP/1.1 200 OK\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "authorised lab only — local network"));
    TEST_ASSERT_TRUE(s_net.conns[fd].server_closed);
    TEST_ASSERT_FALSE(s_net.conns[fd].active);
    TEST_ASSERT_EQUAL_UINT32(1u, s_server.http.requests);
    TEST_ASSERT_EQUAL_UINT16(200u, s_server.http.last_status);
    TEST_ASSERT_EQUAL_INT(1, s_status_calls);
}

static void test_fragmented_request_waits_then_responds(void)
{
    reset_fake();
    int fd = connect_client();
    write_request(fd, "GET /login HTTP/1.1\r\nHost: 192.168.4.1\r\n");
    step();
    TEST_ASSERT_TRUE(s_net.conns[fd].active);
    TEST_ASSERT_EQUAL_size_t(0u, s_net.conns[fd].tx_len);
    TEST_ASSERT_EQUAL_UINT32(0u, s_server.http.requests);

    write_request(fd, "\r\n");
    step();
    char out[FAKE_TX_CAP];
    read_response(fd, out, sizeof out);
    TEST_ASSERT_NOT_NULL(strstr(out, "HTTP/1.1 200 OK\r\n"));
    TEST_ASSERT_TRUE(s_net.conns[fd].server_closed);
    TEST_ASSERT_EQUAL_UINT32(1u, s_server.http.requests);
}

static void test_eight_second_timeout_closes_partial(void)
{
    reset_fake();
    s_net.now_ms = 1000u;
    int fd = connect_client();
    write_request(fd, "GET /login HTTP/1.1\r\n");
    step();
    TEST_ASSERT_TRUE(s_net.conns[fd].active);
    s_net.now_ms = 1000u + WEB_SERVER_TIMEOUT_MS - 1u;
    step();
    TEST_ASSERT_TRUE(s_net.conns[fd].active);
    s_net.now_ms = 1000u + WEB_SERVER_TIMEOUT_MS;
    step();
    TEST_ASSERT_FALSE(s_net.conns[fd].active);
    TEST_ASSERT_TRUE(s_net.conns[fd].server_closed);
    TEST_ASSERT_EQUAL_size_t(0u, s_net.conns[fd].tx_len);
    TEST_ASSERT_EQUAL_UINT32(0u, s_server.http.requests);
}

static void test_at_most_four_concurrent_clients(void)
{
    reset_fake();
    int fds[5];
    for (int i = 0; i < 5; i++) {
        fds[i] = connect_client();
    }
    step();
    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_TRUE(s_net.conns[fds[i]].active);
    }
    TEST_ASSERT_EQUAL_size_t(1u, s_net.pending_count);
    TEST_ASSERT_EQUAL_INT(fds[4], s_net.pending[0]);
    TEST_ASSERT_EQUAL_size_t(0u, s_net.conns[fds[4]].tx_len);

    /* Complete one connection; the next step accepts and serves the fifth. */
    write_request(fds[0], "GET /login HTTP/1.1\r\n\r\n");
    step();
    TEST_ASSERT_TRUE(s_net.conns[fds[0]].server_closed);
    write_request(fds[4], "GET /login HTTP/1.1\r\n\r\n");
    step();
    TEST_ASSERT_TRUE(s_net.conns[fds[4]].server_closed);
    char out[FAKE_TX_CAP];
    read_response(fds[4], out, sizeof out);
    TEST_ASSERT_NOT_NULL(strstr(out, "HTTP/1.1 200 OK\r\n"));
    TEST_ASSERT_EQUAL_UINT32(2u, s_server.http.requests);
}

static void test_peer_closed_and_close_all(void)
{
    reset_fake();
    int a = connect_client();
    int b = connect_client();
    step();
    s_net.conns[a].peer_closed = true;
    step();
    TEST_ASSERT_FALSE(s_net.conns[a].active);
    TEST_ASSERT_TRUE(s_net.conns[a].server_closed);
    TEST_ASSERT_TRUE(s_net.conns[b].active);
    web_server_close_all(&s_server, &s_ops);
    TEST_ASSERT_FALSE(s_net.conns[b].active);
    TEST_ASSERT_TRUE(s_net.conns[b].server_closed);
}

static bool hdr_value(const char *resp, const char *prefix, char *out, size_t cap)
{
    const char *p = strstr(resp, prefix);
    if (p == NULL) {
        return false;
    }
    p += strlen(prefix);
    const char *end = strstr(p, "\r\n");
    if (end == NULL) {
        return false;
    }
    const char *semi = strchr(p, ';');
    if (semi != NULL && semi < end) {
        end = semi;
    }
    size_t n = (size_t)(end - p);
    if (n + 1u > cap) {
        return false;
    }
    memcpy(out, p, n);
    out[n] = '\0';
    return true;
}

static void test_end_to_end_login_and_dashboard_over_fake_net(void)
{
    reset_fake();
    /* GET /login -> csrf cookie + hidden token. */
    int fd = connect_client();
    write_request(fd, "GET /login HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n");
    step();
    char resp[FAKE_TX_CAP];
    read_response(fd, resp, sizeof resp);
    char csrf[64];
    char cookie[64];
    TEST_ASSERT_TRUE(hdr_value(resp, "Set-Cookie: akncsrf=", cookie, sizeof cookie));
    const char *hidden = strstr(resp, "name=\"_csrf\" value=\"");
    TEST_ASSERT_NOT_NULL(hidden);
    hidden += strlen("name=\"_csrf\" value=\"");
    const char *quote = strchr(hidden, '"');
    TEST_ASSERT_NOT_NULL(quote);
    size_t clen = (size_t)(quote - hidden);
    TEST_ASSERT_EQUAL_size_t(32u, clen);
    memcpy(csrf, hidden, clen);
    csrf[clen] = '\0';
    TEST_ASSERT_EQUAL_STRING(csrf, cookie);

    /* POST /login with wrong CSRF -> 403 and the connection closes. */
    char req[1024];
    int n = snprintf(req, sizeof req,
                     "POST /login HTTP/1.1\r\nHost: 192.168.4.1\r\n"
                     "Cookie: akncsrf=bad\r\nContent-Length: %zu\r\n\r\n"
                     "_csrf=bad&password=LAB23456",
                     strlen("_csrf=bad&password=LAB23456"));
    fd = connect_client();
    write_request(fd, req);
    (void)n;
    step();
    read_response(fd, resp, sizeof resp);
    TEST_ASSERT_TRUE(strstr(resp, "HTTP/1.1 403 Forbidden\r\n") == resp);
    TEST_ASSERT_TRUE(s_net.conns[fd].server_closed);

    /* POST /login with the matching CSRF + password -> 303 + session cookie. */
    char body[256];
    (void)snprintf(body, sizeof body, "_csrf=%s&password=LAB23456", csrf);
    n = snprintf(req, sizeof req,
                 "POST /login HTTP/1.1\r\nHost: 192.168.4.1\r\nCookie: akncsrf=%s\r\n"
                 "Content-Length: %zu\r\n\r\n%s",
                 csrf, strlen(body), body);
    TEST_ASSERT_GREATER_THAN(0, n);
    fd = connect_client();
    write_request(fd, req);
    step();
    read_response(fd, resp, sizeof resp);
    TEST_ASSERT_TRUE(strstr(resp, "HTTP/1.1 303 See Other\r\n") == resp);
    char session[64];
    TEST_ASSERT_TRUE(hdr_value(resp, "Set-Cookie: aknweb=", session, sizeof session));
    TEST_ASSERT_EQUAL_size_t(32u, strlen(session));

    /* GET / with the session cookie -> dashboard with status cards. */
    n = snprintf(req, sizeof req,
                 "GET / HTTP/1.1\r\nHost: 192.168.4.1\r\nCookie: aknweb=%s\r\n\r\n", session);
    fd = connect_client();
    write_request(fd, req);
    step();
    read_response(fd, resp, sizeof resp);
    TEST_ASSERT_TRUE(strstr(resp, "HTTP/1.1 200 OK\r\n") == resp);
    TEST_ASSERT_NOT_NULL(strstr(resp, "vtest"));
    TEST_ASSERT_NOT_NULL(strstr(resp, "abc1234"));
    TEST_ASSERT_NOT_NULL(strstr(resp, "devkitc1-kit"));
    TEST_ASSERT_NOT_NULL(strstr(resp, "5s"));
    TEST_ASSERT_NOT_NULL(strstr(resp, "999 B"));
    TEST_ASSERT_NOT_NULL(strstr(resp, "—"));
    TEST_ASSERT_NOT_NULL(strstr(resp, "authorised lab only — local network"));
    TEST_ASSERT_NULL(strstr(resp, "LAB23456"));
    TEST_ASSERT_EQUAL_UINT32(4u, s_server.http.requests);
    TEST_ASSERT_EQUAL_UINT32(1u, s_server.http.rejects); /* the 403 only */
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_complete_login_request);
    RUN_TEST(test_fragmented_request_waits_then_responds);
    RUN_TEST(test_eight_second_timeout_closes_partial);
    RUN_TEST(test_at_most_four_concurrent_clients);
    RUN_TEST(test_peer_closed_and_close_all);
    RUN_TEST(test_end_to_end_login_and_dashboard_over_fake_net);
    return UNITY_END();
}
