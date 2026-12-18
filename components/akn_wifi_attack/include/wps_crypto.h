/*
 * wps_crypto.h — pure self-contained WPS crypto primitives (TASKS.md
 * AKN-0028, ADR-0081). No ESP-IDF header, no heap, no global state: SHA-256,
 * HMAC-SHA256, AES-128 (FIPS 197) with CBC, the WPS key derivation function,
 * AuthKey/KeyWrapKey/EMSK derivation, split-PIN PSK derivation, E-Hash/
 * R-Hash, Authenticator/Key Wrap Authenticator truncation and Encrypted
 * Settings encryption/decryption.
 *
 * The implementations follow FIPS 180-4 (SHA-256), RFC 2104 / RFC 4231
 * (HMAC-SHA256), FIPS 197 (AES-128), RFC 3526 §2 (the caller supplies the
 * DH group 5 shared secret; see wps_dh.h) and the Wi-Fi Simple Config
 * registration protocol as implemented by hostap/reaver (BSD reference; the
 * code here is an independent clean implementation, not copied).
 *
 * Key layout (WSC):
 *   DHKey  = SHA-256(g^AB mod p)                (192-octet shared secret)
 *   KDK    = HMAC-SHA256(DHKey, N1 || MAC_E || N2)
 *   keys   = KDF(KDK, "Wi-Fi Easy and Secure Key Derivation", 80)
 *          = AuthKey(32) || KeyWrapKey(16) || EMSK(32)
 *   PSK1   = HMAC-SHA256(AuthKey, PIN first half)[0..16)
 *   PSK2   = HMAC-SHA256(AuthKey, PIN second half)[0..16)
 *   E-Hash = HMAC-SHA256(AuthKey, E-SNonce || PSK || PK_E || PK_R)
 *   Authenticator = HMAC-SHA256(AuthKey, PreviousMessage || CurrentMsgPrefix)[0..8)
 *   KeyWrapAuth   = HMAC-SHA256(KeyWrapKey, PlainSettingsBeforeKWA)[0..8)
 *   EncryptedSettings = AES-128-CBC(KeyWrapKey, IV=0, plaintext || WPS padding)
 * WPS padding appends 0x80 then zero octets to a 16-octet boundary; the
 * decoder also accepts PKCS#5-style repeated pad bytes for interoperability.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WPS_SHA256_LEN          32u
#define WPS_HMAC_LEN            32u
#define WPS_AES_BLOCK_LEN       16u
#define WPS_AES_KEY_LEN         16u
#define WPS_AUTHKEY_LEN         32u
#define WPS_KEYWRAPKEY_LEN      16u
#define WPS_EMSK_LEN            32u
#define WPS_PSK_LEN             16u
#define WPS_SECRET_NONCE_LEN    16u
#define WPS_AUTHENTICATOR_LEN   8u
#define WPS_KWA_LEN             8u
#define WPS_DH_SHARED_LEN       192u
#define WPS_KDF_OUT_LEN         (WPS_AUTHKEY_LEN + WPS_KEYWRAPKEY_LEN + WPS_EMSK_LEN)

/* The WSC KDF label (36 octets, not NUL-terminated on the wire). */
#define WPS_KDF_LABEL "Wi-Fi Easy and Secure Key Derivation"
#define WPS_KDF_LABEL_LEN 36u

/* Leaf sizes for one-shot primitives. */
void wps_sha256(const uint8_t *data, size_t len, uint8_t out[WPS_SHA256_LEN]);

/* HMAC-SHA256 over a single buffer. */
void wps_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *data, size_t len,
                     uint8_t out[WPS_HMAC_LEN]);

/* HMAC-SHA256 over a concatenation of `nparts` buffers (NULL/0 lengths allowed). */
void wps_hmac_sha256_vector(const uint8_t *key, size_t key_len,
                            const uint8_t *const parts[], const size_t lens[], size_t nparts,
                            uint8_t out[WPS_HMAC_LEN]);

/* Raw AES-128 single block (FIPS 197). NULL pointers are ignored. */
void wps_aes128_encrypt_block(const uint8_t key[WPS_AES_KEY_LEN],
                              const uint8_t in[WPS_AES_BLOCK_LEN],
                              uint8_t out[WPS_AES_BLOCK_LEN]);
void wps_aes128_decrypt_block(const uint8_t key[WPS_AES_KEY_LEN],
                              const uint8_t in[WPS_AES_BLOCK_LEN],
                              uint8_t out[WPS_AES_BLOCK_LEN]);

/*
 * AES-128-CBC over whole blocks (len multiple of 16, in/out may alias).
 * Returns false for NULL pointers, a NULL IV or a length not a multiple of 16.
 */
bool wps_aes128_cbc_encrypt(const uint8_t key[WPS_AES_KEY_LEN],
                            const uint8_t iv[WPS_AES_BLOCK_LEN], const uint8_t *in,
                            uint8_t *out, size_t len);
bool wps_aes128_cbc_decrypt(const uint8_t key[WPS_AES_KEY_LEN],
                            const uint8_t iv[WPS_AES_BLOCK_LEN], const uint8_t *in,
                            uint8_t *out, size_t len);

/*
 * WSC KDF: for i = 1..ceil(out_len/32),
 *   block_i = HMAC-SHA256(key[0..32), BE32(i) || label || BE32(out_len * 8))
 * and the result is the concatenation truncated to out_len. Returns false for
 * NULL key/out, out_len == 0 or label NULL with label_len != 0.
 */
bool akn_wps_kdf(const uint8_t key[WPS_SHA256_LEN], const uint8_t *label, size_t label_len,
             uint8_t *out, size_t out_len);

typedef struct {
    uint8_t authkey[WPS_AUTHKEY_LEN];
    uint8_t keywrapkey[WPS_KEYWRAPKEY_LEN];
    uint8_t emsk[WPS_EMSK_LEN];
} wps_session_keys_t;

/*
 * Derive DHKey = SHA-256(dh_shared[192]), KDK = HMAC(DHKey, N1 || MAC_E || N2)
 * and KDF(KDK) -> AuthKey/KeyWrapKey/EMSK. NULL pointers are ignored and leave
 * out zeroed; returns false on bad input.
 */
bool akn_wps_derive_keys(const uint8_t dh_shared[WPS_DH_SHARED_LEN],
                     const uint8_t nonce_e[16], const uint8_t mac_e[6],
                     const uint8_t nonce_r[16], wps_session_keys_t *out);

/*
 * Split the device password (8-digit PIN: 4 + 4; general length splits
 * (len+1)/2 and len/2 as in hostap) and derive PSK1/PSK2 as the first 16
 * octets of HMAC-SHA256(AuthKey, half). Returns false for NULL pointers or
 * len == 0.
 */
bool akn_wps_derive_psk(const uint8_t authkey[WPS_AUTHKEY_LEN], const uint8_t *dev_password,
                    size_t len, uint8_t psk1[WPS_PSK_LEN], uint8_t psk2[WPS_PSK_LEN]);

/*
 * E-Hash1/2 and R-Hash1/2:
 *   HMAC-SHA256(AuthKey, snonce[16] || psk[16] || pk_e[pk_e_len] || pk_r[pk_r_len])
 * Returns false for NULL pointers or zero public-key lengths.
 */
bool wps_hash(const uint8_t authkey[WPS_AUTHKEY_LEN],
              const uint8_t snonce[WPS_SECRET_NONCE_LEN], const uint8_t psk[WPS_PSK_LEN],
              const uint8_t *pk_e, size_t pk_e_len, const uint8_t *pk_r, size_t pk_r_len,
              uint8_t out[WPS_SHA256_LEN]);

/*
 * WPS Authenticator = first 8 octets of
 * HMAC-SHA256(AuthKey, prev[prev_len] || msg[msg_len]).
 */
void wps_authenticator(const uint8_t authkey[WPS_AUTHKEY_LEN], const uint8_t *prev,
                       size_t prev_len, const uint8_t *msg, size_t msg_len,
                       uint8_t out[WPS_AUTHENTICATOR_LEN]);

/* Key Wrap Authenticator = first 8 octets of HMAC-SHA256(KeyWrapKey, plain). */
void wps_key_wrap_auth(const uint8_t keywrapkey[WPS_KEYWRAPKEY_LEN], const uint8_t *plain,
                       size_t plain_len, uint8_t out[WPS_KWA_LEN]);

/* Constant-time comparison of two equally sized buffers (false on NULL/diff). */
bool wps_ct_equal(const uint8_t *a, const uint8_t *b, size_t len);

/*
 * Encrypt plain WSC attributes into the Encrypted Settings blob layout:
 *   16-octet zero IV || AES-128-CBC(KeyWrapKey, IV=0, plain || padding)
 * Padding is 0x80 followed by zero octets to the next 16-octet boundary
 * (always at least one padding octet). Returns total blob length, or 0 on
 * NULL/insufficient capacity/overflow.
 */
size_t wps_encrypt_settings(const uint8_t keywrapkey[WPS_KEYWRAPKEY_LEN],
                            const uint8_t *plain, size_t plain_len, uint8_t *out,
                            size_t cap);

/*
 * Decrypt an Encrypted Settings blob (rejects non-multiple-of-16 and
 * < 32 octets), strips WPS 0x80-0x00 padding (or PKCS#5-style padding),
 * writes the plaintext attributes to out and its length to *out_len.
 * Returns false on any malformed blob or insufficient capacity.
 */
bool wps_decrypt_settings(const uint8_t keywrapkey[WPS_KEYWRAPKEY_LEN],
                          const uint8_t *encr, size_t encr_len, uint8_t *out, size_t cap,
                          size_t *out_len);
