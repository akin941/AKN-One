/*
 * lab_transport_spi.c — the lab transport's SPI group on akn_module's lease and SPI device
 * (akn_lab_transport.h, AKN-0706). Target-only: the host tests reach the same guard through the
 * shim in test/host/support/lab_transport_spi_host.c, the emulator test image through its own
 * transport.
 *
 * It calls no SPI driver of its own (akn_module_spi.c is the only file that does, ARCHITECTURE
 * §8) and names no pin: the chip select is the lease's, so the panel's and the card's devices on
 * the same bus cannot be addressed. The guard runs before anything is attached.
 */
#include "akn_lab_transport.h"

akn_err_t akn_lab_transport_spi_xfer(const akn_module_lease_t *l, uint32_t hz, uint8_t mode,
                                         const uint8_t *tx, uint8_t *rx, size_t n)
{
    if (l == NULL || tx == NULL || rx == NULL || !akn_lab_spi_args_ok(hz, mode, n)) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_module_entry_t list[AKN_MODULE_ENTRIES];
    size_t count = akn_module_list(list, AKN_MODULE_ENTRIES);
    if (count > AKN_MODULE_ENTRIES) {
        count = AKN_MODULE_ENTRIES;
    }
    if (!akn_lab_spi_slot_ok(list, count, (int)l->slot)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    akn_module_spi_t *dev = NULL;
    akn_err_t err = akn_module_spi_attach(l, hz, mode, &dev);
    if (err != AKN_OK) {
        return err;
    }
    err = akn_module_spi_xfer(dev, tx, rx, n);
    akn_module_spi_detach(dev);
    return err;
}
