/*
 * crypto_rng_esp.c — ESP32-S3 platform RNG port for the Crypto app.
 */
#include "crypto_rng.h"
#include "esp_random.h"

akn_err_t crypto_rng_fill(uint8_t *out, size_t len)
{
    if (out == NULL && len > 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (len > 0u) {
        esp_fill_random(out, len);
    }
    return AKN_OK;
}
