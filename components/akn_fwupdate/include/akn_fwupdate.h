/*
 * akn_fwupdate.h — the firmware-update service (TASKS.md AKN-1503, ADR-0040, ADR-0041): the
 * ESP-IDF binding of the pure core (fw_image, fw_update, fw_apply). akn_fwupdate.c is the only
 * file in the firmware that includes an esp_ota header (AKN-1503 AC 3, scripts/check.sh).
 *
 * At boot (akn_fwupdate_init) it asks the bootloader what the running image is. A freshly
 * applied image on its first boot is pending: it is confirmed here, once the boot has reached a
 * running UI, and from then on the bootloader keeps it. An image that never gets this far is
 * rolled back by the bootloader on the next reset (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE).
 *
 * The update itself is driven by the Firmware Update app (AKN-1505) from its worker: arm, check
 * the staged file, then apply it on the owner's confirmation (or decline). Each call is one
 * transition of the core's state machine (fw_update.h) and is refused with AKN_ERR_STATE out of
 * order. The calls are serialised by a mutex; check and apply read the whole file and may take
 * seconds, so they are never called from the UI task.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "fw_apply.h"
#include "fw_image.h"
#include "fw_update.h"
#include "akn_err.h"

/* Reads the boot state, confirms a pending image and logs one line:
 *   fwupdate: boot slot=<label> state=<normal|pending|rolled back> version=<v>
 * and, for a pending image, `fwupdate: self-confirmed slot=<label>`. Call once, after the UI task
 * runs. */
akn_err_t akn_fwupdate_init(void);

/* The running app slot, for the Self-Test flash check. */
akn_err_t akn_fwupdate_running_slot(uint32_t *offset, uint32_t *size);

/* The machine's state as of its last transition; never blocks, so the UI task may poll it. */
fw_state_t akn_fwupdate_state(void);

/* The running image's version string (its esp_app_desc). */
const char *akn_fwupdate_running_version(void);

/* While armed: true once a USB host has configured the device (the volume is on its desktop). */
bool akn_fwupdate_host_connected(void);

/* The current or last pass over the staged file: bytes read so far, and the file's size. Any task.
 */
void akn_fwupdate_progress(uint32_t *done, uint32_t *total);

/* After a successful apply (PENDING_VERIFY): restarts into the new image, which confirms itself
 * once its UI runs or is rolled back by the bootloader. AKN_ERR_STATE in any other state. */
akn_err_t akn_fwupdate_restart(void);

/* Polled between the 4 KB chunks of a check or an apply: true stops it (AKN_ERR_CANCELLED; an
 * apply aborts the slot, so the running slot and the boot selection stay as they were). NULL never
 * stops. The app passes akn_app_worker_should_stop. */
typedef bool (*akn_fwupdate_stop_fn)(void);

/* The staged file's path, on the fwstage volume while the device owns it. */
#define AKN_FWUPDATE_STAGED "/fwstage/firmware.bin"

/* IDLE -> RECEIVING, and the fwstage volume is exported to the USB host (akn_usb_msc). If the
 * volume or the USB stack does not come up, the machine stays IDLE and the error is returned (the
 * app shows it). Called only from the Firmware Update app (scripts/check_hid_policy.py). */
akn_err_t akn_fwupdate_arm(void);
/* RECEIVING -> IDLE: the USB stack is uninstalled and the volume closed. */
akn_err_t akn_fwupdate_disarm(void);

/* Takes the volume back from the host (the USB stack is uninstalled first), then reads the staged
 * file at `path` back and verifies it against the running image (project, chip,
 * anti-rollback floor, the inactive slot's size). Moves RECEIVING -> VERIFYING -> READY (FW_OK) or
 * IDLE (refused; the volume is closed). Returns AKN_OK when a verdict was reached (it is in
 * *verdict; *info is filled for FW_OK); an I/O error leaves the machine in RECEIVING. Nothing is
 * written to any slot. */
akn_err_t akn_fwupdate_check(const char *path, akn_fwupdate_stop_fn stop,
                                 fw_verdict_t *verdict, fw_image_info_t *info);

/* The owner declined the verified image: READY -> IDLE, the volume closed. */
akn_err_t akn_fwupdate_decline(void);

/* The owner confirmed: writes the staged file at `path` to the inactive slot, verifying it again
 * and requiring it to be the image check verified, then selects that slot for the next boot.
 * READY -> APPLYING -> PENDING_VERIFY (AKN_OK) or IDLE (any failure; the running slot and the
 * boot selection are untouched). The volume is closed either way. The caller restarts the device to
 * boot the new image. */
akn_err_t akn_fwupdate_apply(const char *path, akn_fwupdate_stop_fn stop,
                                 fw_verdict_t *verdict);
