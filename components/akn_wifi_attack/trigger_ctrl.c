/*
 * trigger_ctrl.c — bounded handshake-trigger wrapper over deauth_ctrl
 * (trigger_ctrl.h, TASKS.md AKN-0009, ADR-0060).
 */
#include "trigger_ctrl.h"

#include <string.h>

static akn_err_t to_deauth_cfg(const trigger_cfg_t *cfg, deauth_cfg_t *out)
{
    if (cfg == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (cfg->channel < 1u || cfg->channel > 14u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (cfg->interval_ms < TRIGGER_MIN_INTERVAL_MS ||
        cfg->interval_ms > TRIGGER_MAX_INTERVAL_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    if (cfg->duration_ms < TRIGGER_MIN_DURATION_MS ||
        cfg->duration_ms > TRIGGER_MAX_DURATION_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->kind = DEAUTH_KIND_DEAUTH;
    out->bssid = cfg->bssid;
    out->client = cfg->client;
    out->broadcast = cfg->broadcast;
    out->channel = cfg->channel;
    out->reason_code = TRIGGER_REASON_CODE;
    out->interval_ms = cfg->interval_ms;
    out->duration_ms = cfg->duration_ms;
    return AKN_OK;
}

akn_err_t trigger_cfg_validate(const trigger_cfg_t *cfg)
{
    if (cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    deauth_cfg_t dcfg;
    akn_err_t err = to_deauth_cfg(cfg, &dcfg);
    if (err != AKN_OK) {
        return err;
    }
    /* Reuse the AKN-0006 MAC rules (unicast/broadcast, client != BSSID). */
    deauth_ctrl_t tmp;
    deauth_ctrl_init(&tmp);
    return deauth_ctrl_confirm(&tmp, &dcfg);
}

void trigger_ctrl_init(trigger_ctrl_t *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
        deauth_ctrl_init(&c->deauth);
    }
}

void trigger_ctrl_reset(trigger_ctrl_t *c)
{
    trigger_ctrl_init(c);
}

akn_err_t trigger_ctrl_confirm(trigger_ctrl_t *c, const trigger_cfg_t *cfg)
{
    if (c == NULL || cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    deauth_cfg_t dcfg;
    akn_err_t err = to_deauth_cfg(cfg, &dcfg);
    if (err != AKN_OK) {
        return err;
    }
    return deauth_ctrl_confirm(&c->deauth, &dcfg);
}

akn_err_t trigger_ctrl_start(trigger_ctrl_t *c, uint64_t now_us)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return deauth_ctrl_start(&c->deauth, now_us);
}

akn_err_t trigger_ctrl_tick(trigger_ctrl_t *c, uint64_t now_us, deauth_tx_fn tx, void *ctx)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return deauth_ctrl_tick(&c->deauth, now_us, tx, ctx);
}

bool trigger_ctrl_stop(trigger_ctrl_t *c, uint64_t now_us, deauth_stop_reason_t reason)
{
    if (c == NULL) {
        return false;
    }
    return deauth_ctrl_stop(&c->deauth, now_us, reason);
}

bool trigger_ctrl_stop_user(trigger_ctrl_t *c, uint64_t now_us)
{
    if (c == NULL) {
        return false;
    }
    return deauth_ctrl_stop_user(&c->deauth, now_us);
}

deauth_state_t trigger_ctrl_state(const trigger_ctrl_t *c)
{
    return c != NULL ? c->deauth.state : DEAUTH_STATE_IDLE;
}

deauth_stop_reason_t trigger_ctrl_stop_reason(const trigger_ctrl_t *c)
{
    return c != NULL ? c->deauth.stop_reason : DEAUTH_STOP_NONE;
}

uint32_t trigger_ctrl_frames_sent(const trigger_ctrl_t *c)
{
    return c != NULL ? c->deauth.frames_sent : 0u;
}

uint32_t trigger_ctrl_elapsed_ms(const trigger_ctrl_t *c)
{
    return c != NULL ? c->deauth.elapsed_ms : 0u;
}

uint32_t trigger_ctrl_remaining_ms(const trigger_ctrl_t *c)
{
    return c != NULL ? c->deauth.remaining_ms : 0u;
}
