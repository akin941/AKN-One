/*
 * fw_update.c — the firmware update's state machine (TASKS.md STARK-1502). See fw_update.h.
 */
#include "fw_update.h"

#include <string.h>

static stark_err_t move(fw_update_t *u, fw_state_t from, fw_state_t to)
{
    if (u->state != from) {
        return STARK_ERR_STATE;
    }
    u->state = to;
    return STARK_OK;
}

void fw_update_boot(fw_update_t *u, fw_boot_t boot)
{
    memset(u, 0, sizeof(*u));
    u->verdict = FW_PENDING;
    switch (boot) {
        case FW_BOOT_PENDING:
            u->state = FW_PENDING_VERIFY;
            break;
        case FW_BOOT_ROLLED_BACK:
            u->state = FW_ROLLED_BACK;
            break;
        case FW_BOOT_NORMAL:
            u->state = FW_IDLE;
            break;
    }
}

stark_err_t fw_update_arm(fw_update_t *u)
{
    if (u->state != FW_IDLE && u->state != FW_CONFIRMED && u->state != FW_ROLLED_BACK) {
        return STARK_ERR_STATE;
    }
    u->state = FW_RECEIVING;
    u->why = FW_WHY_NONE;
    u->verdict = FW_PENDING;
    memset(&u->image, 0, sizeof(u->image));
    return STARK_OK;
}

stark_err_t fw_update_disarm(fw_update_t *u)
{
    return move(u, FW_RECEIVING, FW_IDLE);
}

stark_err_t fw_update_staged(fw_update_t *u)
{
    return move(u, FW_RECEIVING, FW_VERIFYING);
}

stark_err_t fw_update_verified(fw_update_t *u, fw_verdict_t verdict, const fw_image_info_t *info)
{
    STARK_CHECK(verdict != FW_PENDING, STARK_ERR_INVALID_ARG);
    STARK_CHECK(verdict != FW_OK || info != NULL, STARK_ERR_INVALID_ARG);
    if (u->state != FW_VERIFYING) {
        return STARK_ERR_STATE;
    }
    u->verdict = verdict;
    if (verdict == FW_OK) {
        u->image = *info;
        u->state = FW_READY;
    } else {
        u->why = FW_WHY_REFUSED;
        u->state = FW_IDLE;
    }
    return STARK_OK;
}

stark_err_t fw_update_decline(fw_update_t *u)
{
    return move(u, FW_READY, FW_IDLE);
}

stark_err_t fw_update_confirm(fw_update_t *u)
{
    return move(u, FW_READY, FW_APPLYING);
}

stark_err_t fw_update_applied(fw_update_t *u, bool ok)
{
    STARK_CHECK_RET(move(u, FW_APPLYING, ok ? FW_PENDING_VERIFY : FW_IDLE));
    if (!ok) {
        u->why = FW_WHY_APPLY_FAILED;
    }
    return STARK_OK;
}

stark_err_t fw_update_self_confirm(fw_update_t *u)
{
    return move(u, FW_PENDING_VERIFY, FW_CONFIRMED);
}

stark_err_t fw_update_rollback(fw_update_t *u)
{
    return move(u, FW_PENDING_VERIFY, FW_ROLLED_BACK);
}

fw_state_t fw_update_state(const fw_update_t *u)
{
    return u->state;
}

fw_why_t fw_update_why(const fw_update_t *u)
{
    return u->why;
}

fw_verdict_t fw_update_verdict(const fw_update_t *u)
{
    return u->verdict;
}

const char *fw_state_str(fw_state_t s)
{
    switch (s) {
        case FW_IDLE:
            return "IDLE";
        case FW_RECEIVING:
            return "RECEIVING";
        case FW_VERIFYING:
            return "VERIFYING";
        case FW_READY:
            return "READY";
        case FW_APPLYING:
            return "APPLYING";
        case FW_PENDING_VERIFY:
            return "PENDING_VERIFY";
        case FW_CONFIRMED:
            return "CONFIRMED";
        case FW_ROLLED_BACK:
            return "ROLLED_BACK";
    }
    return "?";
}
