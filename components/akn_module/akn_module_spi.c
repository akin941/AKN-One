/*
 * akn_module_spi.c — a claimed slot's device on the shared SPI2 bus
 * (akn_module.h, AKN-0503). The third legitimate SPI2 user (ARCHITECTURE
 * §8); ESP-IDF's spi_master bus lock keeps its transactions apart from the
 * panel's and the SD card's, and AKN adds no bus mutex (ADR-0018 §4).
 * Target-only.
 */
#include <string.h>
#include "driver/spi_master.h"
#include "akn_module.h"

struct akn_module_spi {
    akn_module_lease_t lease;
    spi_device_handle_t dev;
};

static akn_module_spi_t s_devs[AKN_MODULE_SLOTS]; /* no allocation of ours */

akn_err_t akn_module_spi_attach(const akn_module_lease_t *l, uint32_t hz, uint8_t mode,
                                    akn_module_spi_t **out)
{
    if (l == NULL || out == NULL || l->slot >= AKN_MODULE_SLOTS || mode > 3) {
        return AKN_ERR_INVALID_ARG;
    }
    int cs = -1;
    int irq0 = -1;
    int irq1 = -1;
    akn_err_t err = akn_module_lease_pins(l, &cs, &irq0, &irq1);
    if (err != AKN_OK) {
        return err;
    }
    akn_module_spi_t *d = &s_devs[l->slot];
    if (cs < 0) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (d->dev != NULL) {
        return AKN_ERR_BUSY;
    }
    const spi_device_interface_config_t cfg = {
        .clock_speed_hz = (int)hz,
        .mode = mode,
        .spics_io_num = cs,
        .queue_size = 1,
    };
    if (spi_bus_add_device(SPI2_HOST, &cfg, &d->dev) != ESP_OK) {
        d->dev = NULL;
        return AKN_ERR_IO;
    }
    d->lease = *l;
    *out = d;
    return AKN_OK;
}

akn_err_t akn_module_spi_xfer(akn_module_spi_t *d, const void *tx, void *rx, size_t len)
{
    if (d == NULL || d->dev == NULL || len == 0) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!akn_module_lease_valid(&d->lease)) {
        return AKN_ERR_STATE; /* the module is gone: nothing reaches the bus */
    }
    spi_transaction_t t;
    memset(&t, 0, sizeof t);
    t.length = len * 8;
    t.tx_buffer = tx;
    t.rx_buffer = rx;
    return spi_device_transmit(d->dev, &t) == ESP_OK ? AKN_OK : AKN_ERR_IO;
}

void akn_module_spi_detach(akn_module_spi_t *d)
{
    if (d != NULL && d->dev != NULL) {
        (void)spi_bus_remove_device(d->dev);
        d->dev = NULL;
    }
}
