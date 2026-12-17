/*
 * net_op.h — pure bounded operation state machine with external now_us and
 * send/reply callbacks (TASKS.md AKN-0016): ping sweep and TCP port scan
 * progress, per-target timeout, overall duration cap and stop path.
 * No ESP-IDF or lwIP headers; host-testable.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define NET_OP_MAX_TARGETS 254u

typedef enum {
    NET_OP_IDLE = 0,
    NET_OP_RUNNING,
    NET_OP_DONE,
    NET_OP_STOPPED,
    NET_OP_TIMEOUT,
} net_op_state_t;

typedef struct {
    uint32_t ip;
    uint16_t port;
} net_op_target_t;

/* Send one probe for t; return AKN_OK when dispatched. */
typedef akn_err_t (*net_op_send_fn)(void *ctx, const net_op_target_t *t, uint64_t now_us);
/* One target resolved: ok true with rtt_us, or ok false (timeout/failed send). */
typedef void (*net_op_reply_fn)(void *ctx, const net_op_target_t *t, bool ok, uint32_t rtt_us);

typedef struct {
    const net_op_target_t *targets;
    uint32_t target_count;
    uint32_t index;
    uint32_t done;
    uint32_t ok;
    uint32_t timeouts;
    uint32_t errors;
    uint32_t per_target_us;
    uint32_t interval_us;
    uint64_t duration_us;
    uint64_t start_us;
    uint64_t deadline_us;
    uint64_t next_send_us;
    uint64_t window_end_us;
    net_op_target_t inflight;
    bool has_inflight;
    net_op_state_t state;
    net_op_send_fn send;
    net_op_reply_fn reply;
    void *ctx;
} net_op_t;

/*
 * Initialise (state IDLE). per_target_ms 10..5000, interval_ms 0..5000,
 * duration_ms 1000..600000; n 1..NET_OP_MAX_TARGETS; targets and send must
 * be non-NULL. reply may be NULL.
 */
akn_err_t net_op_init(net_op_t *op, const net_op_target_t *targets, uint32_t n,
                      uint32_t per_target_ms, uint32_t interval_ms, uint32_t duration_ms,
                      net_op_send_fn send, net_op_reply_fn reply, void *ctx);

akn_err_t net_op_start(net_op_t *op, uint64_t now_us);

/*
 * Advance at now_us: times out the in-flight target, dispatches the next
 * one when the interval allows, and marks DONE/TIMEOUT. Calls send/reply.
 */
net_op_state_t net_op_tick(net_op_t *op, uint64_t now_us);

/* Report the in-flight target's outcome; true when consumed. */
bool net_op_reply(net_op_t *op, uint64_t now_us, bool ok, uint32_t rtt_us);

/* User stop; true when the machine was running and is now STOPPED. */
bool net_op_stop(net_op_t *op, uint64_t now_us);

const char *net_op_state_str(net_op_state_t state);
