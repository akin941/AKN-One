/*
 * stark_usb_msc.h — the `fwstage` volume and the native USB port as one mass-storage interface
 * (TASKS.md STARK-1504, ADR-0040 §4, ADR-0042). The only code that exposes storage over USB.
 *
 * The volume has exactly one owner at a time, so the host and the device never write it together:
 *   * exported: the USB stack is installed and the host sees one MSC interface backed by the
 *     `fwstage` partition (Espressif's VID, the stack's MSC-only PID, "STARK ONE" strings and
 *     SCSI identity, no serial number);
 *   * mounted: the USB stack is uninstalled and the device reads the FAT volume at
 *     STARK_USB_MSC_BASE;
 *   * off: neither.
 *
 * Nothing installs it at boot or on a plug: only the firmware-update service does, when the owner
 * arms the Firmware Update app (ADR-0042 §2; scripts/check_hid_policy.py). It shares the native
 * USB port with stark_usb_transport (the HID keyboard); only one of the two is installed at a time.
 *
 * One caller: stark_fwupdate.
 */
#pragma once

#include <stdbool.h>

#include "stark_err.h"

#define STARK_USB_MSC_VID       0x303Au /* Espressif */
#define STARK_USB_MSC_PID       0x4002u /* esp_tinyusb's PID for an MSC-only device */
#define STARK_USB_MSC_PARTITION "fwstage"
#define STARK_USB_MSC_BASE      "/fwstage"

typedef enum {
    STARK_USB_MSC_OFF = 0,  /* no USB stack, no mount */
    STARK_USB_MSC_EXPORTED, /* the USB host owns the volume */
    STARK_USB_MSC_MOUNTED,  /* the device owns it, at STARK_USB_MSC_BASE */
} stark_usb_msc_owner_t;

/* Gives the volume to the USB host: formats it if it holds no FAT, then installs the stack and
 * connects to the bus. From MOUNTED the device's mount is closed first. STARK_ERR_BUSY when the
 * USB port is in use already (the HID keyboard), STARK_ERR_NOT_FOUND without the partition,
 * STARK_ERR_IO when the volume or the stack does not come up (nothing is left installed). */
stark_err_t stark_usb_msc_export(void);

/* Gives the volume to the device: the stack is disconnected and uninstalled, and the FAT volume is
 * mounted at STARK_USB_MSC_BASE. From OFF it only mounts. */
stark_err_t stark_usb_msc_mount(void);

/* Uninstalls the stack and closes the volume, whoever owned it. Safe when off. */
void stark_usb_msc_release(void);

stark_usb_msc_owner_t stark_usb_msc_owner(void);

/* True while exported and a host has configured the device. */
bool stark_usb_msc_host_mounted(void);
