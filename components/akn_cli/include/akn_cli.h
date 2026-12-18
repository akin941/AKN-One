/*
 * akn_cli.h — Serial CLI over the S3's USB-Serial/JTAG port (TASKS.md
 * AKN-0039, ADR-0087). A read-only, line-based text command interface that
 * complements the screen UI and is scriptable: help, info, status, ls, cat,
 * survey, selftest, version, uptime, echo and reboot confirm.
 *
 * The CLI owns no radio, no screen and no file writes: no command starts
 * Wi-Fi/BLE, transmits or writes storage. It starts automatically at boot as
 * a low-priority task and stays open; console logs remain on UART0 and are
 * never mixed into the CLI port. User file content requested with `cat` is
 * printed raw on the USB port and never logged.
 */
#pragma once

#include "akn_err.h"

/*
 * Install the USB-Serial/JTAG driver and start the CLI task (4096 B stack,
 * low priority, 50 ms poll). Boot-automatic (called once from app_main after
 * the services it reads are initialised). AKN_ERR_STATE when already started,
 * AKN_ERR_IO when the USB-Serial/JTAG driver cannot be installed, AKN_ERR_NO_MEM
 * when the task cannot be created. There is no close path: the CLI is passive
 * and always available while the USB port belongs to USB-Serial/JTAG.
 */
akn_err_t akn_cli_start(void);
