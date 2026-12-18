/*
 * web_server_core.h — pure, ESP-IDF-free connection loop for the AKN ONE Web
 * UI (TASKS.md AKN-0037, ADR-0085). The port supplies a socket-like ops table
 * (non-blocking accept/recv, bounded send, close, wait, monotonic clock); the
 * host test supplies an in-memory bidirectional fake. At most 4 concurrent
 * clients, each with an 8-second deadline; request buffer is 8 KB per slot
 * and one shared response buffer. No socket or ESP-IDF call lives here.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "web_http_core.h"

#define WEB_SERVER_MAX_CLIENTS 4u
#define WEB_SERVER_TIMEOUT_MS  8000u
#define WEB_NET_AGAIN          (-2L)

/* Socket-like ops; recv never blocks (returns WEB_NET_AGAIN when no data),
 * send transmits the whole buffer or returns < 0, wait sleeps up to
 * timeout_ms. */
typedef struct {
    void *ctx;
    int (*accept)(void *ctx);
    long (*recv)(void *ctx, int fd, void *buf, size_t len);
    long (*send)(void *ctx, int fd, const void *buf, size_t len);
    void (*close)(void *ctx, int fd);
    void (*wait)(void *ctx, uint32_t timeout_ms);
    uint64_t (*now_ms)(void *ctx);
} web_net_ops_t;

typedef void (*web_status_fn)(void *ctx, web_status_t *out);

typedef struct {
    int fd;
    bool active;
    size_t req_len;
    uint64_t accepted_ms;
} web_server_slot_t;

typedef struct {
    web_http_ctx_t http;
    web_server_slot_t slots[WEB_SERVER_MAX_CLIENTS];
    char *req_bufs; /* WEB_SERVER_MAX_CLIENTS * WEB_HTTP_MAX_REQUEST bytes */
    char *resp_buf;
    size_t resp_cap;
    web_status_fn status_fn;
    void *status_ctx;
} web_server_t;

/*
 * Initialise the server over caller-owned memory: req_bufs (4 * 8192 bytes),
 * resp_buf/resp_cap. AKN_ERR_INVALID_ARG for NULL pointers, cap 0 or a bad
 * password/rng (web_http_init). The slots start free; nothing listens here.
 */
akn_err_t web_server_init(web_server_t *s, const char *password, web_rng_fn rng, void *rng_ctx,
                          char *req_bufs, char *resp_buf, size_t resp_cap,
                          web_status_fn status_fn, void *status_ctx);

/*
 * One poll step: accept as many pending connections as free slots (up to 4),
 * expire slots past 8 s, drain each slot once, handle complete requests and
 * send the response, then close the connection. Incomplete requests stay in
 * their slot for the next step. NULL arguments or missing ops are ignored.
 */
void web_server_step(web_server_t *s, const web_net_ops_t *ops);

/* Close every active client through ops->close and free all slots. */
void web_server_close_all(web_server_t *s, const web_net_ops_t *ops);
