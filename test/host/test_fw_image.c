/*
 * test_fw_image.c — the staged image's verifier (TASKS.md STARK-1502 AC 1, ADR-0040 §3). Images are
 * built here in the layout esptool writes (header, segments with the app descriptor first, padding,
 * the XOR checksum, the appended SHA-256). A good image is accepted at every chunk size and every
 * padding length; each refusal is produced on its own and reported with its reason: bad magic
 * (image and descriptor), malformed, wrong chip, wrong project, no SHA-256, short (every
 * truncation), oversize (declared and streamed), older version, checksum, SHA-256 mismatch and
 * trailing data.
 */
#include <string.h>

#include "fw_image.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

#define PROJECT "stark-one"
#define SLOT    (64u * 1024u)

typedef struct {
    uint16_t chip;
    const char *project;
    const char *version;
    uint32_t secure_version;
    uint8_t hashed;
    uint8_t nseg;
    uint32_t seg_len[4];
    uint32_t desc_magic;
} img_t;

static uint8_t s_img[4096];
static size_t s_len;

static img_t good(void)
{
    img_t o = {FW_CHIP_ESP32S3,      PROJECT,          "v2.0.0", 3u, 1u, 3u,
               {300u, 0u, 101u, 0u}, FW_APP_DESC_MAGIC};
    return o;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void build(const img_t *o)
{
    memset(s_img, 0, sizeof(s_img));
    uint8_t *h = s_img;
    h[0] = FW_IMAGE_MAGIC;
    h[1] = o->nseg;
    h[2] = 2u;
    h[3] = 0x4Fu;
    put32(&h[4], 0x40375000u);
    h[12] = (uint8_t)o->chip;
    h[13] = (uint8_t)(o->chip >> 8);
    h[23] = o->hashed;
    size_t pos = FW_IMAGE_HEADER_LEN;
    uint8_t csum = FW_CHECKSUM_SEED;
    for (unsigned s = 0; s < o->nseg && s < 4u; s++) {
        put32(&s_img[pos], 0x3C000020u + 0x1000u * s);
        put32(&s_img[pos + 4u], o->seg_len[s]);
        pos += FW_SEG_HEADER_LEN;
        uint8_t *d = &s_img[pos];
        for (uint32_t i = 0; i < o->seg_len[s]; i++) {
            d[i] = (uint8_t)(i * 13u + s + 1u);
        }
        if (s == 0u && o->seg_len[0] >= FW_APP_DESC_LEN) {
            memset(d, 0, FW_APP_DESC_LEN);
            put32(&d[0], o->desc_magic);
            put32(&d[4], o->secure_version);
            strncpy((char *)&d[16], o->version, FW_STR_LEN);
            strncpy((char *)&d[48], o->project, FW_STR_LEN);
            strncpy((char *)&d[112], "v6.1", FW_STR_LEN);
        }
        for (uint32_t i = 0; i < o->seg_len[s]; i++) {
            csum ^= d[i];
        }
        pos += o->seg_len[s];
    }
    pos += 15u - (pos % 16u);
    s_img[pos++] = csum;
    if (o->hashed == 1u) {
        fw_sha256_t sh;
        fw_sha256_init(&sh);
        fw_sha256_update(&sh, s_img, pos);
        fw_sha256_final(&sh, &s_img[pos]);
        pos += FW_SHA256_LEN;
    }
    s_len = pos;
}

static fw_image_policy_t policy(void)
{
    fw_image_policy_t p = {FW_CHIP_ESP32S3, PROJECT, 3u, SLOT};
    return p;
}

/* Feeds s_img[0..len) in chunks of `chunk` bytes against `p`, declaring `file_size`. */
static fw_verdict_t run(const fw_image_policy_t *p, size_t len, size_t chunk, uint32_t file_size,
                        fw_image_info_t *info)
{
    fw_image_t v;
    fw_image_begin(&v, p, file_size);
    for (size_t off = 0; off < len; off += chunk) {
        size_t n = len - off < chunk ? len - off : chunk;
        fw_image_feed(&v, &s_img[off], n);
    }
    return fw_image_end(&v, info);
}

static fw_verdict_t verify(void)
{
    fw_image_policy_t p = policy();
    return run(&p, s_len, 64u, (uint32_t)s_len, NULL);
}

static void expect(fw_verdict_t want)
{
    TEST_ASSERT_EQUAL_STRING(fw_verdict_str(want), fw_verdict_str(verify()));
}

static void test_good_image_and_its_identity(void)
{
    img_t o = good();
    build(&o);
    fw_image_policy_t p = policy();
    fw_image_info_t info;
    memset(&info, 0xAA, sizeof(info));
    TEST_ASSERT_EQUAL_STRING("ok", fw_verdict_str(run(&p, s_len, 64u, (uint32_t)s_len, &info)));
    TEST_ASSERT_EQUAL_STRING(PROJECT, info.project);
    TEST_ASSERT_EQUAL_STRING("v2.0.0", info.version);
    TEST_ASSERT_EQUAL_STRING("v6.1", info.idf_ver);
    TEST_ASSERT_EQUAL_UINT32(3u, info.secure_version);
    TEST_ASSERT_EQUAL_HEX16(FW_CHIP_ESP32S3, info.chip_id);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)s_len, info.size);
    TEST_ASSERT_EQUAL_MEMORY(&s_img[s_len - FW_SHA256_LEN], info.sha256, FW_SHA256_LEN);
}

static void test_every_chunk_size(void)
{
    img_t o = good();
    build(&o);
    fw_image_policy_t p = policy();
    for (size_t chunk = 1; chunk <= s_len; chunk++) {
        TEST_ASSERT_EQUAL_STRING("ok",
                                 fw_verdict_str(run(&p, s_len, chunk, (uint32_t)s_len, NULL)));
    }
}

static void test_every_padding_length(void)
{
    img_t o = good();
    o.nseg = 1u;
    for (uint32_t extra = 0; extra < 16u; extra++) {
        o.seg_len[0] = FW_APP_DESC_LEN + extra;
        build(&o);
        expect(FW_OK);
    }
}

static void test_newer_and_equal_versions_pass(void)
{
    img_t o = good();
    o.secure_version = 4u;
    build(&o);
    expect(FW_OK);
    o.secure_version = 3u;
    build(&o);
    expect(FW_OK);
}

static void test_bad_image_magic(void)
{
    img_t o = good();
    build(&o);
    s_img[0] = 0xE8u;
    expect(FW_REJ_BAD_MAGIC);
}

static void test_bad_descriptor_magic(void)
{
    img_t o = good();
    o.desc_magic = 0xABCD5433u;
    build(&o);
    expect(FW_REJ_BAD_MAGIC);
}

static void test_malformed(void)
{
    img_t o = good();
    o.nseg = 0u;
    build(&o);
    expect(FW_REJ_MALFORMED);

    o = good();
    build(&o);
    s_img[1] = FW_IMAGE_MAX_SEGMENTS + 1u;
    expect(FW_REJ_MALFORMED);

    o = good();
    o.seg_len[0] = FW_APP_DESC_LEN - 1u; /* no room for the descriptor */
    build(&o);
    expect(FW_REJ_MALFORMED);

    o = good();
    o.project = "a-project-name-of-exactly-32-chr"; /* fills the field: no terminator */
    TEST_ASSERT_EQUAL_size_t(FW_STR_LEN, strlen(o.project));
    build(&o);
    expect(FW_REJ_MALFORMED);
}

static void test_wrong_chip(void)
{
    img_t o = good();
    o.chip = 0x0005u; /* ESP32-C3 */
    build(&o);
    expect(FW_REJ_WRONG_CHIP);
}

static void test_wrong_project(void)
{
    img_t o = good();
    o.project = "other-app";
    build(&o);
    expect(FW_REJ_WRONG_PROJECT);

    o = good();
    build(&o);
    fw_image_policy_t p = policy();
    p.project = NULL;
    TEST_ASSERT_EQUAL_STRING("wrong project",
                             fw_verdict_str(run(&p, s_len, 64u, (uint32_t)s_len, NULL)));
}

static void test_unhashed(void)
{
    img_t o = good();
    o.hashed = 0u;
    build(&o);
    expect(FW_REJ_UNHASHED);
}

static void test_short_at_every_length(void)
{
    img_t o = good();
    build(&o);
    fw_image_policy_t p = policy();
    for (size_t len = 0; len < s_len; len++) {
        TEST_ASSERT_EQUAL_STRING("short image",
                                 fw_verdict_str(run(&p, len, 7u, (uint32_t)len, NULL)));
    }
}

static void test_oversize(void)
{
    img_t o = good();
    build(&o);
    fw_image_policy_t p = policy();
    p.slot_size = (uint32_t)s_len - 1u;
    /* Declared larger than the slot: refused before a byte is read. */
    fw_image_t v;
    fw_image_begin(&v, &p, (uint32_t)s_len);
    TEST_ASSERT_EQUAL_STRING("image too large", fw_verdict_str(fw_image_feed(&v, s_img, 0u)));
    TEST_ASSERT_EQUAL_UINT32(0u, v.offset);
    /* Declared small, streamed large: refused at the first byte past the slot. */
    TEST_ASSERT_EQUAL_STRING("image too large", fw_verdict_str(run(&p, s_len, 16u, 100u, NULL)));
    /* Exactly the slot fits. */
    p.slot_size = (uint32_t)s_len;
    TEST_ASSERT_EQUAL_STRING("ok", fw_verdict_str(run(&p, s_len, 16u, (uint32_t)s_len, NULL)));
}

static void test_older_version(void)
{
    img_t o = good();
    o.secure_version = 2u;
    build(&o);
    expect(FW_REJ_OLDER_VERSION);
}

static void test_checksum(void)
{
    img_t o = good();
    build(&o);
    s_img[FW_IMAGE_HEADER_LEN + FW_SEG_HEADER_LEN + FW_APP_DESC_LEN + 5u] ^= 0x01u;
    expect(FW_REJ_CHECKSUM);
}

static void test_sha_mismatch(void)
{
    img_t o = good();
    build(&o);
    s_img[s_len - 1u] ^= 0x80u; /* the hash itself */
    expect(FW_REJ_SHA_MISMATCH);

    /* Two data bytes flipped in the same bit keep the XOR checksum: only the SHA-256 sees it. */
    build(&o);
    size_t d = FW_IMAGE_HEADER_LEN + FW_SEG_HEADER_LEN + FW_APP_DESC_LEN;
    s_img[d] ^= 0x04u;
    s_img[d + 9u] ^= 0x04u;
    expect(FW_REJ_SHA_MISMATCH);

    /* A padding byte is outside the checksum but inside the hash. */
    build(&o);
    s_img[s_len - FW_SHA256_LEN - 2u] ^= 0xFFu;
    expect(FW_REJ_SHA_MISMATCH);
}

static void test_trailing_data(void)
{
    img_t o = good();
    build(&o);
    s_img[s_len] = 0xFFu;
    fw_image_policy_t p = policy();
    TEST_ASSERT_EQUAL_STRING("trailing data",
                             fw_verdict_str(run(&p, s_len + 1u, 64u, (uint32_t)s_len + 1u, NULL)));
}

static void test_refusal_latches(void)
{
    img_t o = good();
    build(&o);
    s_img[0] = 0x00u;
    fw_image_policy_t p = policy();
    fw_image_t v;
    fw_image_begin(&v, &p, (uint32_t)s_len);
    TEST_ASSERT_EQUAL(FW_REJ_BAD_MAGIC, fw_image_feed(&v, s_img, FW_IMAGE_HEADER_LEN));
    uint32_t at = v.offset;
    s_img[0] = FW_IMAGE_MAGIC;
    TEST_ASSERT_EQUAL(FW_REJ_BAD_MAGIC, fw_image_feed(&v, s_img, s_len));
    TEST_ASSERT_EQUAL_UINT32(at, v.offset); /* nothing more was read */
    fw_image_info_t info;
    memset(&info, 0x5A, sizeof(info));
    TEST_ASSERT_EQUAL(FW_REJ_BAD_MAGIC, fw_image_end(&v, &info));
    TEST_ASSERT_EQUAL_HEX8(0x5Au, info.project[0]); /* untouched on a refusal */
}

static void test_verdict_names_are_distinct(void)
{
    for (int a = FW_OK; a <= FW_REJ_TRAILING_DATA; a++) {
        TEST_ASSERT_NOT_EQUAL(0, strcmp("?", fw_verdict_str((fw_verdict_t)a)));
        for (int b = a + 1; b <= FW_REJ_TRAILING_DATA; b++) {
            TEST_ASSERT_NOT_EQUAL(
                0, strcmp(fw_verdict_str((fw_verdict_t)a), fw_verdict_str((fw_verdict_t)b)));
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_good_image_and_its_identity);
    RUN_TEST(test_every_chunk_size);
    RUN_TEST(test_every_padding_length);
    RUN_TEST(test_newer_and_equal_versions_pass);
    RUN_TEST(test_bad_image_magic);
    RUN_TEST(test_bad_descriptor_magic);
    RUN_TEST(test_malformed);
    RUN_TEST(test_wrong_chip);
    RUN_TEST(test_wrong_project);
    RUN_TEST(test_unhashed);
    RUN_TEST(test_short_at_every_length);
    RUN_TEST(test_oversize);
    RUN_TEST(test_older_version);
    RUN_TEST(test_checksum);
    RUN_TEST(test_sha_mismatch);
    RUN_TEST(test_trailing_data);
    RUN_TEST(test_refusal_latches);
    RUN_TEST(test_verdict_names_are_distinct);
    return UNITY_END();
}
