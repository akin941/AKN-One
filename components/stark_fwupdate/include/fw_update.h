/*
 * fw_update.h — the firmware update's state machine (TASKS.md STARK-1502, ADR-0040 §2-4). Pure:
 * the adapter (STARK-1503) and the app (STARK-1505) report what happened; this decides what may
 * happen next.
 *
 *   IDLE --arm--> RECEIVING --staged--> VERIFYING --verified ok--> READY --confirm--> APPLYING
 *   APPLYING --applied ok--> PENDING_VERIFY --self-confirm--> CONFIRMED
 *                            PENDING_VERIFY --rollback-----> ROLLED_BACK
 *
 *   RECEIVING --disarm--> IDLE              (the owner leaves before staging)
 *   VERIFYING --verified refused--> IDLE    (the reason is kept: fw_update_reason)
 *   READY --decline--> IDLE                 (the owner does not confirm)
 *   APPLYING --applied failed--> IDLE       (the running slot is untouched; reason kept)
 *   CONFIRMED, ROLLED_BACK --arm--> RECEIVING (a later update)
 *
 * PENDING_VERIFY holds: once an image is written and selected, only its own boot can decide it.
 * Every other event is refused there (STARK_ERR_STATE), so the app cannot arm, stage or apply on
 * top of an unconfirmed image. After a reset the adapter starts the machine from what the
 * bootloader reports (fw_update_boot).
 */
#pragma once

#include "fw_image.h"
#include "stark_err.h"

typedef enum {
    FW_IDLE = 0,
    FW_RECEIVING,
    FW_VERIFYING,
    FW_READY,
    FW_APPLYING,
    FW_PENDING_VERIFY,
    FW_CONFIRMED,
    FW_ROLLED_BACK,
} fw_state_t;

/* What the bootloader says about the running image at boot. */
typedef enum {
    FW_BOOT_NORMAL = 0,  /* a valid (or never-updated) image: IDLE */
    FW_BOOT_PENDING,     /* a freshly applied image on its first boot: PENDING_VERIFY */
    FW_BOOT_ROLLED_BACK, /* the previous image runs after a failed one: ROLLED_BACK */
} fw_boot_t;

/* Why the last update stopped short of READY or PENDING_VERIFY. */
typedef enum {
    FW_WHY_NONE = 0,
    FW_WHY_REFUSED,      /* the verifier refused the image: see fw_update_verdict */
    FW_WHY_APPLY_FAILED, /* the OTA write or boot selection failed */
} fw_why_t;

typedef struct {
    fw_state_t state;
    fw_why_t why;
    fw_verdict_t verdict;  /* the last verification's verdict */
    fw_image_info_t image; /* the verified image (READY and after) */
} fw_update_t;

void fw_update_boot(fw_update_t *u, fw_boot_t boot);

stark_err_t fw_update_arm(fw_update_t *u);
stark_err_t fw_update_disarm(fw_update_t *u);
stark_err_t fw_update_staged(fw_update_t *u);
/* The verifier's verdict (fw_image_end). `info` is read only when the verdict is FW_OK. A verdict
 * of FW_PENDING is not a verdict and is refused (STARK_ERR_INVALID_ARG). */
stark_err_t fw_update_verified(fw_update_t *u, fw_verdict_t verdict, const fw_image_info_t *info);
stark_err_t fw_update_decline(fw_update_t *u);
stark_err_t fw_update_confirm(fw_update_t *u);
stark_err_t fw_update_applied(fw_update_t *u, bool ok);
stark_err_t fw_update_self_confirm(fw_update_t *u);
stark_err_t fw_update_rollback(fw_update_t *u);

fw_state_t fw_update_state(const fw_update_t *u);
fw_why_t fw_update_why(const fw_update_t *u);
fw_verdict_t fw_update_verdict(const fw_update_t *u);

const char *fw_state_str(fw_state_t s);
