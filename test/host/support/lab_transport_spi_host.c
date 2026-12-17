/*
 * lab_transport_spi_host.c — the lab transport's SPI group for the host tests (TASKS.md
 * AKN-0706): the production header's guard (akn_lab_spi_args_ok(), akn_lab_spi_slot_ok()) and
 * the lease check in front of the test-only SPI devices (test/fake/fake_lab.c). The production file
 * (components/akn_lab_transport/lab_transport_spi.c) needs akn_module's SPI device, which needs
 * the ESP-IDF driver, and is built only for the target; this one is the same code with the device
 * replaced, so what the guard refuses is refused on the host exactly as it is on the board. The
 * test supplies akn_module_list() and akn_module_lease_valid(). Host tests only.
 */
#include "fake_lab.h"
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
    if (!akn_module_lease_valid(l)) {
        return AKN_ERR_STATE;
    }
    return fake_lab_spi_xfer(l->slot, hz, mode, tx, rx, n);
}
