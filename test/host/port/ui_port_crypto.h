/*
 * ui_port_crypto.h — host UI test port: deterministic platform RNG for the
 * Crypto app (TASKS.md AKN-0018).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

void ui_port_crypto_reset(void);
size_t ui_port_crypto_calls(void);
