/*
 * portal_ctrl.c — pure evil-twin / captive-portal controller state machine
 * (TASKS.md AKN-0008, ADR-0059).
 */
#include "portal_ctrl.h"

#include <string.h>

akn_err_t portal_cfg_validate(const portal_cfg_t *cfg)
{
    if (cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (cfg->ssid_len == 0u || cfg->ssid_len > PORTAL_AP_SSID_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (cfg->channel < PORTAL_CHANNEL_MIN || cfg->channel > PORTAL_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if ((unsigned)cfg->template_id >= PORTAL_TEMPLATE_COUNT) {
        return AKN_ERR_INVALID_ARG;
    }
    switch (cfg->security) {
        case PORTAL_SEC_OPEN:
            return AKN_OK;
        case PORTAL_SEC_WPA2_PSK: {
            size_t len = 0u;
            while (len < PORTAL_AP_PASSWORD_MAX && cfg->password[len] != '\0') {
                unsigned char c = (unsigned char)cfg->password[len];
                if (c < 0x20u || c > 0x7Eu) {
                    return AKN_ERR_INVALID_ARG;
                }
                len++;
            }
            if (len == PORTAL_AP_PASSWORD_MAX) {
                return AKN_ERR_INVALID_ARG; /* missing NUL terminator */
            }
            if (len < PORTAL_AP_PASS_MIN || len > PORTAL_AP_PASS_MAX) {
                return AKN_ERR_INVALID_ARG;
            }
            return AKN_OK;
        }
    }
    return AKN_ERR_INVALID_ARG;
}

void portal_ctrl_init(portal_ctrl_t *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
    }
}

static uint32_t elapsed_from(uint64_t started_us, uint64_t now_us)
{
    if (now_us < started_us) {
        return 0u;
    }
    uint64_t ms = (now_us - started_us) / 1000u;
    if (ms > (uint64_t)UINT32_MAX) {
        return UINT32_MAX;
    }
    return (uint32_t)ms;
}

akn_err_t portal_ctrl_confirm(portal_ctrl_t *c, const portal_cfg_t *cfg)
{
    if (c == NULL || portal_cfg_validate(cfg) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state == PORTAL_STATE_AP_STARTING || c->state == PORTAL_STATE_AP_UP) {
        return AKN_ERR_STATE;
    }
    c->cfg = *cfg;
    c->configured = true;
    c->state = PORTAL_STATE_IDLE;
    c->stop_reason = PORTAL_STOP_NONE;
    c->started_us = 0u;
    c->last_tick_us = 0u;
    c->elapsed_ms = 0u;
    c->client_count = 0u;
    c->captures = 0u;
    return AKN_OK;
}

akn_err_t portal_ctrl_start(portal_ctrl_t *c, uint64_t now_us)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != PORTAL_STATE_IDLE || !c->configured ||
        portal_cfg_validate(&c->cfg) != AKN_OK) {
        return AKN_ERR_STATE;
    }
    c->state = PORTAL_STATE_AP_STARTING;
    c->stop_reason = PORTAL_STOP_NONE;
    c->started_us = now_us;
    c->last_tick_us = now_us;
    c->elapsed_ms = 0u;
    c->client_count = 0u;
    c->captures = 0u;
    return AKN_OK;
}

akn_err_t portal_ctrl_ap_up(portal_ctrl_t *c, uint64_t now_us)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != PORTAL_STATE_AP_STARTING) {
        return AKN_ERR_STATE;
    }
    if (now_us < c->started_us) {
        return AKN_ERR_INVALID_ARG;
    }
    c->state = PORTAL_STATE_AP_UP;
    c->last_tick_us = now_us;
    c->elapsed_ms = elapsed_from(c->started_us, now_us);
    return AKN_OK;
}

akn_err_t portal_ctrl_update(portal_ctrl_t *c, uint64_t now_us, uint16_t clients)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state == PORTAL_STATE_AP_UP) {
        if (now_us < c->started_us) {
            return AKN_ERR_INVALID_ARG;
        }
        c->last_tick_us = now_us;
        c->elapsed_ms = elapsed_from(c->started_us, now_us);
        c->client_count = clients;
    } else {
        c->client_count = 0u;
    }
    return AKN_OK;
}

bool portal_ctrl_add_capture(portal_ctrl_t *c)
{
    if (c == NULL || c->state != PORTAL_STATE_AP_UP) {
        return false;
    }
    if (c->captures == UINT32_MAX) {
        return false;
    }
    c->captures++;
    return true;
}

bool portal_ctrl_stop(portal_ctrl_t *c, uint64_t now_us, portal_stop_reason_t reason)
{
    if (c == NULL) {
        return false;
    }
    if (c->state != PORTAL_STATE_AP_STARTING && c->state != PORTAL_STATE_AP_UP) {
        return false;
    }
    c->elapsed_ms = elapsed_from(c->started_us, now_us);
    c->last_tick_us = now_us;
    c->client_count = 0u;
    c->stop_reason = (reason == PORTAL_STOP_NONE) ? PORTAL_STOP_USER : reason;
    c->state = PORTAL_STATE_STOPPED;
    return true;
}

bool portal_ctrl_stop_user(portal_ctrl_t *c, uint64_t now_us)
{
    return portal_ctrl_stop(c, now_us, PORTAL_STOP_USER);
}

void portal_ctrl_reset(portal_ctrl_t *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
    }
}

const char *portal_state_str(portal_state_t state)
{
    switch (state) {
        case PORTAL_STATE_IDLE:
            return "idle";
        case PORTAL_STATE_AP_STARTING:
            return "starting";
        case PORTAL_STATE_AP_UP:
            return "up";
        case PORTAL_STATE_STOPPED:
            return "stopped";
    }
    return "?";
}

const char *portal_stop_reason_str(portal_stop_reason_t reason)
{
    switch (reason) {
        case PORTAL_STOP_NONE:
            return "none";
        case PORTAL_STOP_USER:
            return "user";
        case PORTAL_STOP_ERROR:
            return "error";
    }
    return "?";
}

const char *portal_security_str(portal_security_t security)
{
    switch (security) {
        case PORTAL_SEC_OPEN:
            return "open";
        case PORTAL_SEC_WPA2_PSK:
            return "wpa2";
    }
    return "?";
}
