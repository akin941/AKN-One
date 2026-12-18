/*
 * test_wps_dh.c — Diffie-Hellman group 5 (wps_dh.h, TASKS.md AKN-0028,
 * ADR-0081): RFC 3526 prime vectors (independent Python reference), mutual
 * shared secret equality, 192-octet zero padding, invalid peer/private
 * rejection and RNG-driven key generation. Host-only.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "wps_dh.h"

void setUp(void) {}
void tearDown(void) {}

static void hex_to_bytes(const char *hex, uint8_t *out, size_t out_len)
{
    for (size_t i = 0u; i < out_len; i++) {
        unsigned hi = (unsigned)(hex[i * 2u] <= '9' ? hex[i * 2u] - '0'
                                                     : (hex[i * 2u] | 32) - 'a' + 10);
        unsigned lo = (unsigned)(hex[i * 2u + 1u] <= '9' ? hex[i * 2u + 1u] - '0'
                                                          : (hex[i * 2u + 1u] | 32) - 'a' + 10);
        out[i] = (uint8_t)((hi << 4) | lo);
    }
}

static const char *k_x2_hex =
    "00070e151c232a31383f464d545b626970777e858c939aa1a8afb6bdc4cbd2d9e0e7eef5fc"
    "030a11181f262d343b424950575e656c737a81888f969da4abb2b9c0c7ced5dce3eaf1f8ff"
    "060d141b222930373e454c535a61686f767d848b9299a0a7aeb5bcc3cad1d8dfe6edf4fb02"
    "0910171e252c333a41484f565d646b727980878e959ca3aab1b8bfc6cdd4dbe2e9f0f7fe05"
    "0c131a21282f363d444b525960676e757c838a91989fa6adb4bbc2c9d0d7dee5ecf3fa0108"
    "0f161d242b323b";
static const char *k_pub2_hex =
    "230f2e216e4414ef83141e65b80540284281545d86c30630a6dbc5368054f321e96a4f56"
    "654948b54a83885e95798ef2483ae107e7d5f48f89271b81cad003691c5bc398691e5288"
    "771c9f00267faa3e8c85dc158c9e13ea44123654cee90e89e35099b0774c6364a407abe0"
    "2b9d8e518c19f5a31816cadc30c28d35e6cff118fed4dfaaf52a8e519882f998ed383feb"
    "997b60e6c414c4fd5a62e00dfc5c8715d76c2fcda3a89c2d79444547fda3f5648482231b"
    "c854fb302b3e0390249b2d1f";
static const char *k_shared_hex =
    "3d7e04ce542255e0a5f74a1b9a5aebdff8d06363ce095cfe911f8ade8781d124cbf13bfe"
    "04305e5729b312450ee5eec4abb87b3703b41c510f42040ea0c087676d2e6a81c0fd52a5"
    "b00dad2ba0cb51f950e7b8de07b50c59e58f10c23e2f163ce04d616599108661d00c2320"
    "5a10519f51cb44a492034565a4359bcde03d1dce63d1b2ed3c8d9c2d0bc72dab5ebdc418"
    "f068d1380275d7be4b203c41233067e86558c2fe29ffcfa39e2f6dba7ac6e97aa3a11e3f"
    "6bdd0ddbf56d6301cba35b54";

static void test_group5_vectors(void)
{
    uint8_t two[WPS_DH_PRIV_LEN];
    memset(two, 0, sizeof two);
    two[WPS_DH_PRIV_LEN - 1u] = 0x02u;
    uint8_t pub[WPS_DH_PUBKEY_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_public_key(two, pub));
    /* g^2 mod p = 4, big-endian zero-padded to 192 octets. */
    for (size_t i = 0u; i < WPS_DH_PUBKEY_LEN - 1u; i++) {
        TEST_ASSERT_EQUAL_HEX8(0u, pub[i]);
    }
    TEST_ASSERT_EQUAL_HEX8(0x04u, pub[WPS_DH_PUBKEY_LEN - 1u]);

    uint8_t x2[WPS_DH_PRIV_LEN];
    uint8_t want_pub2[WPS_DH_PUBKEY_LEN];
    uint8_t want_shared[WPS_DH_PUBKEY_LEN];
    hex_to_bytes(k_x2_hex, x2, sizeof x2);
    hex_to_bytes(k_pub2_hex, want_pub2, sizeof want_pub2);
    hex_to_bytes(k_shared_hex, want_shared, sizeof want_shared);

    uint8_t pub2[WPS_DH_PUBKEY_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_public_key(x2, pub2));
    TEST_ASSERT_EQUAL_MEMORY(want_pub2, pub2, sizeof pub2);

    uint8_t shared_a[WPS_DH_PUBKEY_LEN];
    uint8_t shared_b[WPS_DH_PUBKEY_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_compute_shared(x2, pub, shared_a));
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_compute_shared(two, pub2, shared_b));
    TEST_ASSERT_EQUAL_MEMORY(want_shared, shared_a, sizeof want_shared);
    TEST_ASSERT_EQUAL_MEMORY(shared_a, shared_b, sizeof shared_a);

    TEST_ASSERT_TRUE(wps_dh_public_key_valid(pub));
    TEST_ASSERT_TRUE(wps_dh_public_key_valid(pub2));
    TEST_ASSERT_FALSE(wps_dh_public_key_valid(NULL));
}

static void test_rejects_bad_scalars(void)
{
    uint8_t zero[WPS_DH_PRIV_LEN];
    uint8_t one[WPS_DH_PRIV_LEN];
    uint8_t p_minus_1[WPS_DH_PRIV_LEN];
    uint8_t p_val[WPS_DH_PRIV_LEN];
    uint8_t out[WPS_DH_PUBKEY_LEN];
    uint8_t priv[WPS_DH_PRIV_LEN];
    memset(zero, 0, sizeof zero);
    memset(one, 0, sizeof one);
    one[WPS_DH_PRIV_LEN - 1u] = 1u;
    /* RFC 3526 §2 prime, big-endian. */
    static const uint8_t prime[192] = {
        0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xC9u, 0x0Fu, 0xDAu,
        0xA2u, 0x21u, 0x68u, 0xC2u, 0x34u, 0xC4u, 0xC6u, 0x62u, 0x8Bu, 0x80u, 0xDCu,
        0x1Cu, 0xD1u, 0x29u, 0x02u, 0x4Eu, 0x08u, 0x8Au, 0x67u, 0xCCu, 0x74u, 0x02u,
        0x0Bu, 0xBEu, 0xA6u, 0x3Bu, 0x13u, 0x9Bu, 0x22u, 0x51u, 0x4Au, 0x08u, 0x79u,
        0x8Eu, 0x34u, 0x04u, 0xDDu, 0xEFu, 0x95u, 0x19u, 0xB3u, 0xCDu, 0x3Au, 0x43u,
        0x1Bu, 0x30u, 0x2Bu, 0x0Au, 0x6Du, 0xF2u, 0x5Fu, 0x14u, 0x37u, 0x4Fu, 0xE1u,
        0x35u, 0x6Du, 0x6Du, 0x51u, 0xC2u, 0x45u, 0xE4u, 0x85u, 0xB5u, 0x76u, 0x62u,
        0x5Eu, 0x7Eu, 0xC6u, 0xF4u, 0x4Cu, 0x42u, 0xE9u, 0xA6u, 0x37u, 0xEDu, 0x6Bu,
        0x0Bu, 0xFFu, 0x5Cu, 0xB6u, 0xF4u, 0x06u, 0xB7u, 0xEDu, 0xEEu, 0x38u, 0x6Bu,
        0xFBu, 0x5Au, 0x89u, 0x9Fu, 0xA5u, 0xAEu, 0x9Fu, 0x24u, 0x11u, 0x7Cu, 0x4Bu,
        0x1Fu, 0xE6u, 0x49u, 0x28u, 0x66u, 0x51u, 0xECu, 0xE4u, 0x5Bu, 0x3Du, 0xC2u,
        0x00u, 0x7Cu, 0xB8u, 0xA1u, 0x63u, 0xBFu, 0x05u, 0x98u, 0xDAu, 0x48u, 0x36u,
        0x1Cu, 0x55u, 0xD3u, 0x9Au, 0x69u, 0x16u, 0x3Fu, 0xA8u, 0xFDu, 0x24u, 0xCFu,
        0x5Fu, 0x83u, 0x65u, 0x5Du, 0x23u, 0xDCu, 0xA3u, 0xADu, 0x96u, 0x1Cu, 0x62u,
        0xF3u, 0x56u, 0x20u, 0x85u, 0x52u, 0xBBu, 0x9Eu, 0xD5u, 0x29u, 0x07u, 0x70u,
        0x96u, 0x96u, 0x6Du, 0x67u, 0x0Cu, 0x35u, 0x4Eu, 0x4Au, 0xBCu, 0x98u, 0x04u,
        0xF1u, 0x74u, 0x6Cu, 0x08u, 0xCAu, 0x23u, 0x73u, 0x27u, 0xFFu, 0xFFu, 0xFFu,
        0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};
    memcpy(p_val, prime, sizeof p_val);
    memcpy(p_minus_1, prime, sizeof p_minus_1);
    p_minus_1[WPS_DH_PRIV_LEN - 1u] = 0xFEu;

    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_public_key(zero, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_public_key(one, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_public_key(p_minus_1, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_public_key(p_val, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_public_key(NULL, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_public_key(one, NULL));

    uint8_t two[WPS_DH_PRIV_LEN];
    memset(two, 0, sizeof two);
    two[WPS_DH_PRIV_LEN - 1u] = 2u;
    uint8_t pub[WPS_DH_PUBKEY_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_public_key(two, pub));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_compute_shared(two, zero, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_compute_shared(two, one, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_compute_shared(two, p_minus_1, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_compute_shared(two, p_val, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_compute_shared(zero, pub, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_compute_shared(NULL, pub, out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_dh_compute_shared(two, pub, NULL));

    TEST_ASSERT_FALSE(wps_dh_public_key_valid(zero));
    TEST_ASSERT_FALSE(wps_dh_public_key_valid(one));
    TEST_ASSERT_FALSE(wps_dh_public_key_valid(p_minus_1));
    TEST_ASSERT_FALSE(wps_dh_public_key_valid(p_val));
    (void)priv;
}

typedef struct {
    uint32_t calls;
    bool fail;
} rng_state_t;

static bool test_rng(void *ctx, uint8_t *out, size_t len)
{
    rng_state_t *st = (rng_state_t *)ctx;
    st->calls++;
    if (st->fail) {
        return false;
    }
    if (st->calls == 1u) {
        /* First draw is "short" (top 64 octets all zero): must be rejected. */
        memset(out, 0, len);
        out[len - 1u] = 0x02u;
        return true;
    }
    for (size_t i = 0u; i < len; i++) {
        out[i] = (uint8_t)(0x20u + i * 7u + (uint8_t)st->calls * 13u);
    }
    out[0] = 0x7Au;
    return true;
}

static void test_keypair_generation(void)
{
    rng_state_t st = {0u, false};
    uint8_t priv1[WPS_DH_PRIV_LEN];
    uint8_t pub1[WPS_DH_PUBKEY_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_generate_keypair(test_rng, &st, priv1, pub1));
    TEST_ASSERT_EQUAL_UINT32(2u, st.calls); /* retried the short scalar */
    TEST_ASSERT_EQUAL_HEX8(0x7Au, priv1[0]);
    uint8_t expect_pub[WPS_DH_PUBKEY_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_public_key(priv1, expect_pub));
    TEST_ASSERT_EQUAL_MEMORY(expect_pub, pub1, sizeof pub1);

    uint8_t priv2[WPS_DH_PRIV_LEN];
    uint8_t pub2[WPS_DH_PUBKEY_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_generate_keypair(test_rng, &st, priv2, pub2));
    uint8_t s1[WPS_DH_PUBKEY_LEN];
    uint8_t s2[WPS_DH_PUBKEY_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_compute_shared(priv1, pub2, s1));
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_compute_shared(priv2, pub1, s2));
    TEST_ASSERT_EQUAL_MEMORY(s1, s2, sizeof s1);

    rng_state_t failing = {0u, true};
    TEST_ASSERT_EQUAL(AKN_ERR_IO, wps_dh_generate_keypair(test_rng, &failing, priv1, pub1));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_dh_generate_keypair(NULL, &st, priv1, pub1));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_dh_generate_keypair(test_rng, &st, NULL, pub1));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_dh_generate_keypair(test_rng, &st, priv1, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_group5_vectors);
    RUN_TEST(test_rejects_bad_scalars);
    RUN_TEST(test_keypair_generation);
    return UNITY_END();
}
