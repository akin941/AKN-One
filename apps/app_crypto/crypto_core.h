/*
 * crypto_core.h — pure cryptographic and encoding primitives for the
 * Crypto app (TASKS.md AKN-0018 AC 3): SHA-256, SHA-512, legacy MD5,
 * Base64 encode/decode, HEX encode/decode and a printable-ASCII view.
 * No ESP-IDF, no mbedTLS and no allocation; host-tested against FIPS 180-4,
 * RFC 1321 and RFC 4648 vectors.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CRYPTO_SHA256_LEN 32u
#define CRYPTO_SHA512_LEN 64u
#define CRYPTO_MD5_LEN    16u

void crypto_sha256(const uint8_t *data, size_t len, uint8_t out[CRYPTO_SHA256_LEN]);
void crypto_sha512(const uint8_t *data, size_t len, uint8_t out[CRYPTO_SHA512_LEN]);
/* Legacy: MD5 is used for compatibility only, never for security. */
void crypto_md5(const uint8_t *data, size_t len, uint8_t out[CRYPTO_MD5_LEN]);

/* Lower-case hex digest. Returns the character count (2 * len) or -1 when
 * `cap` cannot hold it plus the NUL. */
int crypto_digest_hex(const uint8_t *digest, size_t len, char *out, size_t cap);

/* Upper-case HEX encode of bytes. Returns the character count (2 * len) or
 * -1 when `cap` is too small. */
int crypto_hex_encode(const uint8_t *data, size_t len, char *out, size_t cap);

/* HEX decode (upper or lower case, even length). Returns 0, or -1 for an
 * invalid character, odd length or a too-small output buffer. */
int crypto_hex_decode(const char *hex, uint8_t *out, size_t cap, size_t *out_len);

/* Standard Base64 with padding. Returns the encoded length, or -1 when
 * `cap` is too small. */
int crypto_base64_encode(const uint8_t *data, size_t len, char *out, size_t cap);

/* Strict padded Base64 decode (whitespace ignored). Returns 0, or -1 for an
 * invalid alphabet, bad padding/length or a too-small output buffer. */
int crypto_base64_decode(const char *in, uint8_t *out, size_t cap, size_t *out_len);

/* Printable ASCII view of decoded bytes: bytes 0x20..0x7E kept, others
 * shown as '.'. Returns the length or -1 when `cap` cannot hold it + NUL. */
int crypto_bytes_to_ascii(const uint8_t *data, size_t len, char *out, size_t cap);
