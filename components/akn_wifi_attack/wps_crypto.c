/*
 * wps_crypto.c — pure self-contained WPS crypto primitives (wps_crypto.h,
 * TASKS.md AKN-0028, ADR-0081). Clean implementations of FIPS 180-4 SHA-256,
 * RFC 2104 HMAC-SHA256, FIPS 197 AES-128 (CBC) and the WSC KDF/key layout.
 * No ESP-IDF headers, no dynamic allocation, no logging.
 */
#include "wps_crypto.h"

#include <string.h>

/* --- byte-order helpers -------------------------------------------------- */

static uint32_t load_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) |
           (uint32_t)p[3];
}

static void store_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t rotr32(uint32_t v, unsigned n)
{
    return (v >> n) | (v << (32u - n));
}

/* --- SHA-256 (FIPS 180-4) ------------------------------------------------ */

static const uint32_t k_sha256[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
    0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
    0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
    0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

typedef struct {
    uint32_t h[8];
    uint64_t total;
    uint8_t block[64];
    size_t used;
} sha256_ctx_t;

static void sha256_transform(sha256_ctx_t *c, const uint8_t block[64])
{
    uint32_t w[64];
    for (size_t i = 0u; i < 16u; i++) {
        w[i] = load_be32(&block[i * 4u]);
    }
    for (size_t i = 16u; i < 64u; i++) {
        uint32_t s0 = rotr32(w[i - 15u], 7u) ^ rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3);
        uint32_t s1 = rotr32(w[i - 2u], 17u) ^ rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10);
        w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
    }
    uint32_t a = c->h[0];
    uint32_t b = c->h[1];
    uint32_t cc = c->h[2];
    uint32_t d = c->h[3];
    uint32_t e = c->h[4];
    uint32_t f = c->h[5];
    uint32_t g = c->h[6];
    uint32_t h = c->h[7];
    for (size_t i = 0u; i < 64u; i++) {
        uint32_t s1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + s1 + ch + k_sha256[i] + w[i];
        uint32_t s0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
        uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = s0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = cc;
        cc = b;
        b = a;
        a = t1 + t2;
    }
    c->h[0] += a;
    c->h[1] += b;
    c->h[2] += cc;
    c->h[3] += d;
    c->h[4] += e;
    c->h[5] += f;
    c->h[6] += g;
    c->h[7] += h;
}

static void sha256_init(sha256_ctx_t *c)
{
    static const uint32_t iv[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                   0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    memcpy(c->h, iv, sizeof iv);
    c->total = 0u;
    c->used = 0u;
}

static void sha256_update(sha256_ctx_t *c, const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0u) {
        return;
    }
    c->total += (uint64_t)len;
    while (len > 0u) {
        size_t take = 64u - c->used;
        if (take > len) {
            take = len;
        }
        memcpy(&c->block[c->used], data, take);
        c->used += take;
        data += take;
        len -= take;
        if (c->used == 64u) {
            sha256_transform(c, c->block);
            c->used = 0u;
        }
    }
}

static void sha256_final(sha256_ctx_t *c, uint8_t out[WPS_SHA256_LEN])
{
    uint64_t bits = c->total * 8u;
    uint8_t pad[72];
    memset(pad, 0, sizeof pad);
    pad[0] = 0x80u;
    size_t pad_len = (c->used < 56u) ? (56u - c->used) : (120u - c->used);
    sha256_update(c, pad, pad_len);
    uint8_t len_be[8];
    for (size_t i = 0u; i < 8u; i++) {
        len_be[i] = (uint8_t)(bits >> (56u - 8u * i));
    }
    sha256_update(c, len_be, 8u);
    for (size_t i = 0u; i < 8u; i++) {
        store_be32(&out[i * 4u], c->h[i]);
    }
}

void wps_sha256(const uint8_t *data, size_t len, uint8_t out[WPS_SHA256_LEN])
{
    if (out == NULL) {
        return;
    }
    sha256_ctx_t c;
    sha256_init(&c);
    sha256_update(&c, data, len);
    sha256_final(&c, out);
}

/* --- HMAC-SHA256 (RFC 2104) ---------------------------------------------- */

void wps_hmac_sha256_vector(const uint8_t *key, size_t key_len,
                            const uint8_t *const parts[], const size_t lens[], size_t nparts,
                            uint8_t out[WPS_HMAC_LEN])
{
    if (out == NULL) {
        return;
    }
    uint8_t kblock[64];
    memset(kblock, 0, sizeof kblock);
    if (key != NULL) {
        if (key_len > 64u) {
            wps_sha256(key, key_len, kblock);
        } else {
            memcpy(kblock, key, key_len);
        }
    }
    uint8_t ipad[64];
    uint8_t opad[64];
    for (size_t i = 0u; i < 64u; i++) {
        ipad[i] = (uint8_t)(kblock[i] ^ 0x36u);
        opad[i] = (uint8_t)(kblock[i] ^ 0x5cu);
    }
    sha256_ctx_t inner;
    sha256_init(&inner);
    sha256_update(&inner, ipad, sizeof ipad);
    if (parts != NULL && lens != NULL) {
        for (size_t i = 0u; i < nparts; i++) {
            if (parts[i] != NULL && lens[i] > 0u) {
                sha256_update(&inner, parts[i], lens[i]);
            }
        }
    }
    uint8_t inner_hash[WPS_SHA256_LEN];
    sha256_final(&inner, inner_hash);
    sha256_ctx_t outer;
    sha256_init(&outer);
    sha256_update(&outer, opad, sizeof opad);
    sha256_update(&outer, inner_hash, sizeof inner_hash);
    sha256_final(&outer, out);
}

void wps_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *data, size_t len,
                     uint8_t out[WPS_HMAC_LEN])
{
    const uint8_t *parts[1] = {data};
    size_t lens[1] = {len};
    wps_hmac_sha256_vector(key, key_len, parts, lens, 1u, out);
}

/* --- AES-128 (FIPS 197) -------------------------------------------------- */

static const uint8_t k_sbox[256] = {
    0x63u, 0x7cu, 0x77u, 0x7bu, 0xf2u, 0x6bu, 0x6fu, 0xc5u, 0x30u, 0x01u, 0x67u, 0x2bu, 0xfeu,
    0xd7u, 0xabu, 0x76u, 0xcau, 0x82u, 0xc9u, 0x7du, 0xfau, 0x59u, 0x47u, 0xf0u, 0xadu, 0xd4u,
    0xa2u, 0xafu, 0x9cu, 0xa4u, 0x72u, 0xc0u, 0xb7u, 0xfdu, 0x93u, 0x26u, 0x36u, 0x3fu, 0xf7u,
    0xccu, 0x34u, 0xa5u, 0xe5u, 0xf1u, 0x71u, 0xd8u, 0x31u, 0x15u, 0x04u, 0xc7u, 0x23u, 0xc3u,
    0x18u, 0x96u, 0x05u, 0x9au, 0x07u, 0x12u, 0x80u, 0xe2u, 0xebu, 0x27u, 0xb2u, 0x75u, 0x09u,
    0x83u, 0x2cu, 0x1au, 0x1bu, 0x6eu, 0x5au, 0xa0u, 0x52u, 0x3bu, 0xd6u, 0xb3u, 0x29u, 0xe3u,
    0x2fu, 0x84u, 0x53u, 0xd1u, 0x00u, 0xedu, 0x20u, 0xfcu, 0xb1u, 0x5bu, 0x6au, 0xcbu, 0xbeu,
    0x39u, 0x4au, 0x4cu, 0x58u, 0xcfu, 0xd0u, 0xefu, 0xaau, 0xfbu, 0x43u, 0x4du, 0x33u, 0x85u,
    0x45u, 0xf9u, 0x02u, 0x7fu, 0x50u, 0x3cu, 0x9fu, 0xa8u, 0x51u, 0xa3u, 0x40u, 0x8fu, 0x92u,
    0x9du, 0x38u, 0xf5u, 0xbcu, 0xb6u, 0xdau, 0x21u, 0x10u, 0xffu, 0xf3u, 0xd2u, 0xcdu, 0x0cu,
    0x13u, 0xecu, 0x5fu, 0x97u, 0x44u, 0x17u, 0xc4u, 0xa7u, 0x7eu, 0x3du, 0x64u, 0x5du, 0x19u,
    0x73u, 0x60u, 0x81u, 0x4fu, 0xdcu, 0x22u, 0x2au, 0x90u, 0x88u, 0x46u, 0xeeu, 0xb8u, 0x14u,
    0xdeu, 0x5eu, 0x0bu, 0xdbu, 0xe0u, 0x32u, 0x3au, 0x0au, 0x49u, 0x06u, 0x24u, 0x5cu, 0xc2u,
    0xd3u, 0xacu, 0x62u, 0x91u, 0x95u, 0xe4u, 0x79u, 0xe7u, 0xc8u, 0x37u, 0x6du, 0x8du, 0xd5u,
    0x4eu, 0xa9u, 0x6cu, 0x56u, 0xf4u, 0xeau, 0x65u, 0x7au, 0xaeu, 0x08u, 0xbau, 0x78u, 0x25u,
    0x2eu, 0x1cu, 0xa6u, 0xb4u, 0xc6u, 0xe8u, 0xddu, 0x74u, 0x1fu, 0x4bu, 0xbdu, 0x8bu, 0x8au,
    0x70u, 0x3eu, 0xb5u, 0x66u, 0x48u, 0x03u, 0xf6u, 0x0eu, 0x61u, 0x35u, 0x57u, 0xb9u, 0x86u,
    0xc1u, 0x1du, 0x9eu, 0xe1u, 0xf8u, 0x98u, 0x11u, 0x69u, 0xd9u, 0x8eu, 0x94u, 0x9bu, 0x1eu,
    0x87u, 0xe9u, 0xceu, 0x55u, 0x28u, 0xdfu, 0x8cu, 0xa1u, 0x89u, 0x0du, 0xbfu, 0xe6u, 0x42u,
    0x68u, 0x41u, 0x99u, 0x2du, 0x0fu, 0xb0u, 0x54u, 0xbbu, 0x16u,
};

static const uint8_t k_inv_sbox[256] = {
    0x52u, 0x09u, 0x6au, 0xd5u, 0x30u, 0x36u, 0xa5u, 0x38u, 0xbfu, 0x40u, 0xa3u, 0x9eu, 0x81u,
    0xf3u, 0xd7u, 0xfbu, 0x7cu, 0xe3u, 0x39u, 0x82u, 0x9bu, 0x2fu, 0xffu, 0x87u, 0x34u, 0x8eu,
    0x43u, 0x44u, 0xc4u, 0xdeu, 0xe9u, 0xcbu, 0x54u, 0x7bu, 0x94u, 0x32u, 0xa6u, 0xc2u, 0x23u,
    0x3du, 0xeeu, 0x4cu, 0x95u, 0x0bu, 0x42u, 0xfau, 0xc3u, 0x4eu, 0x08u, 0x2eu, 0xa1u, 0x66u,
    0x28u, 0xd9u, 0x24u, 0xb2u, 0x76u, 0x5bu, 0xa2u, 0x49u, 0x6du, 0x8bu, 0xd1u, 0x25u, 0x72u,
    0xf8u, 0xf6u, 0x64u, 0x86u, 0x68u, 0x98u, 0x16u, 0xd4u, 0xa4u, 0x5cu, 0xccu, 0x5du, 0x65u,
    0xb6u, 0x92u, 0x6cu, 0x70u, 0x48u, 0x50u, 0xfdu, 0xedu, 0xb9u, 0xdau, 0x5eu, 0x15u, 0x46u,
    0x57u, 0xa7u, 0x8du, 0x9du, 0x84u, 0x90u, 0xd8u, 0xabu, 0x00u, 0x8cu, 0xbcu, 0xd3u, 0x0au,
    0xf7u, 0xe4u, 0x58u, 0x05u, 0xb8u, 0xb3u, 0x45u, 0x06u, 0xd0u, 0x2cu, 0x1eu, 0x8fu, 0xcau,
    0x3fu, 0x0fu, 0x02u, 0xc1u, 0xafu, 0xbdu, 0x03u, 0x01u, 0x13u, 0x8au, 0x6bu, 0x3au, 0x91u,
    0x11u, 0x41u, 0x4fu, 0x67u, 0xdcu, 0xeau, 0x97u, 0xf2u, 0xcfu, 0xceu, 0xf0u, 0xb4u, 0xe6u,
    0x73u, 0x96u, 0xacu, 0x74u, 0x22u, 0xe7u, 0xadu, 0x35u, 0x85u, 0xe2u, 0xf9u, 0x37u, 0xe8u,
    0x1cu, 0x75u, 0xdfu, 0x6eu, 0x47u, 0xf1u, 0x1au, 0x71u, 0x1du, 0x29u, 0xc5u, 0x89u, 0x6fu,
    0xb7u, 0x62u, 0x0eu, 0xaau, 0x18u, 0xbeu, 0x1bu, 0xfcu, 0x56u, 0x3eu, 0x4bu, 0xc6u, 0xd2u,
    0x79u, 0x20u, 0x9au, 0xdbu, 0xc0u, 0xfeu, 0x78u, 0xcdu, 0x5au, 0xf4u, 0x1fu, 0xddu, 0xa8u,
    0x33u, 0x88u, 0x07u, 0xc7u, 0x31u, 0xb1u, 0x12u, 0x10u, 0x59u, 0x27u, 0x80u, 0xecu, 0x5fu,
    0x60u, 0x51u, 0x7fu, 0xa9u, 0x19u, 0xb5u, 0x4au, 0x0du, 0x2du, 0xe5u, 0x7au, 0x9fu, 0x93u,
    0xc9u, 0x9cu, 0xefu, 0xa0u, 0xe0u, 0x3bu, 0x4du, 0xaeu, 0x2au, 0xf5u, 0xb0u, 0xc8u, 0xebu,
    0xbbu, 0x3cu, 0x83u, 0x53u, 0x99u, 0x61u, 0x17u, 0x2bu, 0x04u, 0x7eu, 0xbau, 0x77u, 0xd6u,
    0x26u, 0xe1u, 0x69u, 0x14u, 0x63u, 0x55u, 0x21u, 0x0cu, 0x7du,
};

static const uint8_t k_rcon[10] = {0x01u, 0x02u, 0x04u, 0x08u, 0x10u,
                                   0x20u, 0x40u, 0x80u, 0x1bu, 0x36u};

static void aes_expand_key(const uint8_t key[16], uint8_t rk[176])
{
    memcpy(rk, key, 16u);
    for (size_t i = 4u; i < 44u; i++) {
        uint8_t t[4];
        memcpy(t, &rk[(i - 1u) * 4u], 4u);
        if (i % 4u == 0u) {
            uint8_t tmp = t[0];
            t[0] = (uint8_t)(k_sbox[t[1]] ^ k_rcon[i / 4u - 1u]);
            t[1] = k_sbox[t[2]];
            t[2] = k_sbox[t[3]];
            t[3] = k_sbox[tmp];
        }
        for (size_t j = 0u; j < 4u; j++) {
            rk[i * 4u + j] = (uint8_t)(rk[(i - 4u) * 4u + j] ^ t[j]);
        }
    }
}

static uint8_t xtime(uint8_t x)
{
    return (uint8_t)(((unsigned)x << 1) ^ ((x & 0x80u) ? 0x1bu : 0x00u));
}

static uint8_t gf_mul(uint8_t a, uint8_t b)
{
    uint8_t r = 0u;
    for (unsigned i = 0u; i < 8u; i++) {
        if ((b & 1u) != 0u) {
            r ^= a;
        }
        a = xtime(a);
        b >>= 1;
    }
    return r;
}

static void aes_add_round_key(uint8_t s[16], const uint8_t *rk)
{
    for (size_t i = 0u; i < 16u; i++) {
        s[i] ^= rk[i];
    }
}

static void aes_sub_bytes(uint8_t s[16], const uint8_t box[256])
{
    for (size_t i = 0u; i < 16u; i++) {
        s[i] = box[s[i]];
    }
}

static void aes_shift_rows(uint8_t s[16])
{
    uint8_t t[16];
    /* row r shifted left by r (state is column-major: index = 4*col + row). */
    for (size_t c = 0u; c < 4u; c++) {
        for (size_t r = 0u; r < 4u; r++) {
            t[c * 4u + r] = s[((c + r) % 4u) * 4u + r];
        }
    }
    memcpy(s, t, 16u);
}

static void aes_inv_shift_rows(uint8_t s[16])
{
    uint8_t t[16];
    for (size_t c = 0u; c < 4u; c++) {
        for (size_t r = 0u; r < 4u; r++) {
            t[c * 4u + r] = s[((c + 4u - r) % 4u) * 4u + r];
        }
    }
    memcpy(s, t, 16u);
}

static void aes_mix_columns(uint8_t s[16])
{
    for (size_t c = 0u; c < 4u; c++) {
        uint8_t *p = &s[c * 4u];
        uint8_t a0 = p[0];
        uint8_t a1 = p[1];
        uint8_t a2 = p[2];
        uint8_t a3 = p[3];
        p[0] = (uint8_t)(xtime(a0) ^ (xtime(a1) ^ a1) ^ a2 ^ a3);
        p[1] = (uint8_t)(a0 ^ xtime(a1) ^ (xtime(a2) ^ a2) ^ a3);
        p[2] = (uint8_t)(a0 ^ a1 ^ xtime(a2) ^ (xtime(a3) ^ a3));
        p[3] = (uint8_t)((xtime(a0) ^ a0) ^ a1 ^ a2 ^ xtime(a3));
    }
}

static void aes_inv_mix_columns(uint8_t s[16])
{
    for (size_t c = 0u; c < 4u; c++) {
        uint8_t *p = &s[c * 4u];
        uint8_t a0 = p[0];
        uint8_t a1 = p[1];
        uint8_t a2 = p[2];
        uint8_t a3 = p[3];
        p[0] = (uint8_t)(gf_mul(a0, 0x0eu) ^ gf_mul(a1, 0x0bu) ^ gf_mul(a2, 0x0du) ^
                         gf_mul(a3, 0x09u));
        p[1] = (uint8_t)(gf_mul(a0, 0x09u) ^ gf_mul(a1, 0x0eu) ^ gf_mul(a2, 0x0bu) ^
                         gf_mul(a3, 0x0du));
        p[2] = (uint8_t)(gf_mul(a0, 0x0du) ^ gf_mul(a1, 0x09u) ^ gf_mul(a2, 0x0eu) ^
                         gf_mul(a3, 0x0bu));
        p[3] = (uint8_t)(gf_mul(a0, 0x0bu) ^ gf_mul(a1, 0x0du) ^ gf_mul(a2, 0x09u) ^
                         gf_mul(a3, 0x0eu));
    }
}

void wps_aes128_encrypt_block(const uint8_t key[WPS_AES_KEY_LEN],
                              const uint8_t in[WPS_AES_BLOCK_LEN],
                              uint8_t out[WPS_AES_BLOCK_LEN])
{
    if (key == NULL || in == NULL || out == NULL) {
        return;
    }
    uint8_t rk[176];
    aes_expand_key(key, rk);
    uint8_t s[16];
    memcpy(s, in, 16u);
    aes_add_round_key(s, rk);
    for (size_t round = 1u; round < 10u; round++) {
        aes_sub_bytes(s, k_sbox);
        aes_shift_rows(s);
        aes_mix_columns(s);
        aes_add_round_key(s, &rk[round * 16u]);
    }
    aes_sub_bytes(s, k_sbox);
    aes_shift_rows(s);
    aes_add_round_key(s, &rk[160]);
    memcpy(out, s, 16u);
}

void wps_aes128_decrypt_block(const uint8_t key[WPS_AES_KEY_LEN],
                              const uint8_t in[WPS_AES_BLOCK_LEN],
                              uint8_t out[WPS_AES_BLOCK_LEN])
{
    if (key == NULL || in == NULL || out == NULL) {
        return;
    }
    uint8_t rk[176];
    aes_expand_key(key, rk);
    uint8_t s[16];
    memcpy(s, in, 16u);
    aes_add_round_key(s, &rk[160]);
    for (size_t round = 9u; round > 0u; round--) {
        aes_inv_shift_rows(s);
        aes_sub_bytes(s, k_inv_sbox);
        aes_add_round_key(s, &rk[round * 16u]);
        aes_inv_mix_columns(s);
    }
    aes_inv_shift_rows(s);
    aes_sub_bytes(s, k_inv_sbox);
    aes_add_round_key(s, rk);
    memcpy(out, s, 16u);
}

bool wps_aes128_cbc_encrypt(const uint8_t key[WPS_AES_KEY_LEN],
                            const uint8_t iv[WPS_AES_BLOCK_LEN], const uint8_t *in,
                            uint8_t *out, size_t len)
{
    if (key == NULL || iv == NULL || in == NULL || out == NULL || (len % 16u) != 0u) {
        return false;
    }
    uint8_t rk[176];
    aes_expand_key(key, rk);
    uint8_t prev[16];
    memcpy(prev, iv, 16u);
    for (size_t off = 0u; off < len; off += 16u) {
        uint8_t block[16];
        for (size_t i = 0u; i < 16u; i++) {
            block[i] = (uint8_t)(in[off + i] ^ prev[i]);
        }
        uint8_t s[16];
        memcpy(s, block, 16u);
        aes_add_round_key(s, rk);
        for (size_t round = 1u; round < 10u; round++) {
            aes_sub_bytes(s, k_sbox);
            aes_shift_rows(s);
            aes_mix_columns(s);
            aes_add_round_key(s, &rk[round * 16u]);
        }
        aes_sub_bytes(s, k_sbox);
        aes_shift_rows(s);
        aes_add_round_key(s, &rk[160]);
        memcpy(prev, s, 16u);
        memcpy(&out[off], s, 16u);
    }
    return true;
}

bool wps_aes128_cbc_decrypt(const uint8_t key[WPS_AES_KEY_LEN],
                            const uint8_t iv[WPS_AES_BLOCK_LEN], const uint8_t *in,
                            uint8_t *out, size_t len)
{
    if (key == NULL || iv == NULL || in == NULL || out == NULL || (len % 16u) != 0u) {
        return false;
    }
    uint8_t rk[176];
    aes_expand_key(key, rk);
    uint8_t prev[16];
    memcpy(prev, iv, 16u);
    for (size_t off = 0u; off < len; off += 16u) {
        uint8_t ct[16];
        memcpy(ct, &in[off], 16u);
        uint8_t s[16];
        memcpy(s, ct, 16u);
        aes_add_round_key(s, &rk[160]);
        for (size_t round = 9u; round > 0u; round--) {
            aes_inv_shift_rows(s);
            aes_sub_bytes(s, k_inv_sbox);
            aes_add_round_key(s, &rk[round * 16u]);
            aes_inv_mix_columns(s);
        }
        aes_inv_shift_rows(s);
        aes_sub_bytes(s, k_inv_sbox);
        aes_add_round_key(s, rk);
        for (size_t i = 0u; i < 16u; i++) {
            out[off + i] = (uint8_t)(s[i] ^ prev[i]);
        }
        memcpy(prev, ct, 16u);
    }
    return true;
}

/* --- WPS KDF and key derivation ------------------------------------------ */

bool akn_wps_kdf(const uint8_t key[WPS_SHA256_LEN], const uint8_t *label, size_t label_len,
             uint8_t *out, size_t out_len)
{
    if (key == NULL || out == NULL || out_len == 0u || (label == NULL && label_len != 0u)) {
        return false;
    }
    uint8_t key_bits[4];
    uint32_t bits = (uint32_t)(out_len * 8u);
    store_be32(key_bits, bits);
    size_t done = 0u;
    uint32_t iter = 1u;
    while (done < out_len) {
        uint8_t i_buf[4];
        store_be32(i_buf, iter);
        const uint8_t *parts[4] = {i_buf, NULL, label, key_bits};
        size_t lens[4] = {4u, 0u, label_len, 4u};
        uint8_t hash[WPS_SHA256_LEN];
        wps_hmac_sha256_vector(key, WPS_SHA256_LEN, parts, lens, 4u, hash);
        size_t take = out_len - done;
        if (take > WPS_SHA256_LEN) {
            take = WPS_SHA256_LEN;
        }
        memcpy(&out[done], hash, take);
        done += take;
        iter++;
    }
    return true;
}

bool akn_wps_derive_keys(const uint8_t dh_shared[WPS_DH_SHARED_LEN],
                     const uint8_t nonce_e[16], const uint8_t mac_e[6],
                     const uint8_t nonce_r[16], wps_session_keys_t *out)
{
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    if (dh_shared == NULL || nonce_e == NULL || mac_e == NULL || nonce_r == NULL ||
        out == NULL) {
        return false;
    }
    uint8_t dhkey[WPS_SHA256_LEN];
    wps_sha256(dh_shared, WPS_DH_SHARED_LEN, dhkey);
    const uint8_t *parts[3] = {nonce_e, mac_e, nonce_r};
    size_t lens[3] = {16u, 6u, 16u};
    uint8_t kdk[WPS_SHA256_LEN];
    wps_hmac_sha256_vector(dhkey, WPS_SHA256_LEN, parts, lens, 3u, kdk);
    uint8_t keys[WPS_KDF_OUT_LEN];
    if (!akn_wps_kdf(kdk, (const uint8_t *)WPS_KDF_LABEL, WPS_KDF_LABEL_LEN, keys,
                 sizeof keys)) {
        return false;
    }
    memcpy(out->authkey, keys, WPS_AUTHKEY_LEN);
    memcpy(out->keywrapkey, keys + WPS_AUTHKEY_LEN, WPS_KEYWRAPKEY_LEN);
    memcpy(out->emsk, keys + WPS_AUTHKEY_LEN + WPS_KEYWRAPKEY_LEN, WPS_EMSK_LEN);
    return true;
}

bool akn_wps_derive_psk(const uint8_t authkey[WPS_AUTHKEY_LEN], const uint8_t *dev_password,
                    size_t len, uint8_t psk1[WPS_PSK_LEN], uint8_t psk2[WPS_PSK_LEN])
{
    if (authkey == NULL || dev_password == NULL || len == 0u || psk1 == NULL ||
        psk2 == NULL) {
        return false;
    }
    size_t first = (len + 1u) / 2u;
    size_t second = len / 2u;
    uint8_t hash[WPS_HMAC_LEN];
    wps_hmac_sha256(authkey, WPS_AUTHKEY_LEN, dev_password, first, hash);
    memcpy(psk1, hash, WPS_PSK_LEN);
    wps_hmac_sha256(authkey, WPS_AUTHKEY_LEN, dev_password + first, second, hash);
    memcpy(psk2, hash, WPS_PSK_LEN);
    return true;
}

bool wps_hash(const uint8_t authkey[WPS_AUTHKEY_LEN],
              const uint8_t snonce[WPS_SECRET_NONCE_LEN], const uint8_t psk[WPS_PSK_LEN],
              const uint8_t *pk_e, size_t pk_e_len, const uint8_t *pk_r, size_t pk_r_len,
              uint8_t out[WPS_SHA256_LEN])
{
    if (authkey == NULL || snonce == NULL || psk == NULL || pk_e == NULL ||
        pk_r == NULL || pk_e_len == 0u || pk_r_len == 0u || out == NULL) {
        return false;
    }
    const uint8_t *parts[4] = {snonce, psk, pk_e, pk_r};
    size_t lens[4] = {WPS_SECRET_NONCE_LEN, WPS_PSK_LEN, pk_e_len, pk_r_len};
    wps_hmac_sha256_vector(authkey, WPS_AUTHKEY_LEN, parts, lens, 4u, out);
    return true;
}

void wps_authenticator(const uint8_t authkey[WPS_AUTHKEY_LEN], const uint8_t *prev,
                       size_t prev_len, const uint8_t *msg, size_t msg_len,
                       uint8_t out[WPS_AUTHENTICATOR_LEN])
{
    if (authkey == NULL || out == NULL) {
        return;
    }
    const uint8_t *parts[2] = {prev, msg};
    size_t lens[2] = {prev_len, msg_len};
    uint8_t hash[WPS_HMAC_LEN];
    wps_hmac_sha256_vector(authkey, WPS_AUTHKEY_LEN, parts, lens, 2u, hash);
    memcpy(out, hash, WPS_AUTHENTICATOR_LEN);
}

void wps_key_wrap_auth(const uint8_t keywrapkey[WPS_KEYWRAPKEY_LEN], const uint8_t *plain,
                       size_t plain_len, uint8_t out[WPS_KWA_LEN])
{
    if (keywrapkey == NULL || out == NULL) {
        return;
    }
    uint8_t hash[WPS_HMAC_LEN];
    wps_hmac_sha256(keywrapkey, WPS_KEYWRAPKEY_LEN, plain, plain_len, hash);
    memcpy(out, hash, WPS_KWA_LEN);
}

bool wps_ct_equal(const uint8_t *a, const uint8_t *b, size_t len)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    uint8_t diff = 0u;
    for (size_t i = 0u; i < len; i++) {
        diff = (uint8_t)(diff | (a[i] ^ b[i]));
    }
    return diff == 0u;
}

/* --- Encrypted Settings (AES-CBC, zero IV, WPS padding, KWA outside) ----- */

size_t wps_encrypt_settings(const uint8_t keywrapkey[WPS_KEYWRAPKEY_LEN],
                            const uint8_t *plain, size_t plain_len, uint8_t *out,
                            size_t cap)
{
    if (keywrapkey == NULL || plain == NULL || out == NULL || plain_len == 0u) {
        return 0u;
    }
    size_t pad_total = plain_len + 1u;
    size_t rem = pad_total % 16u;
    if (rem != 0u) {
        pad_total += 16u - rem;
    }
    if (pad_total == 0u || pad_total > 0xFFFFu || cap < 16u + pad_total) {
        return 0u;
    }
    uint8_t padded[2048];
    if (pad_total > sizeof padded) {
        return 0u;
    }
    memcpy(padded, plain, plain_len);
    padded[plain_len] = 0x80u;
    if (pad_total > plain_len + 1u) {
        memset(&padded[plain_len + 1u], 0, pad_total - plain_len - 1u);
    }
    static const uint8_t zero_iv[16] = {0};
    memset(out, 0, 16u);
    if (!wps_aes128_cbc_encrypt(keywrapkey, zero_iv, padded, &out[16], pad_total)) {
        return 0u;
    }
    return 16u + pad_total;
}

bool wps_decrypt_settings(const uint8_t keywrapkey[WPS_KEYWRAPKEY_LEN],
                          const uint8_t *encr, size_t encr_len, uint8_t *out, size_t cap,
                          size_t *out_len)
{
    if (out_len != NULL) {
        *out_len = 0u;
    }
    if (keywrapkey == NULL || encr == NULL || out == NULL || out_len == NULL ||
        encr_len < 32u || (encr_len % 16u) != 0u) {
        return false;
    }
    size_t clen = encr_len - 16u;
    if (clen > cap || clen > 2048u) {
        return false;
    }
    uint8_t buf[2048];
    if (!wps_aes128_cbc_decrypt(keywrapkey, encr, &encr[16], buf, clen)) {
        return false;
    }
    /* WPS padding: 0x80 followed only by zero octets. */
    bool wps_pad = false;
    size_t pos = clen;
    if (pos > 0u && buf[pos - 1u] == 0x00u) {
        size_t i = pos;
        while (i > 0u && buf[i - 1u] == 0x00u) {
            i--;
        }
        if (i > 0u && buf[i - 1u] == 0x80u) {
            pos = i - 1u;
            wps_pad = true;
        }
    } else if (pos > 0u && buf[pos - 1u] == 0x80u) {
        pos = pos - 1u;
        wps_pad = true;
    }
    if (!wps_pad) {
        /* Interoperability: accept PKCS#5-style padding (1..16 repeated). */
        uint8_t pad = buf[clen - 1u];
        if (pad == 0u || (size_t)pad > clen) {
            return false;
        }
        for (size_t i = 0u; i < (size_t)pad; i++) {
            if (buf[clen - 1u - i] != pad) {
                return false;
            }
        }
        pos = clen - (size_t)pad;
    }
    if (pos == 0u || pos > cap) {
        return false;
    }
    memcpy(out, buf, pos);
    *out_len = pos;
    return true;
}
