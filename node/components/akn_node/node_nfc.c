/*
 * node_nfc.c — optional RC522 NFC read port on the ESP32-C3 helper node
 * (AKN-0036, ADR-0084). The only ESP-IDF SPI/GPIO caller in the node firmware.
 * Uses the repository's pure MFRC522 driver (components/akn_nfc/rc522.c) and
 * the pure tag identifier (nfc_ident.c) unchanged. Lazy bring-up on the first
 * command; the RF field is off between reads and after every read.
 *
 * Logs carry counts/status only — never the UID, ATQA or SAK (the UID is shown
 * on the main screen, SECURITY_SCOPE).
 */
#include "node_nfc.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nfc_ident.h"
#include "nfc_types.h"
#include "node_pins.h"
#include "rc522.h"

#define NODE_RC522_SPI_HZ   4000000
#define NODE_RC522_SPI_MAX  64u
#define NODE_RC522_POLL_MS  10u

static const char *TAG = "node_nfc";

static bool s_ready;
static spi_device_handle_t s_spi;
static rc522_t s_rc;

static uint8_t spi_addr(uint8_t reg, bool read)
{
    return (uint8_t)((read ? 0x80u : 0x00u) | ((reg & 0x3Fu) << 1));
}

static akn_err_t rc_write(void *ctx, uint8_t reg, const uint8_t *buf, size_t len)
{
    (void)ctx;
    if (s_spi == NULL || buf == NULL || len == 0u || len > NODE_RC522_SPI_MAX) {
        return AKN_ERR_IO;
    }
    uint8_t tx[1u + NODE_RC522_SPI_MAX];
    tx[0] = spi_addr(reg, false);
    memcpy(&tx[1], buf, len);
    spi_transaction_t t;
    memset(&t, 0, sizeof t);
    t.length = (len + 1u) * 8u;
    t.tx_buffer = tx;
    return spi_device_polling_transmit(s_spi, &t) == ESP_OK ? AKN_OK : AKN_ERR_IO;
}

static akn_err_t rc_read(void *ctx, uint8_t reg, uint8_t *buf, size_t len)
{
    (void)ctx;
    if (s_spi == NULL || buf == NULL || len == 0u || len > NODE_RC522_SPI_MAX) {
        return AKN_ERR_IO;
    }
    uint8_t tx[1u + NODE_RC522_SPI_MAX];
    uint8_t rx[1u + NODE_RC522_SPI_MAX];
    memset(tx, spi_addr(reg, true), len + 1u);
    tx[len] = 0x00u;
    memset(rx, 0, sizeof rx);
    spi_transaction_t t;
    memset(&t, 0, sizeof t);
    t.length = (len + 1u) * 8u;
    t.tx_buffer = tx;
    t.rx_buffer = rx;
    akn_err_t err = spi_device_polling_transmit(s_spi, &t) == ESP_OK ? AKN_OK : AKN_ERR_IO;
    if (err == AKN_OK) {
        memcpy(buf, &rx[1], len);
    }
    return err;
}

static uint32_t rc_now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)((uint64_t)esp_timer_get_time() / 1000u);
}

static void rc_delay_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static void close_bus(void)
{
    if (s_spi != NULL) {
        (void)spi_bus_remove_device(s_spi);
        s_spi = NULL;
        (void)spi_bus_free(SPI2_HOST);
    }
    (void)gpio_set_level((gpio_num_t)NODE_PIN_RC522_RST, 0);
    s_ready = false;
}

static akn_err_t open_bus(void)
{
    const gpio_config_t rst_cfg = {
        .pin_bit_mask = (1ULL << NODE_PIN_RC522_RST),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&rst_cfg) != ESP_OK ||
        gpio_set_level((gpio_num_t)NODE_PIN_RC522_RST, 1) != ESP_OK) {
        return AKN_ERR_IO;
    }
    const spi_bus_config_t bus_cfg = {
        .mosi_io_num = NODE_PIN_RC522_MOSI,
        .miso_io_num = NODE_PIN_RC522_MISO,
        .sclk_io_num = NODE_PIN_RC522_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = (int)NODE_RC522_SPI_MAX,
    };
    if (spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_DISABLED) != ESP_OK) {
        ESP_LOGW(TAG, "spi bus init failed");
        return AKN_ERR_IO;
    }
    const spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = NODE_RC522_SPI_HZ,
        .mode = 0,
        .spics_io_num = NODE_PIN_RC522_CS,
        .queue_size = 1,
    };
    if (spi_bus_add_device(SPI2_HOST, &dev_cfg, &s_spi) != ESP_OK) {
        s_spi = NULL;
        (void)spi_bus_free(SPI2_HOST);
        return AKN_ERR_IO;
    }
    const rc522_io_t io = {
        .write = rc_write,
        .read = rc_read,
        .now_ms = rc_now_ms,
        .delay_ms = rc_delay_ms,
        .ctx = NULL,
    };
    rc522_bind(&s_rc, &io);
    uint8_t version = 0u;
    akn_err_t err = rc522_detect(&s_rc, &version);
    if (err != AKN_OK) {
        ESP_LOGW(TAG, "rc522 not detected");
        close_bus();
        return AKN_ERR_IO;
    }
    ESP_LOGI(TAG, "rc522 ready");
    s_ready = true;
    return AKN_OK;
}

void node_nfc_init(void)
{
    /* Boot-time reset of cached state only: no SPI/pin/chip call (lazy open). */
    s_ready = false;
    s_spi = NULL;
}

akn_err_t node_nfc_read(uint8_t timeout_s, node_nfc_tag_t *out)
{
    if (out == NULL || timeout_s < NODE_PROTO_NFC_MIN_TIMEOUT_S ||
        timeout_s > NODE_PROTO_NFC_MAX_TIMEOUT_S) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (!s_ready) {
        akn_err_t err = open_bus();
        if (err != AKN_OK) {
            return err;
        }
    }
    if (rc522_present(&s_rc) != AKN_OK) {
        close_bus();
        return AKN_ERR_IO;
    }
    if (rc522_field(&s_rc, true) != AKN_OK) {
        return AKN_ERR_IO;
    }
    bool found = false;
    nfc_tag_t tag;
    memset(&tag, 0, sizeof tag);
    const uint64_t start = (uint64_t)esp_timer_get_time();
    const uint64_t limit = (uint64_t)timeout_s * 1000000u;
    akn_err_t err = AKN_OK;
    for (;;) {
        err = rc522_activate(&s_rc, &found, &tag);
        if (err != AKN_OK) {
            break;
        }
        if (found) {
            break;
        }
        uint64_t now = (uint64_t)esp_timer_get_time();
        if (now - start >= limit) {
            break;
        }
        uint64_t left = limit - (now - start);
        uint32_t wait_ms = NODE_RC522_POLL_MS;
        if (left < (uint64_t)wait_ms * 1000u) {
            wait_ms = (uint32_t)(left / 1000u);
        }
        vTaskDelay(pdMS_TO_TICKS(wait_ms));
    }
    if (found) {
        rc522_halt(&s_rc);
    }
    (void)rc522_field(&s_rc, false);
    if (err != AKN_OK) {
        return AKN_ERR_IO;
    }
    if (found) {
        out->found = 1u;
        out->uid_len = tag.uid_len;
        memcpy(out->uid, tag.uid, tag.uid_len);
        out->atqa = tag.atqa;
        out->sak = tag.sak;
        out->type = (uint8_t)nfc_ident(tag.atqa, tag.sak, NULL);
    }
    ESP_LOGI(TAG, "read done found=%u type=%u", (unsigned)out->found, (unsigned)out->type);
    return AKN_OK;
}
