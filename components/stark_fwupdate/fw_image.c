/*
 * fw_image.c — the staged firmware image's verifier (TASKS.md STARK-1502). See fw_image.h.
 */
#include "fw_image.h"

#include <string.h>

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

/* Copies a NUL-terminated field of FW_STR_LEN bytes. False when it has no terminator. */
static bool take_str(char out[FW_STR_LEN + 1u], const uint8_t *field)
{
    const void *nul = memchr(field, 0, FW_STR_LEN);
    if (nul == NULL) {
        return false;
    }
    memcpy(out, field, FW_STR_LEN);
    out[FW_STR_LEN] = '\0';
    return true;
}

static fw_verdict_t check_header(fw_image_t *v)
{
    const uint8_t *h = v->buf;
    if (h[0] != FW_IMAGE_MAGIC) {
        return FW_REJ_BAD_MAGIC;
    }
    if (h[1] == 0u || h[1] > FW_IMAGE_MAX_SEGMENTS) {
        return FW_REJ_MALFORMED;
    }
    v->info.chip_id = le16(&h[12]);
    if (v->info.chip_id != v->policy.chip_id) {
        return FW_REJ_WRONG_CHIP;
    }
    if (h[23] != 1u) {
        return FW_REJ_UNHASHED;
    }
    v->segments = h[1];
    return FW_PENDING;
}

static fw_verdict_t check_desc(fw_image_t *v)
{
    const uint8_t *d = v->buf;
    if (le32(&d[0]) != FW_APP_DESC_MAGIC) {
        return FW_REJ_BAD_MAGIC;
    }
    if (!take_str(v->info.version, &d[16]) || !take_str(v->info.project, &d[48]) ||
        !take_str(v->info.idf_ver, &d[112])) {
        return FW_REJ_MALFORMED;
    }
    if (v->policy.project == NULL || strcmp(v->info.project, v->policy.project) != 0) {
        return FW_REJ_WRONG_PROJECT;
    }
    v->info.secure_version = le32(&d[4]);
    if (v->info.secure_version < v->policy.min_secure_version) {
        return FW_REJ_OLDER_VERSION;
    }
    v->desc_done = true;
    return FW_PENDING;
}

static void enter(fw_image_t *v, fw_image_part_t part, uint32_t want)
{
    v->part = part;
    v->want = want;
    v->fill = 0;
}

/* After the last byte of a segment (or a segment header of length 0): the next segment, or the
 * padding before the checksum byte. `next_offset` is the offset of the byte that follows. */
static void after_segment(fw_image_t *v, uint32_t next_offset)
{
    v->segment++;
    if (v->segment < v->segments) {
        enter(v, FW_P_SEG_HEADER, FW_SEG_HEADER_LEN);
        return;
    }
    uint32_t pad = 15u - (next_offset % 16u);
    enter(v, pad == 0u ? FW_P_CHECKSUM : FW_P_PAD, pad == 0u ? 1u : pad);
}

/* One byte at v->offset. Returns FW_PENDING or a refusal. */
static fw_verdict_t step(fw_image_t *v, uint8_t b)
{
    uint32_t next = v->offset + 1u;
    switch (v->part) {
        case FW_P_HEADER:
            v->buf[v->fill++] = b;
            if (v->fill == FW_IMAGE_HEADER_LEN) {
                fw_verdict_t r = check_header(v);
                if (r != FW_PENDING) {
                    return r;
                }
                v->segment = 0;
                enter(v, FW_P_SEG_HEADER, FW_SEG_HEADER_LEN);
            }
            return FW_PENDING;
        case FW_P_SEG_HEADER:
            v->buf[v->fill++] = b;
            if (v->fill == FW_SEG_HEADER_LEN) {
                uint32_t len = le32(&v->buf[4]);
                if (v->segment == 0u && len < FW_APP_DESC_LEN) {
                    return FW_REJ_MALFORMED;
                }
                if (len == 0u) {
                    after_segment(v, next);
                } else {
                    enter(v, FW_P_SEG_DATA, len);
                }
            }
            return FW_PENDING;
        case FW_P_SEG_DATA:
            v->checksum ^= b;
            if (!v->desc_done) {
                v->buf[v->fill++] = b;
                if (v->fill == FW_APP_DESC_LEN) {
                    fw_verdict_t r = check_desc(v);
                    if (r != FW_PENDING) {
                        return r;
                    }
                }
            }
            if (--v->want == 0u) {
                after_segment(v, next);
            }
            return FW_PENDING;
        case FW_P_PAD:
            if (--v->want == 0u) {
                enter(v, FW_P_CHECKSUM, 1u);
            }
            return FW_PENDING;
        case FW_P_CHECKSUM:
            if (b != v->checksum) {
                return FW_REJ_CHECKSUM;
            }
            enter(v, FW_P_HASH, FW_SHA256_LEN);
            return FW_PENDING;
        case FW_P_HASH:
            v->info.sha256[v->fill++] = b;
            if (v->fill == FW_SHA256_LEN) {
                uint8_t got[FW_SHA256_LEN];
                fw_sha256_final(&v->sha, got);
                if (memcmp(got, v->info.sha256, FW_SHA256_LEN) != 0) {
                    return FW_REJ_SHA_MISMATCH;
                }
                enter(v, FW_P_DONE, 0u);
            }
            return FW_PENDING;
        case FW_P_DONE:
            return FW_REJ_TRAILING_DATA;
    }
    return FW_REJ_MALFORMED;
}

void fw_image_begin(fw_image_t *v, const fw_image_policy_t *policy, uint32_t file_size)
{
    memset(v, 0, sizeof(*v));
    v->policy = *policy;
    v->checksum = FW_CHECKSUM_SEED;
    fw_sha256_init(&v->sha);
    enter(v, FW_P_HEADER, FW_IMAGE_HEADER_LEN);
    v->verdict = file_size > policy->slot_size ? FW_REJ_OVERSIZE : FW_PENDING;
}

fw_verdict_t fw_image_feed(fw_image_t *v, const uint8_t *data, size_t len)
{
    size_t i = 0;
    size_t hashed = 0; /* bytes of this chunk already given to the SHA-256 */
    while (v->verdict == FW_PENDING && i < len) {
        if (v->offset >= v->policy.slot_size) {
            v->verdict = FW_REJ_OVERSIZE;
            break;
        }
        bool was_hashing = v->part < FW_P_HASH;
        v->verdict = step(v, data[i]);
        v->offset++;
        i++;
        /* The checksum byte is the last one the SHA-256 covers: hash up to it before the hash
         * bytes are compared. */
        if (was_hashing && v->part >= FW_P_HASH) {
            fw_sha256_update(&v->sha, data + hashed, i - hashed);
            hashed = i;
        }
    }
    if (v->part < FW_P_HASH && i > hashed) {
        fw_sha256_update(&v->sha, data + hashed, i - hashed);
    }
    return v->verdict;
}

fw_verdict_t fw_image_end(fw_image_t *v, fw_image_info_t *info)
{
    if (v->verdict == FW_PENDING) {
        v->verdict = v->part == FW_P_DONE ? FW_OK : FW_REJ_SHORT;
    }
    if (v->verdict == FW_OK) {
        v->info.size = v->offset;
        if (info != NULL) {
            *info = v->info;
        }
    }
    return v->verdict;
}

const char *fw_verdict_str(fw_verdict_t v)
{
    switch (v) {
        case FW_OK:
            return "ok";
        case FW_PENDING:
            return "pending";
        case FW_REJ_BAD_MAGIC:
            return "bad magic";
        case FW_REJ_MALFORMED:
            return "malformed image";
        case FW_REJ_WRONG_CHIP:
            return "wrong chip";
        case FW_REJ_WRONG_PROJECT:
            return "wrong project";
        case FW_REJ_UNHASHED:
            return "no sha-256";
        case FW_REJ_SHORT:
            return "short image";
        case FW_REJ_OVERSIZE:
            return "image too large";
        case FW_REJ_OLDER_VERSION:
            return "older version";
        case FW_REJ_CHECKSUM:
            return "checksum mismatch";
        case FW_REJ_SHA_MISMATCH:
            return "sha-256 mismatch";
        case FW_REJ_TRAILING_DATA:
            return "trailing data";
    }
    return "?";
}
