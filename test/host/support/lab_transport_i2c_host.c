/*
 * lab_transport_i2c_host.c — the lab transport's I2C group for the host tests (TASKS.md
 * AKN-0704): the production header's guard (akn_lab_i2c_args_ok(), akn_lab_i2c_allowed())
 * in front of the test-only bus (test/fake/fake_lab.c). The production file
 * (components/akn_lab_transport/lab_transport_i2c.c) needs ESP-IDF's I2C master driver and is
 * built only for the target; this one is the same code with the driver replaced, so what the
 * guard refuses is refused on the host exactly as it is on the board. The test's own
 * akn_board_pins() and akn_module_caps() decide the EEPROM addresses and whether NFC is
 * confirmed. Host tests only.
 */
#include "fake_lab.h"
#include "akn_lab_transport.h"

akn_err_t akn_lab_transport_i2c_probe(uint8_t addr, uint32_t timeout_ms)
{
    if (!akn_lab_i2c_args_ok(addr, 0u, 0u, 0u, timeout_ms)) {
        return AKN_ERR_INVALID_ARG;
    }
    return fake_lab_i2c_probe(addr);
}

akn_err_t akn_lab_transport_i2c_xfer(uint8_t addr, uint32_t hz, const uint8_t *w, size_t wn,
                                         uint8_t *r, size_t rn, uint32_t timeout_ms)
{
    if (!akn_lab_i2c_args_ok(addr, wn, rn, hz, timeout_ms) || (wn > 0u && w == NULL) ||
        (rn > 0u && r == NULL)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!akn_lab_i2c_allowed(akn_board_pins(), (akn_module_caps() & AKN_CAP_NFC) != 0u,
                               addr, wn, rn)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    return fake_lab_i2c_xfer(addr, w, wn, r, rn);
}
