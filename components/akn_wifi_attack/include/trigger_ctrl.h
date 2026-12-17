/*
 * trigger_ctrl.h — bounded handshake-trigger wrapper over the AKN-0006 deauth
 * controller (TASKS.md AKN-0009, ADR-0060). Pure: no ESP-IDF header, no
 * clock and no radio; the caller supplies timestamps and the TX callback.
 *
 * Trigger mode sends a short, bounded deauth burst (reason 7) to the chosen
 * client (or AP broadcast) to elicit the 4-way handshake while the capture
 * path listens. The wrapper refuses configurations outside the short-trigger
 * policy — interval 100..1000 ms and duration 500..3000 ms — and delegates
 * frame construction, state transitions, counters and the immediate user
 * stop to deauth_ctrl, so the AKN-0006 confirmation/stop language and byte
 * vectors carry over unchanged.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "akn_err.h"
#include "deauth_ctrl.h"

#define TRIGGER_MIN_INTERVAL_MS 100u
#define TRIGGER_MAX_INTERVAL_MS 1000u
#define TRIGGER_MIN_DURATION_MS 500u
#define TRIGGER_MAX_DURATION_MS 3000u
#define TRIGGER_REASON_CODE     7u

typedef struct {
    deauth_mac_t bssid;    /* AP BSSID (unicast, or broadcast for broadcast target) */
    deauth_mac_t client;   /* authorised client MAC when !broadcast */
    bool broadcast;        /* true: Address 1 = FF:FF:FF:FF:FF:FF */
    uint8_t channel;       /* 1..14 */
    uint16_t interval_ms;  /* 100..1000 */
    uint32_t duration_ms;  /* 500..3000 (bounded short burst) */
} trigger_cfg_t;

typedef struct {
    deauth_ctrl_t deauth;
} trigger_ctrl_t;

/* AKN_OK when cfg is inside the short-trigger policy and the MACs are valid
 * for the deauth controller; AKN_ERR_INVALID_ARG otherwise. */
akn_err_t trigger_cfg_validate(const trigger_cfg_t *cfg);

/* Zero into IDLE. */
void trigger_ctrl_init(trigger_ctrl_t *c);
void trigger_ctrl_reset(trigger_ctrl_t *c);

/* Validate cfg and arm: IDLE/STOPPED -> CONFIRMED, counters zeroed. */
akn_err_t trigger_ctrl_confirm(trigger_ctrl_t *c, const trigger_cfg_t *cfg);

/* CONFIRMED -> RUNNING at now_us; the first frame is due on the first tick. */
akn_err_t trigger_ctrl_start(trigger_ctrl_t *c, uint64_t now_us);

/* Advance the wrapped deauth controller at now_us (same semantics as
 * deauth_ctrl_tick: at most one frame per tick through tx(ctx, frame, len)). */
akn_err_t trigger_ctrl_tick(trigger_ctrl_t *c, uint64_t now_us, deauth_tx_fn tx, void *ctx);

/* Stop with a deauth stop reason (USER/NONE while running, cancels CONFIRMED). */
bool trigger_ctrl_stop(trigger_ctrl_t *c, uint64_t now_us, deauth_stop_reason_t reason);
bool trigger_ctrl_stop_user(trigger_ctrl_t *c, uint64_t now_us);

deauth_state_t trigger_ctrl_state(const trigger_ctrl_t *c);
deauth_stop_reason_t trigger_ctrl_stop_reason(const trigger_ctrl_t *c);
uint32_t trigger_ctrl_frames_sent(const trigger_ctrl_t *c);
uint32_t trigger_ctrl_elapsed_ms(const trigger_ctrl_t *c);
uint32_t trigger_ctrl_remaining_ms(const trigger_ctrl_t *c);
