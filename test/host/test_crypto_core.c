/*
 * test_crypto_core.c — Crypto app pure vectors (TASKS.md AKN-0018 AC 3/5):
 * SHA-256/SHA-512 (FIPS 180-4), MD5 (RFC 1321, legacy), Base64/HEX
 * (RFC 4648), ASCII view and the view-model lines.
 */
#include <stdio.h>
#include <string.h>
#include "crypto_core.h"
#include "crypto_views.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static void assert_digest16(const uint8_t *got, const char *want)
{
    char hex[40];
    TEST_ASSERT_EQUAL_INT(32, crypto_digest_hex(got, CRYPTO_MD5_LEN, hex, sizeof hex));
    TEST_ASSERT_EQUAL_STRING(want, hex);
}

static void assert_digest32(const uint8_t *got, const char *want)
{
    char hex[80];
    TEST_ASSERT_EQUAL_INT(64, crypto_digest_hex(got, CRYPTO_SHA256_LEN, hex, sizeof hex));
    TEST_ASSERT_EQUAL_STRING(want, hex);
}

static void assert_digest64(const uint8_t *got, const char *want)
{
    char hex[140];
    TEST_ASSERT_EQUAL_INT(128, crypto_digest_hex(got, CRYPTO_SHA512_LEN, hex, sizeof hex));
    TEST_ASSERT_EQUAL_STRING(want, hex);
}

static void test_sha256_vectors(void)
{
    uint8_t d[CRYPTO_SHA256_LEN];
    crypto_sha256((const uint8_t *)"", 0, d);
    assert_digest32(d, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    crypto_sha256((const uint8_t *)"abc", 3, d);
    assert_digest32(d, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    crypto_sha256((const uint8_t *)two, strlen(two), d);
    assert_digest32(d, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

static void test_sha512_vectors(void)
{
    uint8_t d[CRYPTO_SHA512_LEN];
    crypto_sha512((const uint8_t *)"", 0, d);
    assert_digest64(d,
                    "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
                    "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e");
    crypto_sha512((const uint8_t *)"abc", 3, d);
    assert_digest64(d,
                    "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                    "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
}

static void test_md5_vectors(void)
{
    uint8_t d[CRYPTO_MD5_LEN];
    crypto_md5((const uint8_t *)"", 0, d);
    assert_digest16(d, "d41d8cd98f00b204e9800998ecf8427e");
    crypto_md5((const uint8_t *)"abc", 3, d);
    assert_digest16(d, "900150983cd24fb0d6963f7d28e17f72");
    const char *msg = "message digest";
    crypto_md5((const uint8_t *)msg, strlen(msg), d);
    assert_digest16(d, "f96b697d7cb7938d525a2f31aaf161d0");
}

static void test_base64_rfc4648_vectors(void)
{
    char enc[32];
    uint8_t dec[32];
    size_t n = 0;
    static const struct {
        const char *plain;
        const char *b64;
    } v[] = {{"", ""}, {"f", "Zg=="}, {"fo", "Zm8="}, {"foo", "Zm9v"},
             {"foob", "Zm9vYg=="}, {"fooba", "Zm9vYmE="}, {"foobar", "Zm9vYmFy"}};
    for (size_t i = 0; i < sizeof v / sizeof v[0]; i++) {
        int r = crypto_base64_encode((const uint8_t *)v[i].plain, strlen(v[i].plain), enc,
                                     sizeof enc);
        TEST_ASSERT_EQUAL_INT((int)strlen(v[i].b64), r);
        TEST_ASSERT_EQUAL_STRING(v[i].b64, enc);
        TEST_ASSERT_EQUAL_INT(0, crypto_base64_decode(v[i].b64, dec, sizeof dec, &n));
        TEST_ASSERT_EQUAL_size_t(strlen(v[i].plain), n);
        if (n > 0u) {
            TEST_ASSERT_EQUAL_MEMORY(v[i].plain, dec, n);
        }
    }
    TEST_ASSERT_EQUAL_INT(0, crypto_base64_decode("Zm 9v\n", dec, sizeof dec, &n));
    TEST_ASSERT_EQUAL_size_t(3, n);
    TEST_ASSERT_EQUAL_MEMORY("foo", dec, 3);
    /* rejections */
    TEST_ASSERT_EQUAL_INT(-1, crypto_base64_decode("!!", dec, sizeof dec, &n));
    TEST_ASSERT_EQUAL_INT(-1, crypto_base64_decode("Zg=", dec, sizeof dec, &n));
    TEST_ASSERT_EQUAL_INT(-1, crypto_base64_decode("Zg===", dec, sizeof dec, &n));
    TEST_ASSERT_EQUAL_INT(-1, crypto_base64_decode("Zh==", dec, sizeof dec, &n));
    TEST_ASSERT_EQUAL_INT(-1, crypto_base64_decode("Zg==Zg==", dec, sizeof dec, &n));
    TEST_ASSERT_EQUAL_INT(-1, crypto_base64_decode("Zm9v", dec, 2, &n));
    char tiny[3];
    TEST_ASSERT_EQUAL_INT(-1, crypto_base64_encode((const uint8_t *)"foo", 3, tiny, sizeof tiny));
}

static void test_hex_and_ascii(void)
{
    const uint8_t raw[] = {0x00, 0x0F, 0xAB};
    char hex[16];
    TEST_ASSERT_EQUAL_INT(6, crypto_hex_encode(raw, 3, hex, sizeof hex));
    TEST_ASSERT_EQUAL_STRING("000FAB", hex);
    uint8_t out[8];
    size_t n = 0;
    TEST_ASSERT_EQUAL_INT(0, crypto_hex_decode("000fab", out, sizeof out, &n));
    TEST_ASSERT_EQUAL_size_t(3, n);
    TEST_ASSERT_EQUAL_MEMORY(raw, out, 3);
    TEST_ASSERT_EQUAL_INT(0, crypto_hex_decode("6869", out, sizeof out, &n));
    TEST_ASSERT_EQUAL_size_t(2, n);
    TEST_ASSERT_EQUAL_MEMORY("hi", out, 2);
    TEST_ASSERT_EQUAL_INT(-1, crypto_hex_decode("686", out, sizeof out, &n));
    TEST_ASSERT_EQUAL_INT(-1, crypto_hex_decode("68zz", out, sizeof out, &n));
    TEST_ASSERT_EQUAL_INT(-1, crypto_hex_decode("6869", out, 1, &n));
    TEST_ASSERT_EQUAL_INT(-1, crypto_hex_encode(raw, 3, hex, 6));
    char ascii[16];
    const uint8_t mix[] = {'h', 'i', 0x00, 0x7F, 0x20, 0x7E};
    TEST_ASSERT_EQUAL_INT(6, crypto_bytes_to_ascii(mix, sizeof mix, ascii, sizeof ascii));
    TEST_ASSERT_EQUAL_STRING("hi.. ~", ascii);
    TEST_ASSERT_EQUAL_INT(-1, crypto_bytes_to_ascii(mix, sizeof mix, ascii, 4));
}

static void test_view_tools_and_lines(void)
{
    char lines[CV_LINES_MAX][CV_LINE_CHARS];
    TEST_ASSERT_EQUAL_STRING("SHA-256", cv_tool_desc(CV_SHA256)->label);
    TEST_ASSERT_EQUAL_STRING("MD5 (legacy)", cv_tool_desc(CV_MD5)->label);
    TEST_ASSERT_EQUAL_STRING("abc", cv_tool_desc(CV_SHA256)->default_input);
    TEST_ASSERT_NULL(cv_tool_desc(CV_TOOL_COUNT));

    size_t n = cv_format_lines(CV_SHA256, "abc", NULL, 0, 36, lines);
    TEST_ASSERT_EQUAL_size_t(4, n);
    TEST_ASSERT_EQUAL_STRING("Input: abc", lines[0]);
    TEST_ASSERT_EQUAL_STRING("SHA-256:", lines[1]);
    TEST_ASSERT_EQUAL_size_t(36, strlen(lines[2]));
    char joined[80];
    (void)snprintf(joined, sizeof joined, "%s%s", lines[2], lines[3]);
    TEST_ASSERT_EQUAL_STRING("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
                             joined);

    n = cv_format_lines(CV_SHA512, "abc", NULL, 0, 48, lines);
    TEST_ASSERT_EQUAL_size_t(5, n);
    TEST_ASSERT_EQUAL_STRING("SHA-512:", lines[1]);
    char joined512[160];
    (void)snprintf(joined512, sizeof joined512, "%s%s%s", lines[2], lines[3], lines[4]);
    TEST_ASSERT_EQUAL_STRING(
        "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
        "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
        joined512);

    n = cv_format_lines(CV_MD5, "abc", NULL, 0, 36, lines);
    TEST_ASSERT_EQUAL_STRING("MD5 (legacy):", lines[1]);
    TEST_ASSERT_EQUAL_STRING("legacy checksum, not security", lines[n - 1]);

    n = cv_format_lines(CV_B64_ENCODE, "hello", NULL, 0, 36, lines);
    TEST_ASSERT_EQUAL_STRING("Base64:", lines[1]);
    TEST_ASSERT_EQUAL_STRING("aGVsbG8=", lines[2]);

    n = cv_format_lines(CV_B64_DECODE, "aGVsbG8=", NULL, 0, 36, lines);
    TEST_ASSERT_EQUAL_STRING("Decoded: hello", lines[1]);
    TEST_ASSERT_EQUAL_STRING("Bytes: 5", lines[2]);

    n = cv_format_lines(CV_B64_DECODE, "!!", NULL, 0, 36, lines);
    TEST_ASSERT_EQUAL_STRING("error: invalid base64", lines[1]);

    n = cv_format_lines(CV_HEX_ENCODE, "hi", NULL, 0, 36, lines);
    TEST_ASSERT_EQUAL_STRING("HEX: 6869", lines[1]);

    n = cv_format_lines(CV_HEX_DECODE, "6869", NULL, 0, 36, lines);
    TEST_ASSERT_EQUAL_STRING("ASCII: hi", lines[1]);
    TEST_ASSERT_EQUAL_STRING("Bytes: 2", lines[2]);

    n = cv_format_lines(CV_HEX_DECODE, "68z", NULL, 0, 36, lines);
    TEST_ASSERT_EQUAL_STRING("error: invalid hex", lines[1]);

    uint8_t rnd[CV_RANDOM_BYTES];
    for (size_t i = 0; i < sizeof rnd; i++) {
        rnd[i] = (uint8_t)i;
    }
    n = cv_format_lines(CV_RANDOM, "", rnd, sizeof rnd, 36, lines);
    TEST_ASSERT_EQUAL_STRING("Random bytes (platform RNG):", lines[0]);
    TEST_ASSERT_EQUAL_STRING("000102030405060708090A0B0C0D0E0F", lines[1]);
    TEST_ASSERT_EQUAL_STRING("Bytes: 16", lines[2]);
    n = cv_format_lines(CV_RANDOM, "", NULL, 0, 36, lines);
    TEST_ASSERT_EQUAL_STRING("error: rng unavailable", lines[0]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_sha256_vectors);
    RUN_TEST(test_sha512_vectors);
    RUN_TEST(test_md5_vectors);
    RUN_TEST(test_base64_rfc4648_vectors);
    RUN_TEST(test_hex_and_ascii);
    RUN_TEST(test_view_tools_and_lines);
    return UNITY_END();
}
