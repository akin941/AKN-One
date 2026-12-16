/*
 * fw_image.h — the staged firmware image's verifier (TASKS.md STARK-1502, ADR-0040 §3). Pure: the
 * image is fed in chunks as it is read back from the staging volume, so nothing needs the whole
 * image in RAM and the same verifier runs on the target and in host tests.
 *
 * The image is the ESP-IDF app image `idf.py build` writes (the bootloader's own format):
 *
 *   image header (24 B)  magic 0xE9, segment count, flash mode/speed/size, entry address, then the
 *                        extended header: chip id (u16 LE at 12) ... hash_appended (u8 at 23)
 *   segments             each an 8 B header (load address, data length, u32 LE) and its data; the
 *                        first segment starts with esp_app_desc_t (256 B: magic 0xABCD5432,
 *                        secure_version, version[32] at 16, project_name[32] at 48, idf_ver[32]
 *                        at 112)
 *   checksum             zero padding to the byte before a 16 B boundary, then the XOR of every
 *                        segment data byte seeded with 0xEF
 *   SHA-256 (32 B)       of every byte before it (present when hash_appended is 1)
 *
 * The verifier refuses an image for exactly one reason, the first it finds, in stream order. An
 * image is accepted only when every byte up to and including the SHA-256 has been fed, the hash
 * matches and nothing follows it.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fw_sha256.h"

#define FW_IMAGE_MAGIC        0xE9u
#define FW_APP_DESC_MAGIC     0xABCD5432u
#define FW_IMAGE_HEADER_LEN   24u
#define FW_SEG_HEADER_LEN     8u
#define FW_APP_DESC_LEN       256u
#define FW_IMAGE_MAX_SEGMENTS 16u /* the bootloader's ESP_IMAGE_MAX_SEGMENTS */
#define FW_CHECKSUM_SEED      0xEFu
#define FW_CHIP_ESP32S3       0x0009u /* esp_chip_id_t ESP_CHIP_ID_ESP32S3 */
#define FW_STR_LEN            32u     /* esp_app_desc_t's version/project/idf_ver fields */

/* Why an image is refused. FW_OK is "accepted"; FW_PENDING is "not decided yet". */
typedef enum {
    FW_OK = 0,
    FW_PENDING,
    FW_REJ_BAD_MAGIC,     /* image magic is not 0xE9, or app descriptor magic not 0xABCD5432 */
    FW_REJ_MALFORMED,     /* segment count 0 or > 16, first segment too short, unterminated name */
    FW_REJ_WRONG_CHIP,    /* built for another chip */
    FW_REJ_WRONG_PROJECT, /* another project's image */
    FW_REJ_UNHASHED,      /* hash_appended is 0: there is nothing to verify the image against */
    FW_REJ_SHORT,         /* the file ends before the image does */
    FW_REJ_OVERSIZE,      /* larger than the inactive slot */
    FW_REJ_OLDER_VERSION, /* secure_version below the running image's (anti-rollback) */
    FW_REJ_CHECKSUM,      /* the segment checksum byte does not match */
    FW_REJ_SHA_MISMATCH,  /* the appended SHA-256 does not match the image */
    FW_REJ_TRAILING_DATA, /* bytes after the SHA-256 */
} fw_verdict_t;

/* What the device checks an image against. */
typedef struct {
    uint16_t chip_id;            /* FW_CHIP_ESP32S3 on this product */
    const char *project;         /* the running image's project name */
    uint32_t min_secure_version; /* the running image's secure version (anti-rollback floor) */
    uint32_t slot_size;          /* the inactive OTA slot, in bytes */
} fw_image_policy_t;

/* What the owner is shown about a verified image. */
typedef struct {
    char project[FW_STR_LEN + 1u];
    char version[FW_STR_LEN + 1u];
    char idf_ver[FW_STR_LEN + 1u];
    uint32_t secure_version;
    uint16_t chip_id;
    uint32_t size;                 /* image bytes, SHA-256 included */
    uint8_t sha256[FW_SHA256_LEN]; /* the appended (and recomputed) SHA-256 */
} fw_image_info_t;

typedef enum {
    FW_P_HEADER = 0,
    FW_P_SEG_HEADER,
    FW_P_SEG_DATA,
    FW_P_PAD,
    FW_P_CHECKSUM,
    FW_P_HASH,
    FW_P_DONE,
} fw_image_part_t;

typedef struct {
    fw_image_policy_t policy;
    fw_verdict_t verdict;
    fw_image_part_t part;
    uint32_t offset;              /* bytes fed so far */
    uint32_t want;                /* bytes left in the current part */
    uint8_t buf[FW_APP_DESC_LEN]; /* the header, a segment header, the app descriptor or the hash */
    uint32_t fill;                /* bytes held in buf for the current part */
    uint8_t segments;             /* segments the header declares */
    uint8_t segment;              /* the segment being read */
    bool desc_done;               /* the app descriptor has been checked */
    uint8_t checksum;
    fw_sha256_t sha;
    fw_image_info_t info;
} fw_image_t;

/* Starts a verification. `file_size` is the staged file's size: an image larger than the slot is
 * refused here, before a byte is read. */
void fw_image_begin(fw_image_t *v, const fw_image_policy_t *policy, uint32_t file_size);

/* Feeds the next chunk. Returns FW_PENDING while undecided, or the refusal once one is found (every
 * later call returns the same verdict and reads nothing). */
fw_verdict_t fw_image_feed(fw_image_t *v, const uint8_t *data, size_t len);

/* Ends the stream. Returns FW_OK and fills `info` only for a complete, matching image. */
fw_verdict_t fw_image_end(fw_image_t *v, fw_image_info_t *info);

/* A short, stable name for a verdict ("ok", "bad magic", "sha-256 mismatch", ...). */
const char *fw_verdict_str(fw_verdict_t v);
