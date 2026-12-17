/*
 * crypto_rng.h — platform random bytes for the Crypto app (TASKS.md
 * AKN-0018 AC 3). Implemented on the target with esp_fill_random
 * (crypto_rng_esp.c) and on the host UI port with a deterministic fake
 * (test/host/port/ui_port_crypto.c).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

akn_err_t crypto_rng_fill(uint8_t *out, size_t len);
