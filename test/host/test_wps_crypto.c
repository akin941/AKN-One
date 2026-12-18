/*
 * test_wps_crypto.c — WPS crypto primitives (wps_crypto.h, TASKS.md
 * AKN-0028, ADR-0081): FIPS 197 AES KAT, FIPS 180-4 SHA-256 KAT, RFC 4231
 * HMAC-SHA256 KAT, KDF/key derivation/PSK/E-Hash/Authenticator/Key Wrap Auth
 * vectors (independent Python reference), Encrypted Settings round-trip and
 * rejection cases. Host-only.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "wps_crypto.h"

void setUp(void) {}
void tearDown(void) {}

static void test_sha256_and_hmac_kat(void)
{
    /* FIPS 180-4: SHA-256("abc"). */
    static const uint8_t abc_sha[32] = {
        0xbau, 0x78u, 0x16u, 0xbfu, 0x8fu, 0x01u, 0xcfu, 0xeau, 0x41u, 0x41u, 0x40u,
        0xdeu, 0x5du, 0xaeu, 0x22u, 0x23u, 0xb0u, 0x03u, 0x61u, 0xa3u, 0x96u, 0x17u,
        0x7au, 0x9cu, 0xb4u, 0x10u, 0xffu, 0x61u, 0xf2u, 0x00u, 0x15u, 0xadu};
    uint8_t out[WPS_SHA256_LEN];
    wps_sha256((const uint8_t *)"abc", 3u, out);
    TEST_ASSERT_EQUAL_MEMORY(abc_sha, out, sizeof out);

    /* Empty message: e3b0c442... */
    static const uint8_t empty_sha[32] = {
        0xe3u, 0xb0u, 0xc4u, 0x42u, 0x98u, 0xfcu, 0x1cu, 0x14u, 0x9au, 0xfbu, 0xf4u,
        0xc8u, 0x99u, 0x6fu, 0xb9u, 0x24u, 0x27u, 0xaeu, 0x41u, 0xe4u, 0x64u, 0x9bu,
        0x93u, 0x4cu, 0xa4u, 0x95u, 0x99u, 0x1bu, 0x78u, 0x52u, 0xb8u, 0x55u};
    wps_sha256(NULL, 0u, out);
    TEST_ASSERT_EQUAL_MEMORY(empty_sha, out, sizeof out);

    /* RFC 4231 test case 1: key = 20x 0x0b, data = "Hi There". */
    uint8_t key[20];
    memset(key, 0x0bu, sizeof key);
    static const uint8_t hmac1[32] = {
        0xb0u, 0x34u, 0x4cu, 0x61u, 0xd8u, 0xdbu, 0x38u, 0x53u, 0x5cu, 0xa8u, 0xafu,
        0xceu, 0xafu, 0x0bu, 0xf1u, 0x2bu, 0x88u, 0x1du, 0xc2u, 0x00u, 0xc9u, 0x83u,
        0x3du, 0xa7u, 0x26u, 0xe9u, 0x37u, 0x6cu, 0x2eu, 0x32u, 0xcfu, 0xf7u};
    wps_hmac_sha256(key, sizeof key, (const uint8_t *)"Hi There", 8u, out);
    TEST_ASSERT_EQUAL_MEMORY(hmac1, out, sizeof out);

    /* Vector concatenation matches the single-buffer HMAC. */
    const uint8_t *parts[2] = {(const uint8_t *)"Hi ", (const uint8_t *)"There"};
    size_t lens[2] = {3u, 5u};
    uint8_t out2[WPS_SHA256_LEN];
    wps_hmac_sha256_vector(key, sizeof key, parts, lens, 2u, out2);
    TEST_ASSERT_EQUAL_MEMORY(hmac1, out2, sizeof out2);

    /* Long key (> 64 octets) hashes the key first (RFC 2104). */
    uint8_t long_key[100];
    memset(long_key, 0xaau, sizeof long_key);
    uint8_t key_hash[32];
    wps_sha256(long_key, sizeof long_key, key_hash);
    wps_hmac_sha256(long_key, sizeof long_key, (const uint8_t *)"x", 1u, out);
    wps_hmac_sha256(key_hash, sizeof key_hash, (const uint8_t *)"x", 1u, out2);
    TEST_ASSERT_EQUAL_MEMORY(out, out2, sizeof out);
}

static void test_aes128_kat_and_cbc(void)
{
    /* FIPS 197 Appendix C.1 AES-128. */
    static const uint8_t key[16] = {0x00u, 0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x06u,
                                    0x07u, 0x08u, 0x09u, 0x0au, 0x0bu, 0x0cu, 0x0du,
                                    0x0eu, 0x0fu};
    static const uint8_t pt[16] = {0x00u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u,
                                   0x77u, 0x88u, 0x99u, 0xaau, 0xbbu, 0xccu, 0xddu,
                                   0xeeu, 0xffu};
    static const uint8_t ct[16] = {0x69u, 0xc4u, 0xe0u, 0xd8u, 0x6au, 0x7bu, 0x04u,
                                   0x30u, 0xd8u, 0xcdu, 0xb7u, 0x80u, 0x70u, 0xb4u,
                                   0xc5u, 0x5au};
    uint8_t out[16];
    wps_aes128_encrypt_block(key, pt, out);
    TEST_ASSERT_EQUAL_MEMORY(ct, out, sizeof out);
    uint8_t back[16];
    wps_aes128_decrypt_block(key, ct, back);
    TEST_ASSERT_EQUAL_MEMORY(pt, back, sizeof back);

    /* NIST SP 800-38A CBC-AES128 Encrypt one block. */
    static const uint8_t cbc_key[16] = {0x2bu, 0x7eu, 0x15u, 0x16u, 0x28u, 0xaeu, 0xd2u,
                                        0xa6u, 0xabu, 0xf7u, 0x15u, 0x88u, 0x09u, 0xcfu,
                                        0x4fu, 0x3cu};
    static const uint8_t iv[16] = {0x00u, 0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x06u,
                                   0x07u, 0x08u, 0x09u, 0x0au, 0x0bu, 0x0cu, 0x0du,
                                   0x0eu, 0x0fu};
    static const uint8_t cbc_pt[16] = {0x6bu, 0xc1u, 0xbeu, 0xe2u, 0x2eu, 0x40u, 0x9fu,
                                       0x96u, 0xe9u, 0x3du, 0x7eu, 0x11u, 0x73u, 0x93u,
                                       0x17u, 0x2au};
    static const uint8_t cbc_ct[16] = {0x76u, 0x49u, 0xabu, 0xacu, 0x81u, 0x19u, 0xb2u,
                                       0x46u, 0xceu, 0xe9u, 0x8eu, 0x9bu, 0x12u, 0xe9u,
                                       0x19u, 0x7du};
    uint8_t c[16];
    TEST_ASSERT_TRUE(wps_aes128_cbc_encrypt(cbc_key, iv, cbc_pt, c, 16u));
    TEST_ASSERT_EQUAL_MEMORY(cbc_ct, c, sizeof c);
    uint8_t p[16];
    TEST_ASSERT_TRUE(wps_aes128_cbc_decrypt(cbc_key, iv, cbc_ct, p, 16u));
    TEST_ASSERT_EQUAL_MEMORY(cbc_pt, p, sizeof p);

    TEST_ASSERT_FALSE(wps_aes128_cbc_encrypt(cbc_key, iv, cbc_pt, c, 15u));
    TEST_ASSERT_FALSE(wps_aes128_cbc_decrypt(NULL, iv, cbc_ct, p, 16u));

    /* Multi-block round-trip and aliasing. */
    uint8_t buf[48];
    for (size_t i = 0u; i < sizeof buf; i++) {
        buf[i] = (uint8_t)(i * 3u + 1u);
    }
    uint8_t enc[48];
    TEST_ASSERT_TRUE(wps_aes128_cbc_encrypt(cbc_key, iv, buf, enc, sizeof buf));
    TEST_ASSERT_TRUE(wps_aes128_cbc_decrypt(cbc_key, iv, enc, enc, sizeof enc));
    TEST_ASSERT_EQUAL_MEMORY(buf, enc, sizeof buf);
}

static const uint8_t k_dh_shared[WPS_DH_SHARED_LEN] = {
    0x03u, 0x08u, 0x0du, 0x12u, 0x17u, 0x1cu, 0x21u, 0x26u, 0x2bu, 0x30u, 0x35u, 0x3au,
    0x3fu, 0x44u, 0x49u, 0x4eu, 0x53u, 0x58u, 0x5du, 0x62u, 0x67u, 0x6cu, 0x71u, 0x76u,
    0x7bu, 0x80u, 0x85u, 0x8au, 0x8fu, 0x94u, 0x99u, 0x9eu, 0xa3u, 0xa8u, 0xadu, 0xb2u,
    0xb7u, 0xbcu, 0xc1u, 0xc6u, 0xcbu, 0xd0u, 0xd5u, 0xdau, 0xdfu, 0xe4u, 0xe9u, 0xeeu,
    0xf3u, 0xf8u, 0xfdu, 0x02u, 0x07u, 0x0cu, 0x11u, 0x16u, 0x1bu, 0x20u, 0x25u, 0x2au,
    0x2fu, 0x34u, 0x39u, 0x3eu, 0x43u, 0x48u, 0x4du, 0x52u, 0x57u, 0x5cu, 0x61u, 0x66u,
    0x6bu, 0x70u, 0x75u, 0x7au, 0x7fu, 0x84u, 0x89u, 0x8eu, 0x93u, 0x98u, 0x9du, 0xa2u,
    0xa7u, 0xacu, 0xb1u, 0xb6u, 0xbbu, 0xc0u, 0xc5u, 0xcau, 0xcfu, 0xd4u, 0xd9u, 0xdeu,
    0xe3u, 0xe8u, 0xedu, 0xf2u, 0xf7u, 0xfcu, 0x01u, 0x06u, 0x0bu, 0x10u, 0x15u, 0x1au,
    0x1fu, 0x24u, 0x29u, 0x2eu, 0x33u, 0x38u, 0x3du, 0x42u, 0x47u, 0x4cu, 0x51u, 0x56u,
    0x5bu, 0x60u, 0x65u, 0x6au, 0x6fu, 0x74u, 0x79u, 0x7eu, 0x83u, 0x88u, 0x8du, 0x92u,
    0x97u, 0x9cu, 0xa1u, 0xa6u, 0xabu, 0xb0u, 0xb5u, 0xbau, 0xbfu, 0xc4u, 0xc9u, 0xceu,
    0xd3u, 0xd8u, 0xddu, 0xe2u, 0xe7u, 0xecu, 0xf1u, 0xf6u, 0xfbu, 0x00u, 0x05u, 0x0au,
    0x0fu, 0x14u, 0x19u, 0x1eu, 0x23u, 0x28u, 0x2du, 0x32u, 0x37u, 0x3cu, 0x41u, 0x46u,
    0x4bu, 0x50u, 0x55u, 0x5au, 0x5fu, 0x64u, 0x69u, 0x6eu, 0x73u, 0x78u, 0x7du, 0x82u,
    0x87u, 0x8cu, 0x91u, 0x96u, 0x9bu, 0xa0u, 0xa5u, 0xaau, 0xafu, 0xb4u, 0xb9u, 0xbeu};
static const uint8_t k_nonce_e[16] = {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x15u, 0x16u,
                                      0x17u, 0x18u, 0x19u, 0x1au, 0x1bu, 0x1cu, 0x1du,
                                      0x1eu, 0x1fu};
static const uint8_t k_mac_e[6] = {0x02u, 0x00u, 0x00u, 0x00u, 0x00u, 0x01u};
static const uint8_t k_nonce_r[16] = {0x20u, 0x21u, 0x22u, 0x23u, 0x24u, 0x25u, 0x26u,
                                      0x27u, 0x28u, 0x29u, 0x2au, 0x2bu, 0x2cu, 0x2du,
                                      0x2eu, 0x2fu};
static const uint8_t k_authkey[32] = {
    0x5du, 0x58u, 0x41u, 0xd6u, 0x04u, 0x92u, 0x06u, 0xf3u, 0x0eu, 0xeau, 0x2fu,
    0x06u, 0xe6u, 0xa6u, 0x19u, 0xf8u, 0x72u, 0x86u, 0x49u, 0xe2u, 0x56u, 0x13u,
    0x57u, 0xdfu, 0xafu, 0x3eu, 0xd9u, 0x79u, 0x47u, 0x8cu, 0x6fu, 0x84u};
static const uint8_t k_kwk[16] = {0x3cu, 0x16u, 0xbbu, 0xedu, 0x7fu, 0x7cu, 0x72u,
                                  0x64u, 0x75u, 0x2au, 0xeau, 0x15u, 0x27u, 0xddu,
                                  0x60u, 0x26u};

static void test_kdf_and_keys_vector(void)
{
    static const uint8_t want_emsk[32] = {
        0xb4u, 0xb1u, 0x22u, 0x1eu, 0x2eu, 0x6fu, 0x0au, 0x89u, 0x55u, 0x04u, 0x3cu,
        0xfdu, 0xf5u, 0x2eu, 0x86u, 0x53u, 0x6bu, 0x68u, 0xe6u, 0x87u, 0xf3u, 0x70u,
        0x9cu, 0x09u, 0x82u, 0x96u, 0xacu, 0xc3u, 0x85u, 0xf6u, 0xa7u, 0xdbu};
    wps_session_keys_t keys;
    TEST_ASSERT_TRUE(akn_wps_derive_keys(k_dh_shared, k_nonce_e, k_mac_e, k_nonce_r, &keys));
    TEST_ASSERT_EQUAL_MEMORY(k_authkey, keys.authkey, sizeof k_authkey);
    TEST_ASSERT_EQUAL_MEMORY(k_kwk, keys.keywrapkey, sizeof k_kwk);
    TEST_ASSERT_EQUAL_MEMORY(want_emsk, keys.emsk, sizeof want_emsk);

    /* KDF truncation vector (68 octets, label "label"). */
    static const uint8_t want_kdf68[68] = {
        0x6fu, 0xc6u, 0x94u, 0x83u, 0xd2u, 0x9fu, 0x17u, 0x7fu, 0xe7u, 0xb5u, 0xe4u,
        0xfcu, 0xb6u, 0xe0u, 0xe1u, 0x45u, 0x97u, 0xbau, 0xfdu, 0x09u, 0xcfu, 0x7cu,
        0xadu, 0x55u, 0xc0u, 0x14u, 0x80u, 0x89u, 0xb5u, 0xb6u, 0xa4u, 0x08u, 0xdfu,
        0xe8u, 0xd3u, 0x51u, 0xefu, 0x21u, 0x25u, 0xf2u, 0xe3u, 0x56u, 0x33u, 0xe4u,
        0xd7u, 0x20u, 0x70u, 0xa7u, 0xb6u, 0x81u, 0x1bu, 0xeau, 0xbbu, 0xf8u, 0x09u,
        0x5cu, 0xd5u, 0x50u, 0x44u, 0xeeu, 0xfdu, 0xbdu, 0x14u, 0x0cu, 0x2du, 0x12u,
        0x4au, 0x9cu};
    uint8_t out[68];
    TEST_ASSERT_TRUE(akn_wps_kdf(k_authkey, (const uint8_t *)"label", 5u, out, sizeof out));
    TEST_ASSERT_EQUAL_MEMORY(want_kdf68, out, sizeof out);
    TEST_ASSERT_FALSE(akn_wps_kdf(NULL, (const uint8_t *)"x", 1u, out, 4u));
    TEST_ASSERT_FALSE(akn_wps_kdf(k_authkey, NULL, 1u, out, 4u));
    TEST_ASSERT_FALSE(akn_wps_derive_keys(NULL, k_nonce_e, k_mac_e, k_nonce_r, &keys));
}

static void test_psk_hash_authenticator_vectors(void)
{
    uint8_t psk1[WPS_PSK_LEN];
    uint8_t psk2[WPS_PSK_LEN];
    static const uint8_t want_psk1[16] = {0xbau, 0xf8u, 0x8cu, 0xa6u, 0xf2u, 0x2du,
                                          0xa9u, 0x69u, 0x00u, 0x94u, 0x5au, 0x59u,
                                          0x3fu, 0x74u, 0x1cu, 0xdau};
    static const uint8_t want_psk2[16] = {0xe3u, 0x2eu, 0x74u, 0x1fu, 0x7au, 0xafu,
                                          0x64u, 0x16u, 0x47u, 0x05u, 0xebu, 0x9bu,
                                          0x7fu, 0xa0u, 0x25u, 0xedu};
    TEST_ASSERT_TRUE(akn_wps_derive_psk(k_authkey, (const uint8_t *)"12345670", 8u, psk1, psk2));
    TEST_ASSERT_EQUAL_MEMORY(want_psk1, psk1, sizeof want_psk1);
    TEST_ASSERT_EQUAL_MEMORY(want_psk2, psk2, sizeof want_psk2);

    uint8_t pk_e[192];
    uint8_t pk_r[192];
    for (size_t i = 0u; i < 192u; i++) {
        pk_e[i] = (uint8_t)(i * 3u + 1u);
        pk_r[i] = (uint8_t)(i * 7u + 2u);
    }
    static const uint8_t e_s1[16] = {0x30u, 0x31u, 0x32u, 0x33u, 0x34u, 0x35u, 0x36u,
                                     0x37u, 0x38u, 0x39u, 0x3au, 0x3bu, 0x3cu, 0x3du,
                                     0x3eu, 0x3fu};
    static const uint8_t want_eh1[32] = {
        0x8eu, 0x62u, 0x1bu, 0xa7u, 0xfeu, 0xf5u, 0x83u, 0x43u, 0x4cu, 0xcau, 0x9fu,
        0x21u, 0x04u, 0x5au, 0xeau, 0x1du, 0xfeu, 0x92u, 0x6fu, 0x1eu, 0x61u, 0xc5u,
        0x3cu, 0x70u, 0xc5u, 0x52u, 0x26u, 0x89u, 0xe3u, 0x66u, 0x35u, 0x69u};
    uint8_t h[32];
    TEST_ASSERT_TRUE(wps_hash(k_authkey, e_s1, psk1, pk_e, 192u, pk_r, 192u, h));
    TEST_ASSERT_EQUAL_MEMORY(want_eh1, h, sizeof want_eh1);
    TEST_ASSERT_FALSE(wps_hash(k_authkey, e_s1, psk1, NULL, 192u, pk_r, 192u, h));

    uint8_t prev[96];
    uint8_t cur[32];
    for (size_t i = 0u; i < sizeof prev; i++) {
        prev[i] = (uint8_t)i;
    }
    for (size_t i = 0u; i < sizeof cur; i++) {
        cur[i] = (uint8_t)i;
    }
    static const uint8_t want_auth[8] = {0xa7u, 0xc9u, 0x2au, 0xb2u,
                                         0x01u, 0xa1u, 0x4bu, 0xb4u};
    uint8_t auth[8];
    wps_authenticator(k_authkey, prev, sizeof prev, cur, sizeof cur, auth);
    TEST_ASSERT_EQUAL_MEMORY(want_auth, auth, sizeof want_auth);

    static const uint8_t plain[17] = {0x11u, 0x12u, 0x13u, 0x14u, 0x15u, 0x16u, 0x17u,
                                      0x18u, 0x19u, 0x1au, 0x1bu, 0x1cu, 0x1du, 0x1eu,
                                      0x1fu, 0x20u, 0x21u};
    static const uint8_t want_kwa[8] = {0xd6u, 0xb0u, 0x54u, 0xf8u,
                                        0xb2u, 0x0eu, 0x09u, 0xd5u};
    uint8_t kwa[8];
    wps_key_wrap_auth(k_kwk, plain, sizeof plain, kwa);
    TEST_ASSERT_EQUAL_MEMORY(want_kwa, kwa, sizeof want_kwa);

    TEST_ASSERT_TRUE(wps_ct_equal(want_kwa, kwa, sizeof kwa));
    kwa[0] ^= 0x01u;
    TEST_ASSERT_FALSE(wps_ct_equal(want_kwa, kwa, sizeof kwa));
    TEST_ASSERT_FALSE(wps_ct_equal(NULL, kwa, sizeof kwa));
}

static void test_encrypted_settings(void)
{
    uint8_t plain[37];
    for (size_t i = 0u; i < sizeof plain; i++) {
        plain[i] = (uint8_t)(0x80u + i);
    }
    uint8_t enc[128];
    size_t enc_len = wps_encrypt_settings(k_kwk, plain, sizeof plain, enc, sizeof enc);
    /* 37 + 0x80 = 38 -> padded to 48; plus 16-octet zero IV = 64. */
    TEST_ASSERT_EQUAL_UINT(64u, enc_len);
    static const uint8_t zero_iv[16] = {0};
    TEST_ASSERT_EQUAL_MEMORY(zero_iv, enc, 16u);

    uint8_t dec[128];
    size_t dec_len = 0u;
    TEST_ASSERT_TRUE(wps_decrypt_settings(k_kwk, enc, enc_len, dec, sizeof dec, &dec_len));
    TEST_ASSERT_EQUAL_UINT(sizeof plain, dec_len);
    TEST_ASSERT_EQUAL_MEMORY(plain, dec, sizeof plain);

    /* Exact multiple of 16 still gets a full block of WPS padding. */
    uint8_t block[16];
    memset(block, 0x55, sizeof block);
    uint8_t enc2[64];
    size_t enc2_len = wps_encrypt_settings(k_kwk, block, sizeof block, enc2, sizeof enc2);
    TEST_ASSERT_EQUAL_UINT(48u, enc2_len);
    TEST_ASSERT_TRUE(wps_decrypt_settings(k_kwk, enc2, enc2_len, dec, sizeof dec, &dec_len));
    TEST_ASSERT_EQUAL_UINT(16u, dec_len);
    TEST_ASSERT_EQUAL_MEMORY(block, dec, 16u);

    /* Wrong key, tampered ciphertext, truncated/non-block lengths rejected. */
    uint8_t bad_key[16];
    memcpy(bad_key, k_kwk, sizeof bad_key);
    bad_key[0] ^= 0x80u;
    TEST_ASSERT_FALSE(wps_decrypt_settings(bad_key, enc, enc_len, dec, sizeof dec, &dec_len));
    TEST_ASSERT_EQUAL_UINT(0u, dec_len);
    TEST_ASSERT_FALSE(wps_decrypt_settings(k_kwk, enc, 31u, dec, sizeof dec, &dec_len));
    TEST_ASSERT_FALSE(wps_decrypt_settings(k_kwk, enc, enc_len, dec, 8u, &dec_len));
    TEST_ASSERT_FALSE(wps_decrypt_settings(NULL, enc, enc_len, dec, sizeof dec, &dec_len));
    TEST_ASSERT_EQUAL_UINT(0u, wps_encrypt_settings(k_kwk, plain, sizeof plain, enc, 32u));
    TEST_ASSERT_EQUAL_UINT(0u, wps_encrypt_settings(k_kwk, NULL, 4u, enc, sizeof enc));

    /* Decoder interoperability: PKCS#5-style padding accepted. */
    uint8_t padded[32];
    memcpy(padded, plain, 16u);
    memset(&padded[16], 16, 16u);
    uint8_t pkcs_enc[64];
    memset(pkcs_enc, 0, 16u);
    TEST_ASSERT_TRUE(wps_aes128_cbc_encrypt(k_kwk, zero_iv, padded, &pkcs_enc[16], 32u));
    TEST_ASSERT_TRUE(wps_decrypt_settings(k_kwk, pkcs_enc, 48u, dec, sizeof dec, &dec_len));
    TEST_ASSERT_EQUAL_UINT(16u, dec_len);
    TEST_ASSERT_EQUAL_MEMORY(plain, dec, 16u);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_sha256_and_hmac_kat);
    RUN_TEST(test_aes128_kat_and_cbc);
    RUN_TEST(test_kdf_and_keys_vector);
    RUN_TEST(test_psk_hash_authenticator_vectors);
    RUN_TEST(test_encrypted_settings);
    return UNITY_END();
}
