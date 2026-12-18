/*
 * web_server_core.c — pure connection loop for the AKN ONE Web UI
 * (TASKS.md AKN-0037, ADR-0085). Bounded to 4 clients and an 8-second
 * deadline per connection; host-tested against an in-memory fake network.
 */
#include "web_server_core.h"

#include <string.h>

akn_err_t web_server_init(web_server_t *s, const char *password, web_rng_fn rng, void *rng_ctx,
                          char *req_bufs, char *resp_buf, size_t resp_cap,
                          web_status_fn status_fn, void *status_ctx)
{
    if (s == NULL || req_bufs == NULL || resp_buf == NULL || resp_cap == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(s, 0, sizeof *s);
    for (size_t i = 0u; i < WEB_SERVER_MAX_CLIENTS; i++) {
        s->slots[i].fd = -1;
    }
    s->req_bufs = req_bufs;
    s->resp_buf = resp_buf;
    s->resp_cap = resp_cap;
    s->status_fn = status_fn;
    s->status_ctx = status_ctx;
    return web_http_init(&s->http, password, rng, rng_ctx);
}

void web_server_close_all(web_server_t *s, const web_net_ops_t *ops)
{
    if (s == NULL) {
        return;
    }
    for (size_t i = 0u; i < WEB_SERVER_MAX_CLIENTS; i++) {
        if (s->slots[i].active) {
            if (ops != NULL && ops->close != NULL) {
                ops->close(ops->ctx, s->slots[i].fd);
            }
            s->slots[i].active = false;
            s->slots[i].fd = -1;
            s->slots[i].req_len = 0u;
        }
    }
}

static char *slot_buf(web_server_t *s, size_t i)
{
    return s->req_bufs + i * WEB_HTTP_MAX_REQUEST;
}

static void close_slot(web_server_t *s, web_net_ops_t const *ops, size_t i)
{
    if (s->slots[i].active) {
        ops->close(ops->ctx, s->slots[i].fd);
    }
    s->slots[i].active = false;
    s->slots[i].fd = -1;
    s->slots[i].req_len = 0u;
}

void web_server_step(web_server_t *s, const web_net_ops_t *ops)
{
    if (s == NULL || ops == NULL || ops->accept == NULL || ops->recv == NULL ||
        ops->send == NULL || ops->close == NULL || ops->now_ms == NULL) {
        return;
    }
    uint64_t now = ops->now_ms(ops->ctx);

    /* Accept into free slots only: the fifth pending connection waits in the
     * listen backlog until a slot frees. */
    for (size_t i = 0u; i < WEB_SERVER_MAX_CLIENTS; i++) {
        if (s->slots[i].active) {
            continue;
        }
        int fd = ops->accept(ops->ctx);
        if (fd < 0) {
            break;
        }
        s->slots[i].active = true;
        s->slots[i].fd = fd;
        s->slots[i].req_len = 0u;
        s->slots[i].accepted_ms = now;
    }

    for (size_t i = 0u; i < WEB_SERVER_MAX_CLIENTS; i++) {
        if (!s->slots[i].active) {
            continue;
        }
        if (now >= s->slots[i].accepted_ms &&
            now - s->slots[i].accepted_ms >= WEB_SERVER_TIMEOUT_MS) {
            close_slot(s, ops, i);
            continue;
        }
        char *buf = slot_buf(s, i);
        bool respond = false;
        bool closed = false;
        while (s->slots[i].req_len < WEB_HTTP_MAX_REQUEST) {
            size_t room = WEB_HTTP_MAX_REQUEST - s->slots[i].req_len;
            long n = ops->recv(ops->ctx, s->slots[i].fd, buf + s->slots[i].req_len, room);
            if (n == WEB_NET_AGAIN) {
                break;
            }
            if (n <= 0) {
                close_slot(s, ops, i);
                closed = true;
                break;
            }
            if ((size_t)n > room) {
                close_slot(s, ops, i);
                closed = true;
                break;
            }
            s->slots[i].req_len += (size_t)n;
            web_request_t req;
            web_parse_status_t ps = web_http_parse(buf, s->slots[i].req_len, &req);
            if (ps != WEB_PARSE_INCOMPLETE) {
                respond = true;
                break;
            }
        }
        if (closed) {
            continue;
        }
        if (!respond && s->slots[i].req_len >= WEB_HTTP_MAX_REQUEST) {
            respond = true; /* parser maps a full incomplete buffer to 413/431 */
        }
        if (!respond) {
            continue;
        }
        web_status_t st;
        memset(&st, 0, sizeof st);
        if (s->status_fn != NULL) {
            s->status_fn(s->status_ctx, &st);
        }
        uint64_t handled_ms = ops->now_ms(ops->ctx);
        size_t rlen = web_http_handle(&s->http, handled_ms, buf, s->slots[i].req_len, &st,
                                      s->resp_buf, s->resp_cap);
        if (rlen > 0u) {
            (void)ops->send(ops->ctx, s->slots[i].fd, s->resp_buf, rlen);
        }
        close_slot(s, ops, i);
    }
}
