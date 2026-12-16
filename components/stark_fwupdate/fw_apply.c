/*
 * fw_apply.c — verify-then-write over the staged file and the inactive slot (fw_apply.h).
 */
#include "fw_apply.h"

#include <string.h>

static bool port_ok(const fw_apply_port_t *p)
{
    return p != NULL && p->file_open != NULL && p->file_read != NULL && p->file_close != NULL &&
           p->slot_begin != NULL && p->slot_write != NULL && p->slot_finish != NULL &&
           p->slot_abort != NULL;
}

stark_err_t fw_apply_check(const fw_apply_port_t *port, const fw_image_policy_t *policy,
                           uint8_t *buf, size_t buf_len, fw_verdict_t *verdict,
                           fw_image_info_t *info)
{
    if (verdict != NULL) {
        *verdict = FW_PENDING;
    }
    if (!port_ok(port) || policy == NULL || buf == NULL || buf_len == 0u || verdict == NULL ||
        info == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    uint32_t size = 0;
    stark_err_t err = port->file_open(port->ctx, &size);
    if (err != STARK_OK) {
        return err;
    }
    fw_image_t v;
    fw_image_begin(&v, policy, size);
    for (;;) {
        size_t got = 0;
        err = port->file_read(port->ctx, buf, buf_len, &got);
        if (err != STARK_OK) {
            port->file_close(port->ctx);
            return err;
        }
        if (got == 0u) {
            break;
        }
        /* NOTE: the whole file is read even after a refusal latches, so a refusal and an accepted
         * image cost the same reads; a refusal is never cut short by a later read error. */
        fw_image_feed(&v, buf, got);
    }
    port->file_close(port->ctx);
    *verdict = fw_image_end(&v, info);
    return STARK_OK;
}

stark_err_t fw_apply_write(const fw_apply_port_t *port, const fw_image_policy_t *policy,
                           const fw_image_info_t *expected, uint8_t *buf, size_t buf_len,
                           fw_verdict_t *verdict)
{
    if (verdict != NULL) {
        *verdict = FW_PENDING;
    }
    if (!port_ok(port) || policy == NULL || expected == NULL || buf == NULL || buf_len == 0u ||
        verdict == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    uint32_t size = 0;
    stark_err_t err = port->file_open(port->ctx, &size);
    if (err != STARK_OK) {
        return err;
    }
    if (size != expected->size) {
        /* Not the image the owner confirmed: nothing is begun. */
        port->file_close(port->ctx);
        return STARK_ERR_STATE;
    }
    fw_image_t v;
    fw_image_begin(&v, policy, size);
    if (v.verdict != FW_PENDING) {
        port->file_close(port->ctx);
        *verdict = v.verdict;
        return STARK_ERR_INVALID_ARG;
    }
    err = port->slot_begin(port->ctx, size);
    if (err != STARK_OK) {
        port->file_close(port->ctx);
        return err;
    }
    for (;;) {
        size_t got = 0;
        err = port->file_read(port->ctx, buf, buf_len, &got);
        if (err != STARK_OK || got == 0u) {
            break;
        }
        if (fw_image_feed(&v, buf, got) != FW_PENDING) {
            break; /* refused in this pass: stop writing at once */
        }
        err = port->slot_write(port->ctx, buf, got);
        if (err != STARK_OK) {
            break;
        }
    }
    port->file_close(port->ctx);
    fw_image_info_t info;
    fw_verdict_t got_verdict = err == STARK_OK ? fw_image_end(&v, &info) : FW_PENDING;
    if (err == STARK_OK && got_verdict != FW_OK) {
        err = STARK_ERR_INVALID_ARG;
    } else if (err == STARK_OK && (info.size != expected->size ||
                                   memcmp(info.sha256, expected->sha256, FW_SHA256_LEN) != 0)) {
        err = STARK_ERR_STATE;
    }
    if (err != STARK_OK) {
        port->slot_abort(port->ctx);
        *verdict = got_verdict;
        return err;
    }
    err = port->slot_finish(port->ctx);
    if (err != STARK_OK) {
        port->slot_abort(port->ctx);
        return err;
    }
    *verdict = FW_OK;
    return STARK_OK;
}
