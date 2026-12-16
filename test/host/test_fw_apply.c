/*
 * test_fw_apply.c — verify-then-write (TASKS.md STARK-1503 AC 2, ADR-0041). A fake port holds the
 * staged file and records every slot call. A good image is checked without touching the slot,
 * then written byte for byte and selected. A refused image (SHA-256 mismatch, older version,
 * oversize) is refused by the check with no slot call at all. The write pass verifies again: a
 * file corrupted, replaced or resized after the check is aborted and never selected, and so is
 * every I/O and slot failure.
 */
#include <string.h>

#include "fw_apply.h"
#include "unity.h"

#define PROJECT "stark-one"
#define SLOT    (64u * 1024u)
#define CAP     4096u

/* ---- a staged image in esptool's layout ---------------------------------------------------- */

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* Builds a two-segment image with `secure_version` and `salt` in its data into `out`; returns its
 * length. */
static size_t build(uint8_t *out, uint32_t secure_version, uint8_t salt)
{
    static const uint32_t seg_len[2] = {400u, 1203u};
    memset(out, 0, CAP);
    out[0] = FW_IMAGE_MAGIC;
    out[1] = 2u;
    out[12] = (uint8_t)FW_CHIP_ESP32S3;
    out[23] = 1u;
    size_t pos = FW_IMAGE_HEADER_LEN;
    uint8_t csum = FW_CHECKSUM_SEED;
    for (unsigned s = 0; s < 2u; s++) {
        put32(&out[pos], 0x3C000020u + 0x1000u * s);
        put32(&out[pos + 4u], seg_len[s]);
        pos += FW_SEG_HEADER_LEN;
        uint8_t *d = &out[pos];
        for (uint32_t i = 0; i < seg_len[s]; i++) {
            d[i] = (uint8_t)(i * 7u + s + salt);
        }
        if (s == 0u) {
            memset(d, 0, FW_APP_DESC_LEN);
            put32(&d[0], FW_APP_DESC_MAGIC);
            put32(&d[4], secure_version);
            strncpy((char *)&d[16], "v2.1.0", FW_STR_LEN);
            strncpy((char *)&d[48], PROJECT, FW_STR_LEN);
            strncpy((char *)&d[112], "v6.1", FW_STR_LEN);
        }
        for (uint32_t i = 0; i < seg_len[s]; i++) {
            csum ^= d[i];
        }
        pos += seg_len[s];
    }
    pos += 15u - (pos % 16u);
    out[pos++] = csum;
    fw_sha256_t sh;
    fw_sha256_init(&sh);
    fw_sha256_update(&sh, out, pos);
    fw_sha256_final(&sh, &out[pos]);
    return pos + FW_SHA256_LEN;
}

/* ---- the fake port ------------------------------------------------------------------------- */

typedef struct {
    uint8_t file[CAP];
    size_t file_len;
    uint32_t declared; /* the size file_open reports (normally file_len) */
    size_t pos;
    int opens, closes;
    stark_err_t open_err, read_err, begin_err, write_err, finish_err;
    size_t read_err_at; /* fail the read that starts at or after this offset */
    uint8_t slot[CAP];
    size_t slot_len;
    uint32_t begin_size;
    int begins, writes, finishes, aborts;
    /* A change to the file between the check and the write (the owner's volume). */
    bool corrupt_on_second_open;
} fake_t;

static fake_t f;

static stark_err_t f_open(void *ctx, uint32_t *size)
{
    (void)ctx;
    f.opens++;
    if (f.open_err != STARK_OK) {
        return f.open_err;
    }
    if (f.corrupt_on_second_open && f.opens == 2) {
        f.file[f.file_len / 2u] ^= 0x01u;
    }
    f.pos = 0;
    *size = f.declared;
    return STARK_OK;
}

static stark_err_t f_read(void *ctx, uint8_t *buf, size_t cap, size_t *got)
{
    (void)ctx;
    if (f.read_err != STARK_OK && f.pos >= f.read_err_at) {
        return f.read_err;
    }
    size_t n = f.file_len - f.pos < cap ? f.file_len - f.pos : cap;
    memcpy(buf, &f.file[f.pos], n);
    f.pos += n;
    *got = n;
    return STARK_OK;
}

static void f_close(void *ctx)
{
    (void)ctx;
    f.closes++;
}

static stark_err_t f_begin(void *ctx, uint32_t size)
{
    (void)ctx;
    f.begins++;
    f.begin_size = size;
    f.slot_len = 0;
    return f.begin_err;
}

static stark_err_t f_write(void *ctx, const uint8_t *buf, size_t len)
{
    (void)ctx;
    f.writes++;
    if (f.write_err != STARK_OK) {
        return f.write_err;
    }
    TEST_ASSERT_TRUE(f.slot_len + len <= CAP);
    memcpy(&f.slot[f.slot_len], buf, len);
    f.slot_len += len;
    return STARK_OK;
}

static stark_err_t f_finish(void *ctx)
{
    (void)ctx;
    f.finishes++;
    return f.finish_err;
}

static void f_abort(void *ctx)
{
    (void)ctx;
    f.aborts++;
}

static const fw_apply_port_t PORT = {NULL,    f_open,  f_read,   f_close,
                                     f_begin, f_write, f_finish, f_abort};

static uint8_t s_buf[97]; /* deliberately not a divisor of the image length */

void setUp(void)
{
    memset(&f, 0, sizeof f);
    f.file_len = build(f.file, 3u, 0u);
    f.declared = (uint32_t)f.file_len;
}

void tearDown(void)
{}

static fw_image_policy_t policy(void)
{
    fw_image_policy_t p = {FW_CHIP_ESP32S3, PROJECT, 3u, SLOT};
    return p;
}

static void assert_slot_untouched(void)
{
    TEST_ASSERT_EQUAL_INT(0, f.begins);
    TEST_ASSERT_EQUAL_INT(0, f.writes);
    TEST_ASSERT_EQUAL_INT(0, f.finishes);
    TEST_ASSERT_EQUAL_INT(0, f.aborts);
}

static void assert_aborted_not_selected(void)
{
    TEST_ASSERT_EQUAL_INT(1, f.aborts);
    TEST_ASSERT_EQUAL_INT(0, f.finishes);
}

/* A checked good image: its info, for the write pass. */
static fw_image_info_t checked(void)
{
    fw_image_policy_t p = policy();
    fw_verdict_t v = FW_PENDING;
    fw_image_info_t info;
    TEST_ASSERT_EQUAL(STARK_OK, fw_apply_check(&PORT, &p, s_buf, sizeof s_buf, &v, &info));
    TEST_ASSERT_EQUAL(FW_OK, v);
    return info;
}

/* ---- the check ----------------------------------------------------------------------------- */

static void test_check_good_reads_all_and_touches_no_slot(void)
{
    fw_image_info_t info = checked();
    TEST_ASSERT_EQUAL_STRING(PROJECT, info.project);
    TEST_ASSERT_EQUAL_STRING("v2.1.0", info.version);
    TEST_ASSERT_EQUAL_UINT32(f.file_len, info.size);
    TEST_ASSERT_EQUAL_MEMORY(&f.file[f.file_len - FW_SHA256_LEN], info.sha256, FW_SHA256_LEN);
    TEST_ASSERT_EQUAL_size_t(f.file_len, f.pos);
    TEST_ASSERT_EQUAL_INT(1, f.opens);
    TEST_ASSERT_EQUAL_INT(1, f.closes);
    assert_slot_untouched();
}

static void check_refused(fw_verdict_t want)
{
    fw_image_policy_t p = policy();
    fw_verdict_t v = FW_PENDING;
    fw_image_info_t info;
    TEST_ASSERT_EQUAL(STARK_OK, fw_apply_check(&PORT, &p, s_buf, sizeof s_buf, &v, &info));
    TEST_ASSERT_EQUAL_STRING(fw_verdict_str(want), fw_verdict_str(v));
    TEST_ASSERT_EQUAL_INT(1, f.closes);
    assert_slot_untouched(); /* AC 2: not a byte is written */
}

static void test_check_sha_mismatch_refused_before_any_write(void)
{
    f.file[f.file_len - 1u] ^= 0x80u;
    check_refused(FW_REJ_SHA_MISMATCH);
}

static void test_check_older_version_refused_before_any_write(void)
{
    f.file_len = build(f.file, 2u, 0u);
    f.declared = (uint32_t)f.file_len;
    check_refused(FW_REJ_OLDER_VERSION);
}

static void test_check_oversize_refused_before_any_write(void)
{
    f.declared = SLOT + 1u;
    check_refused(FW_REJ_OVERSIZE);
}

static void test_check_io_errors(void)
{
    fw_image_policy_t p = policy();
    fw_verdict_t v = FW_OK;
    fw_image_info_t info;
    f.open_err = STARK_ERR_NOT_FOUND;
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND,
                      fw_apply_check(&PORT, &p, s_buf, sizeof s_buf, &v, &info));
    TEST_ASSERT_EQUAL(FW_PENDING, v);
    TEST_ASSERT_EQUAL_INT(0, f.closes); /* never opened */

    f.open_err = STARK_OK;
    f.read_err = STARK_ERR_IO;
    f.read_err_at = 500u;
    TEST_ASSERT_EQUAL(STARK_ERR_IO, fw_apply_check(&PORT, &p, s_buf, sizeof s_buf, &v, &info));
    TEST_ASSERT_EQUAL(FW_PENDING, v);
    TEST_ASSERT_EQUAL_INT(1, f.closes);
    assert_slot_untouched();
}

static void test_bad_args(void)
{
    fw_image_policy_t p = policy();
    fw_verdict_t v = FW_OK;
    fw_image_info_t info;
    fw_apply_port_t partial = PORT;
    partial.slot_abort = NULL;
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG,
                      fw_apply_check(&partial, &p, s_buf, sizeof s_buf, &v, &info));
    TEST_ASSERT_EQUAL(FW_PENDING, v);
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, fw_apply_check(&PORT, &p, s_buf, 0u, &v, &info));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG,
                      fw_apply_check(&PORT, NULL, s_buf, sizeof s_buf, &v, &info));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG,
                      fw_apply_write(&PORT, &p, NULL, s_buf, sizeof s_buf, &v));
    TEST_ASSERT_EQUAL_INT(0, f.opens);
}

/* ---- the write ----------------------------------------------------------------------------- */

static void test_write_good_copies_every_byte_and_selects(void)
{
    fw_image_info_t info = checked();
    fw_image_policy_t p = policy();
    fw_verdict_t v = FW_PENDING;
    TEST_ASSERT_EQUAL(STARK_OK, fw_apply_write(&PORT, &p, &info, s_buf, sizeof s_buf, &v));
    TEST_ASSERT_EQUAL(FW_OK, v);
    TEST_ASSERT_EQUAL_INT(1, f.begins);
    TEST_ASSERT_EQUAL_UINT32(f.file_len, f.begin_size);
    TEST_ASSERT_EQUAL_size_t(f.file_len, f.slot_len);
    TEST_ASSERT_EQUAL_MEMORY(f.file, f.slot, f.file_len);
    TEST_ASSERT_EQUAL_INT(1, f.finishes);
    TEST_ASSERT_EQUAL_INT(0, f.aborts);
    TEST_ASSERT_EQUAL_INT(2, f.closes);
}

static void test_write_every_chunk_size(void)
{
    fw_image_info_t info = checked();
    fw_image_policy_t p = policy();
    static uint8_t big[CAP];
    for (size_t chunk = 1u; chunk <= f.file_len + 1u; chunk += (chunk < 64u ? 1u : 61u)) {
        fw_verdict_t v = FW_PENDING;
        f.finishes = 0;
        TEST_ASSERT_EQUAL(STARK_OK, fw_apply_write(&PORT, &p, &info, big, chunk, &v));
        TEST_ASSERT_EQUAL_INT(1, f.finishes);
        TEST_ASSERT_EQUAL_MEMORY(f.file, f.slot, f.file_len);
    }
    TEST_ASSERT_EQUAL_INT(0, f.aborts);
}

static void test_write_file_corrupted_after_check_is_aborted(void)
{
    fw_image_info_t info = checked();
    f.corrupt_on_second_open = true;
    fw_image_policy_t p = policy();
    fw_verdict_t v = FW_PENDING;
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG,
                      fw_apply_write(&PORT, &p, &info, s_buf, sizeof s_buf, &v));
    TEST_ASSERT_TRUE(v == FW_REJ_CHECKSUM || v == FW_REJ_SHA_MISMATCH);
    assert_aborted_not_selected();
    TEST_ASSERT_TRUE(f.slot_len < f.file_len); /* writing stopped at the refusal */
}

static void test_write_file_replaced_after_check_is_aborted(void)
{
    fw_image_info_t info = checked();
    f.file_len = build(f.file, 3u, 9u); /* another valid image, the same size */
    TEST_ASSERT_EQUAL_UINT32(info.size, f.file_len);
    fw_image_policy_t p = policy();
    fw_verdict_t v = FW_PENDING;
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, fw_apply_write(&PORT, &p, &info, s_buf, sizeof s_buf, &v));
    TEST_ASSERT_EQUAL(FW_OK, v); /* it verifies; it is just not the one confirmed */
    assert_aborted_not_selected();
}

static void test_write_file_resized_after_check_begins_nothing(void)
{
    fw_image_info_t info = checked();
    f.declared = (uint32_t)f.file_len + 16u;
    fw_image_policy_t p = policy();
    fw_verdict_t v = FW_PENDING;
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, fw_apply_write(&PORT, &p, &info, s_buf, sizeof s_buf, &v));
    assert_slot_untouched();
    TEST_ASSERT_EQUAL_INT(f.opens, f.closes);
}

static void test_write_failures_abort(void)
{
    fw_image_info_t info = checked();
    fw_image_policy_t p = policy();
    fw_verdict_t v = FW_PENDING;

    f.begin_err = STARK_ERR_NO_SPACE;
    TEST_ASSERT_EQUAL(STARK_ERR_NO_SPACE,
                      fw_apply_write(&PORT, &p, &info, s_buf, sizeof s_buf, &v));
    TEST_ASSERT_EQUAL_INT(0, f.writes);
    TEST_ASSERT_EQUAL_INT(0, f.finishes);
    f.begin_err = STARK_OK;

    f.write_err = STARK_ERR_IO;
    TEST_ASSERT_EQUAL(STARK_ERR_IO, fw_apply_write(&PORT, &p, &info, s_buf, sizeof s_buf, &v));
    assert_aborted_not_selected();
    f.write_err = STARK_OK;
    f.aborts = 0;

    f.read_err = STARK_ERR_IO;
    f.read_err_at = 1000u;
    TEST_ASSERT_EQUAL(STARK_ERR_IO, fw_apply_write(&PORT, &p, &info, s_buf, sizeof s_buf, &v));
    assert_aborted_not_selected();
    f.read_err = STARK_OK;
    f.aborts = 0;

    f.finish_err = STARK_ERR_IO;
    TEST_ASSERT_EQUAL(STARK_ERR_IO, fw_apply_write(&PORT, &p, &info, s_buf, sizeof s_buf, &v));
    TEST_ASSERT_EQUAL_INT(1, f.aborts);
    TEST_ASSERT_EQUAL(FW_PENDING, v);
    TEST_ASSERT_EQUAL_INT(f.opens, f.closes);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_check_good_reads_all_and_touches_no_slot);
    RUN_TEST(test_check_sha_mismatch_refused_before_any_write);
    RUN_TEST(test_check_older_version_refused_before_any_write);
    RUN_TEST(test_check_oversize_refused_before_any_write);
    RUN_TEST(test_check_io_errors);
    RUN_TEST(test_bad_args);
    RUN_TEST(test_write_good_copies_every_byte_and_selects);
    RUN_TEST(test_write_every_chunk_size);
    RUN_TEST(test_write_file_corrupted_after_check_is_aborted);
    RUN_TEST(test_write_file_replaced_after_check_is_aborted);
    RUN_TEST(test_write_file_resized_after_check_begins_nothing);
    RUN_TEST(test_write_failures_abort);
    return UNITY_END();
}
