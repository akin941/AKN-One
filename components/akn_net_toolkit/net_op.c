/*
 * net_op.c — pure bounded operation state machine with external now_us and
 * send/reply callbacks (TASKS.md AKN-0016). Host-testable.
 */
#include "net_op.h"

#include <string.h>

akn_err_t net_op_init(net_op_t *op, const net_op_target_t *targets, uint32_t n,
                      uint32_t per_target_ms, uint32_t interval_ms, uint32_t duration_ms,
                      net_op_send_fn send, net_op_reply_fn reply, void *ctx)
{
    if (op == NULL || targets == NULL || send == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (n == 0u || n > NET_OP_MAX_TARGETS) {
        return AKN_ERR_INVALID_ARG;
    }
    if (per_target_ms < 10u || per_target_ms > 5000u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (interval_ms > 5000u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (duration_ms < 1000u || duration_ms > 600000u) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(op, 0, sizeof(*op));
    op->targets = targets;
    op->target_count = n;
    op->per_target_us = per_target_ms * 1000u;
    op->interval_us = interval_ms * 1000u;
    op->duration_us = (uint64_t)duration_ms * 1000u;
    op->state = NET_OP_IDLE;
    op->send = send;
    op->reply = reply;
    op->ctx = ctx;
    return AKN_OK;
}

akn_err_t net_op_start(net_op_t *op, uint64_t now_us)
{
    if (op == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (op->state == NET_OP_RUNNING) {
        return AKN_ERR_STATE;
    }
    op->state = NET_OP_RUNNING;
    op->index = 0u;
    op->done = 0u;
    op->ok = 0u;
    op->timeouts = 0u;
    op->errors = 0u;
    op->has_inflight = false;
    op->start_us = now_us;
    op->deadline_us = now_us + op->duration_us;
    op->next_send_us = now_us;
    op->window_end_us = now_us;
    return AKN_OK;
}

static void finish_if_done(net_op_t *op)
{
    if (!op->has_inflight && op->index >= op->target_count) {
        op->state = NET_OP_DONE;
    }
}

net_op_state_t net_op_tick(net_op_t *op, uint64_t now_us)
{
    if (op == NULL) {
        return NET_OP_IDLE;
    }
    if (op->state != NET_OP_RUNNING) {
        return op->state;
    }
    if (op->has_inflight && now_us >= op->window_end_us) {
        net_op_target_t t = op->inflight;
        op->has_inflight = false;
        op->done++;
        op->timeouts++;
        op->next_send_us = now_us + op->interval_us;
        if (op->reply != NULL) {
            op->reply(op->ctx, &t, false, 0u);
        }
    }
    if (now_us >= op->deadline_us) {
        op->state = NET_OP_TIMEOUT;
        return op->state;
    }
    if (!op->has_inflight && op->index < op->target_count && now_us >= op->next_send_us) {
        net_op_target_t t = op->targets[op->index++];
        op->inflight = t;
        op->has_inflight = true;
        op->window_end_us = now_us + (uint64_t)op->per_target_us;
        op->next_send_us = op->window_end_us;
        if (op->send(op->ctx, &t, now_us) != AKN_OK) {
            op->has_inflight = false;
            op->done++;
            op->errors++;
            op->next_send_us = now_us + op->interval_us;
            if (op->reply != NULL) {
                op->reply(op->ctx, &t, false, 0u);
            }
        }
    }
    finish_if_done(op);
    return op->state;
}

bool net_op_reply(net_op_t *op, uint64_t now_us, bool ok, uint32_t rtt_us)
{
    if (op == NULL || op->state != NET_OP_RUNNING || !op->has_inflight) {
        return false;
    }
    net_op_target_t t = op->inflight;
    op->has_inflight = false;
    op->done++;
    if (ok) {
        op->ok++;
    } else {
        op->timeouts++;
    }
    op->next_send_us = now_us + op->interval_us;
    if (op->reply != NULL) {
        op->reply(op->ctx, &t, ok, rtt_us);
    }
    finish_if_done(op);
    return true;
}

bool net_op_stop(net_op_t *op, uint64_t now_us)
{
    (void)now_us;
    if (op == NULL || op->state != NET_OP_RUNNING) {
        return false;
    }
    op->state = NET_OP_STOPPED;
    op->has_inflight = false;
    return true;
}

const char *net_op_state_str(net_op_state_t state)
{
    switch (state) {
        case NET_OP_IDLE:
            return "idle";
        case NET_OP_RUNNING:
            return "running";
        case NET_OP_DONE:
            return "done";
        case NET_OP_STOPPED:
            return "stopped";
        case NET_OP_TIMEOUT:
            return "timeout";
    }
    return "unknown";
}
