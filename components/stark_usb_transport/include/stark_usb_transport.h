/*
 * stark_usb_transport.h — the native USB port as a HID keyboard (TASKS.md STARK-1204, ADR-0036
 * §1-3, §7). The only code that calls the USB stack (esp_tinyusb over TinyUSB). It declares one
 * interface, a boot-protocol keyboard, with Espressif's VID, the stack's HID PID and "STARK ONE"
 * strings, and no serial number: no storage, serial, mouse or vendor interface exists.
 *
 * Nothing installs it at boot: only the HID service does, when the user arms the keyboard in its
 * app (ADR-0036 §3; scripts/check_hid_policy.py, STARK-1207). The emulator USB test image
 * substitutes this component with a fake host (test/emu/usb_image).
 *
 * One caller: stark_hid.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "stark_err.h"

#define STARK_USB_VID          0x303Au /* Espressif */
#define STARK_USB_PID          0x4004u /* esp_tinyusb's PID for a HID-only device */
#define STARK_USB_REPORT_BYTES 8u      /* the boot-keyboard report */

typedef enum {
    STARK_USB_HOST_NONE = 0,  /* installed, no host has configured the device */
    STARK_USB_HOST_MOUNTED,   /* a host configured it: reports may be sent */
    STARK_USB_HOST_SUSPENDED, /* the host suspended the bus */
} stark_usb_host_t;

/* Installs the stack and connects to the bus. STARK_ERR_BUSY when installed already,
 * STARK_ERR_IO when the stack does not come up (the in-app status, ADR-0036 §3). */
stark_err_t stark_usb_transport_install(void);

/* Disconnects and uninstalls. Safe when not installed. */
void stark_usb_transport_uninstall(void);

bool stark_usb_transport_installed(void);

/* The host's state, as the stack last reported it. */
stark_usb_host_t stark_usb_transport_host(void);

/* Sends one keyboard report, waiting at most a few milliseconds for the endpoint. False when
 * not mounted, suspended, or the endpoint stays busy: the caller treats that as the host
 * gone. */
bool stark_usb_transport_send(const uint8_t report[STARK_USB_REPORT_BYTES]);
