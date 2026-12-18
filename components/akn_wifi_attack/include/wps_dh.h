/*
 * wps_dh.h — pure Diffie-Hellman group 5 (1536-bit MODP, RFC 3526 §2,
 * g = 2) for WPS (TASKS.md AKN-0028, ADR-0081). No ESP-IDF header, no heap:
 * a fixed-width 48-limb (32-bit limb) Montgomery modular exponentiation.
 *
 * Public keys and the shared secret are 192-octet big-endian values
 * (zero-padded on the left), matching the WSC Public Key attribute layout.
 * Private exponents are random 192-octet scalars in [2, p-2] whose bit
 * length is at least 1024 (RFC 3526 §1 requires an exponent with more entropy
 * than twice the system strength and rejects short exponents).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define WPS_DH_PUBKEY_LEN      192u
#define WPS_DH_PRIV_LEN        192u
#define WPS_DH_MIN_PRIV_BITS   1024u

/* RNG callback: fills out[0..len) with random octets, returns false on failure. */
typedef bool (*wps_rng_fn)(void *ctx, uint8_t *out, size_t len);

/*
 * Compute out = g^priv mod p (g = 2) into 192 big-endian octets.
 * Returns AKN_ERR_INVALID_ARG for NULL or a private scalar outside [2, p-2].
 */
akn_err_t wps_dh_public_key(const uint8_t priv[WPS_DH_PRIV_LEN],
                            uint8_t pub[WPS_DH_PUBKEY_LEN]);

/*
 * Compute shared = peer_pub^priv mod p. Rejects a peer public key outside
 * [2, p-2] (0, 1, p-1, p or larger) and an invalid private scalar.
 */
akn_err_t wps_dh_compute_shared(const uint8_t priv[WPS_DH_PRIV_LEN],
                                const uint8_t peer_pub[WPS_DH_PUBKEY_LEN],
                                uint8_t shared[WPS_DH_PUBKEY_LEN]);

/*
 * True when a 192-octet big-endian public key is in [2, p-2].
 */
bool wps_dh_public_key_valid(const uint8_t pub[WPS_DH_PUBKEY_LEN]);

/*
 * Generate a private/public pair from the RNG callback: x is 192 random
 * octets rejected and retried while outside [2, p-2] or shorter than 1024
 * bits (32 attempts). AKN_ERR_INVALID_ARG for NULL pointers,
 * AKN_ERR_IO when the RNG fails or no usable scalar is produced.
 */
akn_err_t wps_dh_generate_keypair(wps_rng_fn rng, void *ctx,
                                  uint8_t priv[WPS_DH_PRIV_LEN],
                                  uint8_t pub[WPS_DH_PUBKEY_LEN]);
