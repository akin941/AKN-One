/*
 * akn_usb_msc.h — a FAT volume and the native USB port as one mass-storage interface
 * (TASKS.md AKN-1504/AKN-0003, ADR-0040 §4, ADR-0042, ADR-0051). The only code that exposes
 * storage over USB.
 *
 * One volume is exposed at a time, chosen by akn_usb_msc_export(): the dormant firmware-update
 * staging volume (`fwstage`) or the internal-flash user storage partition (`storage`, ADR-0051).
 * The volume has exactly one owner at a time, so the host and the device never write it together:
 *   * exported: the USB stack is installed and the host sees one MSC interface backed by the
 *     chosen partition (Espressif's VID, the stack's MSC-only PID, "AKN ONE" strings and SCSI
 *     identity, no serial number);
 *   * mounted: the USB stack is uninstalled and the device reads the FAT volume at its base path
 *     (AKN_USB_MSC_BASE for fwstage);
 *   * off: neither.
 *
 * Nothing installs it at boot or on a plug: only the firmware-update service (fwstage, when the
 * owner arms the Firmware Update app, ADR-0042 §2) and the storage service (storage, when the
 * owner arms USB export in the Storage app, ADR-0051) arm it; scripts/check_hid_policy.py holds
 * both rules. It shares the native USB port with akn_usb_transport (the HID keyboard); only one
 * of the two is installed at a time.
 *
 * Callers: akn_fwupdate (fwstage) and akn_storage (storage).
 */
#pragma once

#include <stdbool.h>

#include "akn_err.h"

#define AKN_USB_MSC_VID               0x303Au /* Espressif */
#define AKN_USB_MSC_PID               0x4002u /* esp_tinyusb's PID for an MSC-only device */
#define AKN_USB_MSC_PARTITION         "fwstage"
#define AKN_USB_MSC_BASE              "/fwstage"
#define AKN_USB_MSC_STORAGE_PARTITION "storage"
#define AKN_USB_MSC_STORAGE_BASE      "/usbexport"

typedef enum {
    AKN_USB_MSC_VOLUME_FWSTAGE = 0, /* the firmware-update staging volume */
    AKN_USB_MSC_VOLUME_STORAGE,     /* the internal-flash user storage partition (ADR-0051) */
} akn_usb_msc_volume_t;

typedef enum {
    AKN_USB_MSC_OFF = 0,  /* no USB stack, no mount */
    AKN_USB_MSC_EXPORTED, /* the USB host owns the volume */
    AKN_USB_MSC_MOUNTED,  /* the device owns it, at its base path */
} akn_usb_msc_owner_t;

/* Gives `volume` to the USB host: formats it if it holds no FAT, then installs the stack and
 * connects to the bus. From MOUNTED the device's mount is closed first. AKN_ERR_BUSY when the
 * USB port is in use already (the HID keyboard) or another volume is exported or still held,
 * AKN_ERR_NOT_FOUND without the partition, AKN_ERR_IO when the volume or the stack does not come
 * up (nothing is left installed). */
akn_err_t akn_usb_msc_export(akn_usb_msc_volume_t volume);

/* Gives the volume to the device: the stack is disconnected and uninstalled, and the FAT volume is
 * mounted at AKN_USB_MSC_BASE. From OFF it only mounts. */
akn_err_t akn_usb_msc_mount(void);

/* Uninstalls the stack and closes the volume, whoever owned it. Safe when off. */
void akn_usb_msc_release(void);

akn_usb_msc_owner_t akn_usb_msc_owner(void);

/* True while exported and a host has configured the device. */
bool akn_usb_msc_host_mounted(void);
