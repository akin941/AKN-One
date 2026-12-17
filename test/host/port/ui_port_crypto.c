/*
 * ui_port_crypto.c — host UI test port: crypto_rng_fill() returning the
 * fixed sequence 00 01 02 ... so screen assertions are deterministic.
 */
#include "crypto_rng.h"
#include "ui_port_crypto.h"

static size_t s_calls;
static unsigned s_next;

void ui_port_crypto_reset(void)
{
    s_calls = 0u;
    s_next = 0u;
}

size_t ui_port_crypto_calls(void)
{
    return s_calls;
}

akn_err_t crypto_rng_fill(uint8_t *out, size_t len)
{
    if (out == NULL && len > 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    s_calls++;
    for (size_t i = 0; i < len; i++) {
        out[i] = (uint8_t)(s_next++ & 0xFFu);
    }
    return AKN_OK;
}
