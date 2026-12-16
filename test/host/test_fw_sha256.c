/*
 * test_fw_sha256.c — the update core's SHA-256 (TASKS.md STARK-1502) against the FIPS 180-4
 * examples, a million 'a's, every split of a message across updates, and the padding edges
 * (55, 56, 63 and 64 bytes).
 */
#include <stdio.h>
#include <string.h>

#include "fw_sha256.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static void hex(const uint8_t d[FW_SHA256_LEN], char out[2u * FW_SHA256_LEN + 1u])
{
    for (unsigned i = 0; i < FW_SHA256_LEN; i++) {
        snprintf(&out[2u * i], 3u, "%02x", d[i]);
    }
}

static void check(const uint8_t *msg, size_t len, const char *want)
{
    fw_sha256_t s;
    uint8_t d[FW_SHA256_LEN];
    char got[2u * FW_SHA256_LEN + 1u];
    fw_sha256_init(&s);
    fw_sha256_update(&s, msg, len);
    fw_sha256_final(&s, d);
    hex(d, got);
    TEST_ASSERT_EQUAL_STRING(want, got);
}

static void test_fips_examples(void)
{
    check((const uint8_t *)"", 0u,
          "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    check((const uint8_t *)"abc", 3u,
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    check((const uint8_t *)two, strlen(two),
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

static void test_million_a(void)
{
    static uint8_t a[1000];
    memset(a, 'a', sizeof(a));
    fw_sha256_t s;
    uint8_t d[FW_SHA256_LEN];
    char got[2u * FW_SHA256_LEN + 1u];
    fw_sha256_init(&s);
    for (unsigned i = 0; i < 1000u; i++) {
        fw_sha256_update(&s, a, sizeof(a));
    }
    fw_sha256_final(&s, d);
    hex(d, got);
    TEST_ASSERT_EQUAL_STRING("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
                             got);
}

static void test_every_split_matches_one_shot(void)
{
    uint8_t msg[200];
    for (unsigned i = 0; i < sizeof(msg); i++) {
        msg[i] = (uint8_t)(i * 7u + 3u);
    }
    uint8_t one[FW_SHA256_LEN];
    fw_sha256_t s;
    fw_sha256_init(&s);
    fw_sha256_update(&s, msg, sizeof(msg));
    fw_sha256_final(&s, one);
    for (size_t cut = 0; cut <= sizeof(msg); cut++) {
        uint8_t two[FW_SHA256_LEN];
        fw_sha256_init(&s);
        fw_sha256_update(&s, msg, cut);
        fw_sha256_update(&s, msg + cut, sizeof(msg) - cut);
        fw_sha256_final(&s, two);
        TEST_ASSERT_EQUAL_MEMORY(one, two, FW_SHA256_LEN);
    }
}

static void test_padding_edges(void)
{
    uint8_t a[64];
    memset(a, 'a', sizeof(a));
    check(a, 55u, "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
    check(a, 56u, "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
    check(a, 63u, "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34");
    check(a, 64u, "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_fips_examples);
    RUN_TEST(test_million_a);
    RUN_TEST(test_every_split_matches_one_shot);
    RUN_TEST(test_padding_edges);
    return UNITY_END();
}
