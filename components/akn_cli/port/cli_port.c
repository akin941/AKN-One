/*
 * cli_port.c — the USB-Serial/JTAG port for the AKN ONE Serial CLI (TASKS.md
 * AKN-0039, ADR-0087). Target-only: the only file in the firmware that calls
 * usb_serial_jtag_* APIs. The console log output stays on UART0 (sdkconfig:
 * ESP_CONSOLE_UART_DEFAULT, secondary none), so logs are never mixed into the
 * CLI's USB port.
 *
 * One low-priority task (4096 B stack, core 0) polls the driver with a 50 ms
 * read block, feeds bytes into the pure cli_core and writes the framed
 * response back to the same port through the cli_io_step() transport table.
 * Starts automatically at boot from app_main; no radio, no screen, no
 * ownership, no teardown needed. No command output or file content is logged.
 */
#include "akn_cli.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"
#include "akn_log.h"
#include "cli_core.h"
#include "cli_services.h"
#include "driver/usb_serial_jtag.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define CLI_TASK_STACK 4096u
#define CLI_TASK_PRIO  2u
#define CLI_TASK_CORE  0 /* the UI task runs on core 1 */
#define CLI_POLL_MS    50u
#define CLI_RX_BUF     128u
#define CLI_TX_BUF     512u

/* Large CLI state (line buffer, survey table, selftest rows) in PSRAM, same
 * pattern as the Web UI server state (ADR-0031): the internal-RAM boot heap
 * floor stays above the 200 kB gate. */
static EXT_RAM_BSS_ATTR cli_ctx_t s_cli;
static bool s_started;

static int port_read(void *ctx, char *buf, size_t cap, uint32_t timeout_ms)
{
    (void)ctx;
    uint32_t ticks = pdMS_TO_TICKS(timeout_ms);
    if (ticks == 0u) {
        ticks = 1u;
    }
    return usb_serial_jtag_read_bytes(buf, (uint32_t)cap, ticks);
}

static int port_write(void *ctx, const char *buf, size_t len, uint32_t timeout_ms)
{
    (void)ctx;
    uint32_t ticks = pdMS_TO_TICKS(timeout_ms);
    if (ticks == 0u) {
        ticks = 1u;
    }
    int w = usb_serial_jtag_write_bytes(buf, len, ticks);
    if (w > 0) {
        /* Push the frame out of the TX ring before returning so a response
         * (notably "rebooting..." before esp_restart) reaches the host. */
        (void)usb_serial_jtag_wait_tx_done(ticks);
    }
    return w;
}

static const cli_io_ops_t s_io = {
    .ctx = NULL,
    .read = port_read,
    .write = port_write,
};

static void cli_task(void *arg)
{
    (void)arg;
    for (;;) {
        int n = cli_io_step(&s_cli, &s_io);
        if (n <= 0) {
            /* The read blocks for CLI_POLL_MS when the driver honours the
             * timeout; the delay also keeps an idle/emulated port from
             * spinning when a read returns 0 immediately. */
            vTaskDelay(pdMS_TO_TICKS(CLI_POLL_MS));
        }
    }
}

akn_err_t akn_cli_start(void)
{
    if (s_started) {
        return AKN_ERR_STATE;
    }
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.rx_buffer_size = CLI_RX_BUF;
    cfg.tx_buffer_size = CLI_TX_BUF;
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
        AKN_LOGE("cli", "usb-serial/jtag driver install failed");
        return AKN_ERR_IO;
    }
    cli_init(&s_cli, cli_services_get());
    if (xTaskCreatePinnedToCore(cli_task, "akn_cli", CLI_TASK_STACK, NULL, CLI_TASK_PRIO,
                                NULL, CLI_TASK_CORE) != pdPASS) {
        (void)usb_serial_jtag_driver_uninstall();
        AKN_LOGE("cli", "task create failed");
        return AKN_ERR_NO_MEM;
    }
    s_started = true;
    AKN_LOGI("cli", "serial cli ready (usb-serial/jtag, read-only, line<=%u)",
             (unsigned)(CLI_LINE_MAX - 1u));
    return AKN_OK;
}
