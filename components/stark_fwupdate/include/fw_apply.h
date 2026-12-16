/*
 * fw_apply.h — reading a staged image back, verifying it and writing it to the inactive slot
 * (TASKS.md STARK-1503, ADR-0040 §3-4, ADR-0041). Pure: the staged file and the inactive OTA slot
 * are reached through a port (fw_apply_port_t), which the ESP-IDF adapter (fw_port_esp.c) fills on
 * the target and a fake fills in host tests. This is where the order is decided:
 *
 *   fw_apply_check  reads the whole file and verifies it. It never touches the slot, so an image
 *                   that is refused here has not had a single byte written (ADR-0040 §4).
 *   fw_apply_write  (after the owner confirms) reads the file again and verifies it again while it
 *                   streams it into the slot. Only an image whose verdict is FW_OK *and* whose size
 *                   and SHA-256 are the ones the owner was shown is finished and selected for boot;
 *                   anything else is aborted, and the running slot and the boot selection are
 *                   untouched. The second pass is what makes a file changed between the two calls
 *                   (the staging volume is the owner's) harmless.
 *
 * Both calls use the caller's buffer as the only working memory: nothing is allocated here.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "fw_image.h"
#include "stark_err.h"

typedef struct {
    void *ctx;
    /* The staged file: open it for reading from its start and report its size. */
    stark_err_t (*file_open)(void *ctx, uint32_t *size);
    /* Read up to `cap` bytes from where the last read stopped; *got == 0 is the end of the file. */
    stark_err_t (*file_read)(void *ctx, uint8_t *buf, size_t cap, size_t *got);
    void (*file_close)(void *ctx);
    /* The inactive slot: begin a write of an image of `size` bytes, append to it, then finish it
     * and select it for the next boot — or abort it, leaving the boot selection as it was. */
    stark_err_t (*slot_begin)(void *ctx, uint32_t size);
    stark_err_t (*slot_write)(void *ctx, const uint8_t *buf, size_t len);
    stark_err_t (*slot_finish)(void *ctx);
    void (*slot_abort)(void *ctx);
} fw_apply_port_t;

/* Verifies the staged file against `policy`. STARK_OK means the file was read to its end and
 * *verdict says what the verifier decided (FW_OK fills *info); any other return is an I/O failure
 * (*verdict is then FW_PENDING). The slot is never touched. `buf_len` must be at least 1. */
stark_err_t fw_apply_check(const fw_apply_port_t *port, const fw_image_policy_t *policy,
                           uint8_t *buf, size_t buf_len, fw_verdict_t *verdict,
                           fw_image_info_t *info);

/* Writes the staged file to the inactive slot, verifying it again as it goes. `expected` is the
 * image the owner confirmed (fw_apply_check's info). Returns STARK_OK only when the slot was
 * finished and selected; then *verdict is FW_OK. A refusal in this pass returns
 * STARK_ERR_INVALID_ARG with *verdict set; a file that verifies but is not the confirmed image
 * returns STARK_ERR_STATE; an I/O or slot failure returns that error. In every failure the slot
 * write is aborted. */
stark_err_t fw_apply_write(const fw_apply_port_t *port, const fw_image_policy_t *policy,
                           const fw_image_info_t *expected, uint8_t *buf, size_t buf_len,
                           fw_verdict_t *verdict);
