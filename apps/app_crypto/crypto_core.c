/*
 * crypto_core.c — SHA-256 / SHA-512 (FIPS 180-4), MD5 (RFC 1321, legacy),
 * Base64 (RFC 4648), HEX and printable-ASCII helpers. Pure C11.
 */
#include "crypto_core.h"
#include <string.h>

static uint32_t rotr32(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32u - n));
}

static uint32_t rotl32(uint32_t x, unsigned n)
{
    return (x << n) | (x >> (32u - n));
}

static uint64_t rotr64(uint64_t x, unsigned n)
{
    return (x >> n) | (x << (64u - n));
}

static uint32_t load_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) |
           (uint32_t)p[3];
}

static uint64_t load_be64(const uint8_t *p)
{
    return ((uint64_t)load_be32(p) << 32) | (uint64_t)load_be32(p + 4);
}

static uint32_t load_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void store_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void store_be64(uint8_t *p, uint64_t v)
{
    store_be32(p, (uint32_t)(v >> 32));
    store_be32(p + 4, (uint32_t)v);
}

static void store_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* ---- SHA-256 ----------------------------------------------------------------------------- */

static const uint32_t k256[64] = {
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

static void sha256_block(uint32_t h[8], const uint8_t block[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = load_be32(block + i * 4);
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = hh + s1 + ch + k256[i] + w[i];
        uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        hh = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;
}

void crypto_sha256(const uint8_t *data, size_t len, uint8_t out[CRYPTO_SHA256_LEN])
{
    uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                     0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    size_t i = 0;
    while (i + 64u <= len) {
        sha256_block(h, data + i);
        i += 64u;
    }
    uint8_t tail[128];
    size_t rem = len - i;
    if (rem > 0u) {
        memcpy(tail, data + i, rem);
    }
    tail[rem] = 0x80u;
    size_t total = rem + 1u + 8u <= 64u ? 64u : 128u;
    memset(tail + rem + 1u, 0, total - rem - 1u);
    uint64_t bits = (uint64_t)len * 8u;
    store_be64(tail + total - 8u, bits);
    sha256_block(h, tail);
    if (total == 128u) {
        sha256_block(h, tail + 64);
    }
    for (int j = 0; j < 8; j++) {
        store_be32(out + j * 4, h[j]);
    }
}

/* ---- SHA-512 ----------------------------------------------------------------------------- */

static const uint64_t k512[80] = {
    0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull,
    0x3956c25bf348b538ull, 0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull,
    0xd807aa98a3030242ull, 0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
    0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull, 0xc19bf174cf692694ull,
    0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
    0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
    0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull,
    0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull, 0x06ca6351e003826full, 0x142929670a0e6e70ull,
    0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
    0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
    0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull,
    0xd192e819d6ef5218ull, 0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
    0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull,
    0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull,
    0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
    0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull,
    0xca273eceea26619cull, 0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull,
    0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
    0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull, 0x431d67c49c100d4cull,
    0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull,
};

static void sha512_block(uint64_t h[8], const uint8_t block[128])
{
    uint64_t w[80];
    for (int i = 0; i < 16; i++) {
        w[i] = load_be64(block + i * 8);
    }
    for (int i = 16; i < 80; i++) {
        uint64_t s0 = rotr64(w[i - 15], 1) ^ rotr64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        uint64_t s1 = rotr64(w[i - 2], 19) ^ rotr64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint64_t a = h[0], b = h[1], c = h[2], d = h[3];
    uint64_t e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 80; i++) {
        uint64_t s1 = rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41);
        uint64_t ch = (e & f) ^ (~e & g);
        uint64_t t1 = hh + s1 + ch + k512[i] + w[i];
        uint64_t s0 = rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39);
        uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint64_t t2 = s0 + maj;
        hh = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;
}

void crypto_sha512(const uint8_t *data, size_t len, uint8_t out[CRYPTO_SHA512_LEN])
{
    uint64_t h[8] = {0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull,
                     0xa54ff53a5f1d36f1ull, 0x510e527fade682d1ull, 0x9b05688c2b3e6c1full,
                     0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull};
    size_t i = 0;
    while (i + 128u <= len) {
        sha512_block(h, data + i);
        i += 128u;
    }
    uint8_t tail[256];
    size_t rem = len - i;
    if (rem > 0u) {
        memcpy(tail, data + i, rem);
    }
    tail[rem] = 0x80u;
    size_t total = rem + 1u + 16u <= 128u ? 128u : 256u;
    memset(tail + rem + 1u, 0, total - rem - 1u);
    uint64_t bits_lo = (uint64_t)len * 8u;
    uint64_t bits_hi = (uint64_t)len >> 61;
    store_be64(tail + total - 16u, bits_hi);
    store_be64(tail + total - 8u, bits_lo);
    sha512_block(h, tail);
    if (total == 256u) {
        sha512_block(h, tail + 128);
    }
    for (int j = 0; j < 8; j++) {
        store_be64(out + j * 8, h[j]);
    }
}

/* ---- MD5 (legacy) ------------------------------------------------------------------------ */

static const uint32_t k_md5[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au,
    0xa8304613u, 0xfd469501u, 0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
    0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u, 0xf61e2562u, 0xc040b340u,
    0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u,
    0x676f02d9u, 0x8d2a4c8au, 0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
    0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u, 0x289b7ec6u, 0xeaa127fau,
    0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u,
    0xffeff47du, 0x85845dd1u, 0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
    0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
};

static const uint8_t s_md5[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
};

static void md5_block(uint32_t h[4], const uint8_t block[64])
{
    uint32_t w[16];
    for (int i = 0; i < 16; i++) {
        w[i] = load_le32(block + i * 4);
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 64; i++) {
        uint32_t f;
        int g;
        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) % 16;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) % 16;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) % 16;
        }
        uint32_t tmp = d;
        d = c;
        c = b;
        b = b + rotl32(a + f + k_md5[i] + w[g], s_md5[i]);
        a = tmp;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
}

void crypto_md5(const uint8_t *data, size_t len, uint8_t out[CRYPTO_MD5_LEN])
{
    uint32_t h[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    size_t i = 0;
    while (i + 64u <= len) {
        md5_block(h, data + i);
        i += 64u;
    }
    uint8_t tail[128];
    size_t rem = len - i;
    if (rem > 0u) {
        memcpy(tail, data + i, rem);
    }
    tail[rem] = 0x80u;
    size_t total = rem + 1u + 8u <= 64u ? 64u : 128u;
    memset(tail + rem + 1u, 0, total - rem - 1u);
    uint64_t bits = (uint64_t)len * 8u;
    store_le32(tail + total - 8u, (uint32_t)bits);
    store_le32(tail + total - 4u, (uint32_t)(bits >> 32));
    md5_block(h, tail);
    if (total == 128u) {
        md5_block(h, tail + 64);
    }
    for (int j = 0; j < 4; j++) {
        store_le32(out + j * 4, h[j]);
    }
}

/* ---- HEX / Base64 / ASCII ---------------------------------------------------------------- */

static char hex_char(unsigned v, bool upper)
{
    static const char k_lower[] = "0123456789abcdef";
    static const char k_upper[] = "0123456789ABCDEF";
    return upper ? k_upper[v & 0xFu] : k_lower[v & 0xFu];
}

static int hex_copy(const uint8_t *data, size_t len, char *out, size_t cap, bool upper)
{
    if (out == NULL || (data == NULL && len > 0u) || cap < len * 2u + 1u) {
        return -1;
    }
    for (size_t i = 0; i < len; i++) {
        out[i * 2u] = hex_char(data[i] >> 4, upper);
        out[i * 2u + 1u] = hex_char(data[i], upper);
    }
    out[len * 2u] = '\0';
    return (int)(len * 2u);
}

int crypto_digest_hex(const uint8_t *digest, size_t len, char *out, size_t cap)
{
    return hex_copy(digest, len, out, cap, false);
}

int crypto_hex_encode(const uint8_t *data, size_t len, char *out, size_t cap)
{
    return hex_copy(data, len, out, cap, true);
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return (int)(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return (int)(c - 'a' + 10);
    }
    if (c >= 'A' && c <= 'F') {
        return (int)(c - 'A' + 10);
    }
    return -1;
}

int crypto_hex_decode(const char *hex, uint8_t *out, size_t cap, size_t *out_len)
{
    if (hex == NULL || out == NULL || out_len == NULL) {
        return -1;
    }
    size_t n = strlen(hex);
    if (n % 2u != 0u || n / 2u > cap) {
        return -1;
    }
    for (size_t i = 0; i < n; i += 2u) {
        int hi = hex_value(hex[i]);
        int lo = hex_value(hex[i + 1u]);
        if (hi < 0 || lo < 0) {
            return -1;
        }
        out[i / 2u] = (uint8_t)((hi << 4) | lo);
    }
    *out_len = n / 2u;
    return 0;
}

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_value(char c)
{
    const char *p = strchr(kB64, c);
    return p != NULL ? (int)(p - kB64) : -1;
}

int crypto_base64_encode(const uint8_t *data, size_t len, char *out, size_t cap)
{
    if (out == NULL || (data == NULL && len > 0u)) {
        return -1;
    }
    size_t need = ((len + 2u) / 3u) * 4u + 1u;
    if (cap < need) {
        return -1;
    }
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3u) {
        uint32_t v = (uint32_t)data[i] << 16;
        size_t rem = len - i;
        if (rem > 1u) {
            v |= (uint32_t)data[i + 1u] << 8;
        }
        if (rem > 2u) {
            v |= (uint32_t)data[i + 2u];
        }
        out[o++] = kB64[(v >> 18) & 0x3Fu];
        out[o++] = kB64[(v >> 12) & 0x3Fu];
        out[o++] = rem > 1u ? kB64[(v >> 6) & 0x3Fu] : '=';
        out[o++] = rem > 2u ? kB64[v & 0x3Fu] : '=';
    }
    out[o] = '\0';
    return (int)o;
}

int crypto_base64_decode(const char *in, uint8_t *out, size_t cap, size_t *out_len)
{
    if (in == NULL || out == NULL || out_len == NULL) {
        return -1;
    }
    size_t expanded = 0;
    char group[4];
    size_t g = 0;
    bool ended = false;
    for (const char *p = in; *p != '\0'; p++) {
        char c = *p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            continue;
        }
        if (ended) {
            return -1; /* non-whitespace after a padded final group */
        }
        group[g++] = c;
        if (g < 4u) {
            continue;
        }
        int pad = 0;
        if (group[3] == '=') {
            pad = 1;
            if (group[2] == '=') {
                pad = 2;
            }
        }
        if (group[0] == '=' || group[1] == '=' || (pad == 1 && group[2] == '=')) {
            return -1;
        }
        unsigned v[4] = {0u, 0u, 0u, 0u};
        for (int i = 0; i < 4; i++) {
            if (i < 4 - pad) {
                int d = b64_value(group[i]);
                if (d < 0) {
                    return -1;
                }
                v[i] = (unsigned)d;
            } else if (group[i] != '=') {
                return -1;
            }
        }
        if (pad == 1 && (v[2] & 0x3u) != 0u) {
            return -1;
        }
        if (pad == 2 && (v[1] & 0xFu) != 0u) {
            return -1;
        }
        unsigned triple = (v[0] << 18) | (v[1] << 12) | (v[2] << 6) | v[3];
        size_t bytes = 3u - (size_t)pad;
        if (expanded + bytes > cap) {
            return -1;
        }
        out[expanded++] = (uint8_t)((triple >> 16) & 0xFFu);
        if (pad < 2) {
            out[expanded++] = (uint8_t)((triple >> 8) & 0xFFu);
        }
        if (pad == 0) {
            out[expanded++] = (uint8_t)(triple & 0xFFu);
        }
        g = 0u;
        if (pad > 0) {
            ended = true;
        }
    }
    if (g != 0u) {
        return -1;
    }
    *out_len = expanded;
    return 0;
}

int crypto_bytes_to_ascii(const uint8_t *data, size_t len, char *out, size_t cap)
{
    if (out == NULL || (data == NULL && len > 0u) || cap < len + 1u) {
        return -1;
    }
    for (size_t i = 0; i < len; i++) {
        out[i] = data[i] >= 0x20u && data[i] <= 0x7Eu ? (char)data[i] : '.';
    }
    out[len] = '\0';
    return (int)len;
}
