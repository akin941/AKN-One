/*
 * wps_dh.c — pure Diffie-Hellman group 5 (RFC 3526 §2) for WPS (wps_dh.h,
 * TASKS.md AKN-0028, ADR-0081). Fixed-width 48 x 32-bit limb arithmetic with
 * Montgomery multiplication. No ESP-IDF headers, no heap, no logging.
 *
 * Group 5 prime (RFC 3526 §2):
 *   p = 2^1536 - 2^1472 - 1 + 2^64 * { [2^1406 pi] + 741804 }
 * stored below as 48 little-endian 32-bit limbs. Since p ≡ -1 (mod 2^32),
 * the Montgomery constant -p^-1 mod 2^32 is 1.
 */
#include "wps_dh.h"

#include <string.h>

#define DH_LIMBS 48u

static const uint32_t k_prime[DH_LIMBS] = {
    0xffffffffu, 0xffffffffu, 0xca237327u, 0xf1746c08u, 0x4abc9804u, 0x670c354eu,
    0x7096966du, 0x9ed52907u, 0x208552bbu, 0x1c62f356u, 0xdca3ad96u, 0x83655d23u,
    0xfd24cf5fu, 0x69163fa8u, 0x1c55d39au, 0x98da4836u, 0xa163bf05u, 0xc2007cb8u,
    0xece45b3du, 0x49286651u, 0x7c4b1fe6u, 0xae9f2411u, 0x5a899fa5u, 0xee386bfbu,
    0xf406b7edu, 0x0bff5cb6u, 0xa637ed6bu, 0xf44c42e9u, 0x625e7ec6u, 0xe485b576u,
    0x6d51c245u, 0x4fe1356du, 0xf25f1437u, 0x302b0a6du, 0xcd3a431bu, 0xef9519b3u,
    0x8e3404ddu, 0x514a0879u, 0x3b139b22u, 0x020bbea6u, 0x8a67cc74u, 0x29024e08u,
    0x80dc1cd1u, 0xc4c6628bu, 0x2168c234u, 0xc90fdaa2u, 0xffffffffu, 0xffffffffu,
};

/* R mod p = 2^1536 mod p and R^2 mod p = 2^3072 mod p (generated from the
 * RFC 3526 prime independently; verified by the host DH tests). */
static const uint32_t k_r_mod_p[DH_LIMBS] = {
    0x00000001u, 0x00000000u, 0x35dc8cd8u, 0x0e8b93f7u, 0xb54367fbu, 0x98f3cab1u,
    0x8f696992u, 0x612ad6f8u, 0xdf7aad44u, 0xe39d0ca9u, 0x235c5269u, 0x7c9aa2dcu,
    0x02db30a0u, 0x96e9c057u, 0xe3aa2c65u, 0x6725b7c9u, 0x5e9c40fau, 0x3dff8347u,
    0x131ba4c2u, 0xb6d799aeu, 0x83b4e019u, 0x5160dbeeu, 0xa576605au, 0x11c79404u,
    0x0bf94812u, 0xf400a349u, 0x59c81294u, 0x0bb3bd16u, 0x9da18139u, 0x1b7a4a89u,
    0x92ae3dbau, 0xb01eca92u, 0x0da0ebc8u, 0xcfd4f592u, 0x32c5bce4u, 0x106ae64cu,
    0x71cbfb22u, 0xaeb5f786u, 0xc4ec64ddu, 0xfdf44159u, 0x7598338bu, 0xd6fdb1f7u,
    0x7f23e32eu, 0x3b399d74u, 0xde973dcbu, 0x36f0255du, 0x00000000u, 0x00000000u,
};

static const uint32_t k_r2_mod_p[DH_LIMBS] = {
    0x32c695e0u, 0xf115d27du, 0x67478c73u, 0x8e0e3e21u, 0x8397f245u, 0xd0ab92e1u,
    0xbcd49d68u, 0xf466ee5fu, 0x3b01e018u, 0x8f2331b1u, 0x98b5fb62u, 0x7e8cd2acu,
    0x7a58f170u, 0xb9052bb4u, 0xdb102d39u, 0xb004a750u, 0x93ae1cebu, 0x04a541ffu,
    0x8e434130u, 0x07cd0a62u, 0x04b9f796u, 0x1c729c7eu, 0x196b7e88u, 0xb8fe6121u,
    0x0223b76bu, 0x8e1abd78u, 0xd46fec23u, 0x22c296e9u, 0xb270521bu, 0xd62a0eeau,
    0xd4053f54u, 0xdc541a4eu, 0x969b7f02u, 0xf8056564u, 0xa87c7b37u, 0x0be49647u,
    0x67984460u, 0x57b59348u, 0x9a36a51fu, 0x102630fau, 0xcc2456efu, 0xe9c3fa02u,
    0x7929a1c7u, 0xae594104u, 0x6cc1ebd2u, 0xee9c9a21u, 0x59541c01u, 0xe3b33c72u,
};

#define DH_N0INV 0x00000001u /* -p^-1 mod 2^32 */

static void load_be(const uint8_t in[WPS_DH_PUBKEY_LEN], uint32_t out[DH_LIMBS])
{
    for (size_t i = 0u; i < DH_LIMBS; i++) {
        size_t off = (DH_LIMBS - 1u - i) * 4u;
        out[i] = ((uint32_t)in[off] << 24) | ((uint32_t)in[off + 1u] << 16) |
                 ((uint32_t)in[off + 2u] << 8) | (uint32_t)in[off + 3u];
    }
}

static void store_be(const uint32_t in[DH_LIMBS], uint8_t out[WPS_DH_PUBKEY_LEN])
{
    for (size_t i = 0u; i < DH_LIMBS; i++) {
        size_t off = (DH_LIMBS - 1u - i) * 4u;
        uint32_t v = in[i];
        out[off] = (uint8_t)(v >> 24);
        out[off + 1u] = (uint8_t)(v >> 16);
        out[off + 2u] = (uint8_t)(v >> 8);
        out[off + 3u] = (uint8_t)v;
    }
}

static int limbs_cmp(const uint32_t a[DH_LIMBS], const uint32_t b[DH_LIMBS])
{
    for (size_t i = DH_LIMBS; i > 0u; i--) {
        if (a[i - 1u] > b[i - 1u]) {
            return 1;
        }
        if (a[i - 1u] < b[i - 1u]) {
            return -1;
        }
    }
    return 0;
}

static bool limbs_is_zero(const uint32_t a[DH_LIMBS])
{
    for (size_t i = 0u; i < DH_LIMBS; i++) {
        if (a[i] != 0u) {
            return false;
        }
    }
    return true;
}

static bool limbs_lt_small(const uint32_t a[DH_LIMBS], uint32_t small)
{
    if (a[0] >= small) {
        return false;
    }
    for (size_t i = 1u; i < DH_LIMBS; i++) {
        if (a[i] != 0u) {
            return false;
        }
    }
    return true;
}

/* a < p - 1 */
static bool limbs_lt_p_minus_1(const uint32_t a[DH_LIMBS])
{
    for (size_t i = DH_LIMBS; i > 0u; i--) {
        size_t idx = i - 1u;
        uint32_t lim = k_prime[idx];
        if (idx == 0u) {
            lim -= 1u; /* p is odd; p - 1 has the same upper limbs */
        }
        if (a[idx] > lim) {
            return false;
        }
        if (a[idx] < lim) {
            return true;
        }
    }
    return false; /* equal to p - 1 */
}

/* CIOS Montgomery multiplication: r = a * b * R^-1 mod p, all 48 limbs. */
static void mont_mul(const uint32_t a[DH_LIMBS], const uint32_t b[DH_LIMBS],
                     uint32_t r[DH_LIMBS])
{
    uint32_t t[DH_LIMBS + 2u];
    memset(t, 0, sizeof t);
    for (size_t i = 0u; i < DH_LIMBS; i++) {
        uint64_t carry = 0u;
        for (size_t j = 0u; j < DH_LIMBS; j++) {
            uint64_t uv = (uint64_t)t[j] + (uint64_t)a[j] * (uint64_t)b[i] + carry;
            t[j] = (uint32_t)uv;
            carry = uv >> 32;
        }
        uint64_t uv = (uint64_t)t[DH_LIMBS] + carry;
        t[DH_LIMBS] = (uint32_t)uv;
        t[DH_LIMBS + 1u] = (uint32_t)(uv >> 32);

        uint32_t m = (uint32_t)(t[0] * DH_N0INV);
        uv = (uint64_t)t[0] + (uint64_t)m * (uint64_t)k_prime[0];
        carry = uv >> 32;
        for (size_t j = 1u; j < DH_LIMBS; j++) {
            uv = (uint64_t)t[j] + (uint64_t)m * (uint64_t)k_prime[j] + carry;
            t[j - 1u] = (uint32_t)uv;
            carry = uv >> 32;
        }
        uv = (uint64_t)t[DH_LIMBS] + carry;
        t[DH_LIMBS - 1u] = (uint32_t)uv;
        t[DH_LIMBS] = (uint32_t)(t[DH_LIMBS + 1u] + (uint32_t)(uv >> 32));
        t[DH_LIMBS + 1u] = 0u;
    }
    if (t[DH_LIMBS] != 0u || limbs_cmp(t, k_prime) >= 0) {
        uint64_t borrow = 0u;
        for (size_t i = 0u; i < DH_LIMBS; i++) {
            uint64_t diff = (uint64_t)t[i] - (uint64_t)k_prime[i] - borrow;
            r[i] = (uint32_t)diff;
            borrow = (diff >> 63) & 1u;
        }
    } else {
        memcpy(r, t, sizeof(uint32_t) * DH_LIMBS);
    }
}

static void to_mont(const uint32_t a[DH_LIMBS], uint32_t r[DH_LIMBS])
{
    mont_mul(a, k_r2_mod_p, r);
}

static void from_mont(const uint32_t a[DH_LIMBS], uint32_t r[DH_LIMBS])
{
    static const uint32_t one[DH_LIMBS] = {1u};
    mont_mul(a, one, r);
}

static bool scalar_valid(const uint32_t x[DH_LIMBS])
{
    if (limbs_lt_small(x, 2u)) {
        return false;
    }
    return limbs_lt_p_minus_1(x);
}

static bool modpow(const uint32_t base[DH_LIMBS], const uint32_t exp[DH_LIMBS],
                   uint32_t out[DH_LIMBS])
{
    uint32_t base_m[DH_LIMBS];
    uint32_t result[DH_LIMBS];
    to_mont(base, base_m);
    memcpy(result, k_r_mod_p, sizeof result);
    for (size_t i = DH_LIMBS; i > 0u; i--) {
        uint32_t limb = exp[i - 1u];
        for (unsigned bit = 32u; bit > 0u; bit--) {
            mont_mul(result, result, result);
            if (((limb >> (bit - 1u)) & 1u) != 0u) {
                mont_mul(result, base_m, result);
            }
        }
    }
    from_mont(result, out);
    return true;
}

bool wps_dh_public_key_valid(const uint8_t pub[WPS_DH_PUBKEY_LEN])
{
    if (pub == NULL) {
        return false;
    }
    uint32_t v[DH_LIMBS];
    load_be(pub, v);
    return scalar_valid(v);
}

akn_err_t wps_dh_public_key(const uint8_t priv[WPS_DH_PRIV_LEN],
                            uint8_t pub[WPS_DH_PUBKEY_LEN])
{
    if (priv == NULL || pub == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t x[DH_LIMBS];
    load_be(priv, x);
    if (!scalar_valid(x)) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t base[DH_LIMBS] = {0u};
    base[0] = 2u;
    uint32_t res[DH_LIMBS];
    modpow(base, x, res);
    store_be(res, pub);
    return AKN_OK;
}

akn_err_t wps_dh_compute_shared(const uint8_t priv[WPS_DH_PRIV_LEN],
                                const uint8_t peer_pub[WPS_DH_PUBKEY_LEN],
                                uint8_t shared[WPS_DH_PUBKEY_LEN])
{
    if (priv == NULL || peer_pub == NULL || shared == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t x[DH_LIMBS];
    uint32_t peer[DH_LIMBS];
    load_be(priv, x);
    load_be(peer_pub, peer);
    if (!scalar_valid(x) || !scalar_valid(peer)) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t res[DH_LIMBS];
    modpow(peer, x, res);
    if (limbs_is_zero(res)) {
        return AKN_ERR_INVALID_ARG;
    }
    store_be(res, shared);
    return AKN_OK;
}

akn_err_t wps_dh_generate_keypair(wps_rng_fn rng, void *ctx,
                                  uint8_t priv[WPS_DH_PRIV_LEN],
                                  uint8_t pub[WPS_DH_PUBKEY_LEN])
{
    if (rng == NULL || priv == NULL || pub == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    for (size_t attempt = 0u; attempt < 32u; attempt++) {
        uint8_t candidate[WPS_DH_PRIV_LEN];
        if (!rng(ctx, candidate, sizeof candidate)) {
            return AKN_ERR_IO;
        }
        /* Require at least 1024 bits of exponent: the top 64 octets must hold
         * a nonzero bit. */
        uint8_t top_or = 0u;
        for (size_t i = 0u; i < 64u; i++) {
            top_or = (uint8_t)(top_or | candidate[i]);
        }
        if (top_or == 0u) {
            continue;
        }
        uint32_t x[DH_LIMBS];
        load_be(candidate, x);
        if (!scalar_valid(x)) {
            continue;
        }
        memcpy(priv, candidate, sizeof candidate);
        return wps_dh_public_key(priv, pub);
    }
    return AKN_ERR_IO;
}
