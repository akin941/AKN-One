/*
 * fw_sha256.h — SHA-256 (FIPS 180-4), streaming, pure C (TASKS.md STARK-1502, ADR-0040 §3).
 *
 * The update core hashes the staged image itself so the same verifier runs on the target and in
 * host tests with no crypto library behind it. One image is hashed once, before any OTA byte is
 * written, so a portable implementation is fast enough.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define FW_SHA256_LEN 32u

typedef struct {
    uint32_t h[8];
    uint64_t bits;     /* message length so far, in bits */
    uint8_t block[64]; /* the partial block */
    size_t fill;       /* bytes held in block */
} fw_sha256_t;

void fw_sha256_init(fw_sha256_t *s);
void fw_sha256_update(fw_sha256_t *s, const uint8_t *data, size_t len);
void fw_sha256_final(fw_sha256_t *s, uint8_t out[FW_SHA256_LEN]);
