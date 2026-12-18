/*
 * test_wps_core.c — pure WSC/WPS attribute codec (wps_core.h, TASKS.md
 * AKN-0027, ADR-0075): TLV round-trip/truncation/duplicate/bounds, vendor IE
 * framing, M1/M2 builders and M1..M8 classification/validation. Host-only.
 */
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "akn_err.h"
#include "unity.h"
#include "wps_core.h"

void setUp(void) {}
void tearDown(void) {}

static void fill_pattern(uint8_t *p, size_t n, uint8_t seed)
{
    for (size_t i = 0u; i < n; i++) {
        p[i] = (uint8_t)(seed + (uint8_t)i);
    }
}

static void test_tlv_builder_and_parse(void)
{
    uint8_t buf[256];
    wps_builder_t b;
    TEST_ASSERT_FALSE(wps_builder_init(NULL, buf, sizeof buf));
    TEST_ASSERT_FALSE(wps_builder_init(&b, NULL, sizeof buf));
    TEST_ASSERT_FALSE(wps_builder_init(&b, buf, 0u));
    TEST_ASSERT_TRUE(wps_builder_init(&b, buf, sizeof buf));

    uint8_t nonce[WPS_NONCE_LEN];
    fill_pattern(nonce, sizeof nonce, 0x10u);
    uint8_t mac[WPS_MAC_LEN] = {0x02u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u};
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u16_be(&b, WPS_ATTR_CONFIG_METHODS, 0x0188u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, nonce, sizeof nonce));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_MAC_ADDRESS, mac, sizeof mac));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, 0x1FFF, NULL, 0u));

    /* Big-endian type/length headers on the first two TLVs. */
    TEST_ASSERT_EQUAL_HEX8(0x10u, buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0x4Au, buf[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, buf[2]);
    TEST_ASSERT_EQUAL_HEX8(0x01u, buf[3]);
    TEST_ASSERT_EQUAL_HEX8(0x10u, buf[4]);
    TEST_ASSERT_EQUAL_HEX8(0x10u, buf[5]);
    TEST_ASSERT_EQUAL_HEX8(0x08u, buf[6]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, buf[7]);
    TEST_ASSERT_EQUAL_HEX8(0x02u, buf[8]);
    TEST_ASSERT_EQUAL_HEX8(0x01u, buf[9]);
    TEST_ASSERT_EQUAL_HEX8(0x88u, buf[10]);

    wps_attr_list_t list;
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_parse(buf, b.len, &list));
    TEST_ASSERT_EQUAL_UINT8(5u, list.count);
    TEST_ASSERT_FALSE(wps_tlv_has_duplicate(&list));

    uint8_t version = 0u;
    uint16_t methods = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_get_u8(buf, &list, WPS_ATTR_VERSION, &version));
    TEST_ASSERT_EQUAL_HEX8(WPS_VERSION_1_0, version);
    TEST_ASSERT_EQUAL(AKN_OK, wps_get_u16_be(buf, &list, WPS_ATTR_CONFIG_METHODS, &methods));
    TEST_ASSERT_EQUAL_HEX16(0x0188u, methods);

    uint8_t out_nonce[WPS_NONCE_LEN];
    uint8_t out_mac[WPS_MAC_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_get_nonce(buf, &list, WPS_ATTR_ENROLLEE_NONCE, out_nonce));
    TEST_ASSERT_EQUAL_MEMORY(nonce, out_nonce, sizeof nonce);
    TEST_ASSERT_EQUAL(AKN_OK, wps_get_mac(buf, &list, WPS_ATTR_MAC_ADDRESS, out_mac));
    TEST_ASSERT_EQUAL_MEMORY(mac, out_mac, sizeof mac);

    /* Unknown attribute is kept in order with id/len/offset. */
    const wps_attr_t *u = wps_tlv_find(&list, 0x1FFFu);
    TEST_ASSERT_NOT_NULL(u);
    TEST_ASSERT_EQUAL_UINT16(0u, u->len);
    TEST_ASSERT_EQUAL_UINT8(45u, wps_tlv_value(buf, u) - buf);
    TEST_ASSERT_TRUE(wps_tlv_has_id(&list, 0x1FFFu));

    /* Readers refuse missing IDs and wrong fixed lengths. */
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, wps_get_u8(buf, &list, WPS_ATTR_SSID, &version));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_get_u8(buf, &list, WPS_ATTR_ENROLLEE_NONCE,
                                                       &version));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_get_u16_be(buf, &list, WPS_ATTR_VERSION,
                                                          &methods));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_get_nonce(buf, &list, WPS_ATTR_MAC_ADDRESS, out_nonce));
    const uint8_t *view = NULL;
    size_t view_len = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_get_bytes(buf, &list, 0x1FFFu, 0u, &view,
                                                         &view_len));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_get_fixed(buf, &list, WPS_ATTR_VERSION,
                                                         out_nonce, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_get_u8(NULL, &list, WPS_ATTR_VERSION, &version));
    TEST_ASSERT_NULL(wps_tlv_find(NULL, WPS_ATTR_VERSION));
    TEST_ASSERT_FALSE(wps_tlv_has_duplicate(NULL));
}

static void test_tlv_bounds_and_duplicates(void)
{
    /* Builder capacity is atomic: no partial write, buffer untouched. */
    uint8_t buf[16];
    memset(buf, 0xAA, sizeof buf);
    wps_builder_t b;
    TEST_ASSERT_TRUE(wps_builder_init(&b, buf, 10u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, 0x10u));
    TEST_ASSERT_EQUAL_UINT(5u, b.len);
    uint8_t five[5] = {1u, 2u, 3u, 4u, 5u};
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE, wps_tlv_put(&b, WPS_ATTR_SSID, five, sizeof five));
    TEST_ASSERT_EQUAL_UINT(5u, b.len);
    TEST_ASSERT_EQUAL_HEX8(0xAAu, buf[5]);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_tlv_put(&b, WPS_ATTR_SSID, NULL, 1u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_tlv_put(NULL, WPS_ATTR_SSID, five, 1u));
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED,
                      wps_tlv_put(&b, WPS_ATTR_SSID, five, 0x10000u));

    /* Truncated header (3 bytes) and truncated value are rejected. */
    wps_attr_list_t list;
    uint8_t trunc_hdr[3] = {0x10u, 0x4Au, 0x00u};
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_tlv_parse(trunc_hdr, sizeof trunc_hdr,
                                                         &list));
    TEST_ASSERT_EQUAL_UINT8(0u, list.count);
    uint8_t trunc_val[6] = {0x10u, 0x4Au, 0x00u, 0x05u, 0x10u, 0x20u};
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_tlv_parse(trunc_val, sizeof trunc_val,
                                                         &list));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_tlv_parse(NULL, 4u, &list));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_tlv_parse(trunc_hdr, 3u, NULL));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_parse(NULL, 0u, &list));
    TEST_ASSERT_EQUAL_UINT8(0u, list.count);

    /* Duplicate ID is kept, flagged, and find() returns the first one. */
    uint8_t dup[] = {0x10u, 0x4Au, 0x00u, 0x01u, 0x10u,
                     0x10u, 0x4Au, 0x00u, 0x01u, 0x20u};
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_parse(dup, sizeof dup, &list));
    TEST_ASSERT_EQUAL_UINT8(2u, list.count);
    TEST_ASSERT_TRUE(wps_tlv_has_duplicate(&list));
    uint8_t version = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_get_u8(dup, &list, WPS_ATTR_VERSION, &version));
    TEST_ASSERT_EQUAL_HEX8(0x10u, version);

    /* Strictly more than WPS_TLV_MAX_ATTRS TLVs is refused. */
    uint8_t many[WPS_TLV_MAX_ATTRS * 5u + 5u];
    wps_builder_t mb;
    TEST_ASSERT_TRUE(wps_builder_init(&mb, many, sizeof many));
    for (uint16_t i = 0u; i < WPS_TLV_MAX_ATTRS + 1u; i++) {
        TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&mb, (uint16_t)(0x2000u + i), 0u));
    }
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, wps_tlv_parse(many, mb.len, &list));
    TEST_ASSERT_EQUAL_UINT8(0u, list.count);
}

static void test_vendor_ie(void)
{
    uint8_t payload[WPS_IE_MAX_PAYLOAD];
    fill_pattern(payload, sizeof payload, 0x30u);
    uint8_t ie[WPS_IE_MAX_LEN];
    size_t n = wps_ie_build(payload, sizeof payload, ie, sizeof ie);
    TEST_ASSERT_EQUAL_UINT(sizeof payload + 6u, n);
    TEST_ASSERT_EQUAL_HEX8(WPS_IE_EID, ie[0]);
    TEST_ASSERT_EQUAL_UINT8(255u, ie[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, ie[2]);
    TEST_ASSERT_EQUAL_HEX8(0x50u, ie[3]);
    TEST_ASSERT_EQUAL_HEX8(0xF2u, ie[4]);
    TEST_ASSERT_EQUAL_HEX8(0x04u, ie[5]);

    const uint8_t *out = NULL;
    size_t out_len = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_ie_parse(ie, n, &out, &out_len));
    TEST_ASSERT_EQUAL_UINT(sizeof payload, out_len);
    TEST_ASSERT_EQUAL_MEMORY(payload, out, sizeof payload);

    /* Payload larger than a single IE can carry. */
    uint8_t too_big[WPS_IE_MAX_PAYLOAD + 1u];
    fill_pattern(too_big, sizeof too_big, 0u);
    TEST_ASSERT_EQUAL_UINT(0u, wps_ie_build(too_big, sizeof too_big, ie, sizeof ie));
    TEST_ASSERT_EQUAL_UINT(0u, wps_ie_build(payload, 4u, ie, 9u));
    TEST_ASSERT_EQUAL_UINT(0u, wps_ie_build(NULL, 1u, ie, sizeof ie));
    TEST_ASSERT_EQUAL_UINT(0u, wps_ie_build(payload, 4u, NULL, sizeof ie));

    uint8_t bad[16];
    memcpy(bad, ie, 10u);
    bad[0] = 0x00u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_ie_parse(bad, 10u, &out, &out_len));
    memcpy(bad, ie, 10u);
    bad[3] = 0x51u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_ie_parse(bad, 10u, &out, &out_len));
    memcpy(bad, ie, 10u);
    bad[5] = 0x05u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_ie_parse(bad, 10u, &out, &out_len));
    memcpy(bad, ie, 10u);
    bad[1] = 200u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_ie_parse(bad, 10u, &out, &out_len));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_ie_parse(ie, 5u, &out, &out_len));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_ie_parse(ie, n, NULL, &out_len));
}

static void test_m1_m2_build_parse(void)
{
    uint8_t key[WPS_PUBKEY_LEN];
    fill_pattern(key, sizeof key, 0x40u);
    uint8_t nonce[WPS_NONCE_LEN];
    fill_pattern(nonce, sizeof nonce, 0x01u);
    uint8_t rr[WPS_NONCE_LEN];
    fill_pattern(rr, sizeof rr, 0x80u);
    uint8_t mac[WPS_MAC_LEN] = {0x02u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu};
    uint8_t uuid[WPS_UUID_LEN];
    fill_pattern(uuid, sizeof uuid, 0x20u);

    wps_m1_t m1;
    memset(&m1, 0, sizeof m1);
    m1.enrollee_nonce[0] = 0u;
    memcpy(m1.enrollee_nonce, nonce, sizeof nonce);
    m1.public_key = key;
    m1.public_key_len = sizeof key;
    memcpy(m1.mac, mac, sizeof mac);
    m1.include_uuid_e = false;

    uint8_t out[512];
    size_t n = wps_build_m1(&m1, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT(4u + 1u + 4u + 1u + 4u + 6u + 4u + 16u + 4u + 192u, n);

    wps_msg_t msg;
    TEST_ASSERT_EQUAL(AKN_OK, wps_msg_parse(out, n, &msg));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M1, msg.kind);
    TEST_ASSERT_EQUAL_STRING("M1", wps_msg_kind_str(msg.kind));
    TEST_ASSERT_EQUAL_HEX8(WPS_VERSION_1_0, msg.version);
    TEST_ASSERT_EQUAL_HEX8(WPS_MSGTYPE_M1, msg.msg_type);

    uint8_t got_nonce[WPS_NONCE_LEN];
    uint8_t got_mac[WPS_MAC_LEN];
    const uint8_t *got_key = NULL;
    size_t got_key_len = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_msg_get_nonce(out, &msg, WPS_ATTR_ENROLLEE_NONCE,
                                                got_nonce));
    TEST_ASSERT_EQUAL_MEMORY(nonce, got_nonce, sizeof nonce);
    TEST_ASSERT_EQUAL(AKN_OK, wps_msg_get_mac(out, &msg, WPS_ATTR_MAC_ADDRESS, got_mac));
    TEST_ASSERT_EQUAL_MEMORY(mac, got_mac, sizeof mac);
    TEST_ASSERT_EQUAL(AKN_OK, wps_msg_get_public_key(out, &msg, &got_key, &got_key_len));
    TEST_ASSERT_EQUAL_UINT(sizeof key, got_key_len);
    TEST_ASSERT_EQUAL_MEMORY(key, got_key, sizeof key);

    /* M1 wrapped in one vendor IE round-trips. */
    uint8_t ie[WPS_IE_MAX_LEN];
    size_t ie_len = wps_ie_build(out, n, ie, sizeof ie);
    TEST_ASSERT_EQUAL_UINT(n + 6u, ie_len);
    const uint8_t *ie_payload = NULL;
    size_t ie_payload_len = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_ie_parse(ie, ie_len, &ie_payload, &ie_payload_len));
    TEST_ASSERT_EQUAL_UINT(n, ie_payload_len);
    TEST_ASSERT_EQUAL_MEMORY(out, ie_payload, n);

    /* M2 / M2D skeleton. */
    wps_m2_t m2;
    memset(&m2, 0, sizeof m2);
    memcpy(m2.enrollee_nonce, nonce, sizeof nonce);
    memcpy(m2.registrar_nonce, rr, sizeof rr);
    m2.public_key = key;
    m2.public_key_len = sizeof key;
    m2.include_encrypted = false;
    n = wps_build_m2(&m2, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT(4u + 1u + 4u + 1u + 4u + 16u + 4u + 16u + 4u + 192u, n);
    TEST_ASSERT_EQUAL(AKN_OK, wps_msg_parse(out, n, &msg));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M2, msg.kind);
    TEST_ASSERT_EQUAL_STRING("M2", wps_msg_kind_str(msg.kind));
    uint8_t got_rr[WPS_NONCE_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_msg_get_nonce(out, &msg, WPS_ATTR_REGISTRAR_NONCE,
                                                got_rr));
    TEST_ASSERT_EQUAL_MEMORY(rr, got_rr, sizeof rr);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND,
                      wps_msg_get_encrypted_settings(out, &msg, &got_key, &got_key_len));

    uint8_t enc[32];
    fill_pattern(enc, sizeof enc, 0x90u);
    m2.include_encrypted = true;
    m2.encrypted_settings = enc;
    m2.encrypted_settings_len = sizeof enc;
    n = wps_build_m2(&m2, out, sizeof out);
    TEST_ASSERT_GREATER_THAN_UINT(0u, n);
    TEST_ASSERT_EQUAL(AKN_OK, wps_msg_parse(out, n, &msg));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M2D, msg.kind);
    TEST_ASSERT_EQUAL_STRING("M2D", wps_msg_kind_str(msg.kind));
    TEST_ASSERT_EQUAL(AKN_OK, wps_msg_get_encrypted_settings(out, &msg, &got_key,
                                                             &got_key_len));
    TEST_ASSERT_EQUAL_UINT(sizeof enc, got_key_len);
    TEST_ASSERT_EQUAL_MEMORY(enc, got_key, sizeof enc);

    /* Builder bounds: no write past cap, invalid inputs return 0. */
    uint8_t canary[8];
    memset(canary, 0xCC, sizeof canary);
    TEST_ASSERT_EQUAL_UINT(0u, wps_build_m1(&m1, out, 20u));
    TEST_ASSERT_EQUAL_UINT(0u, wps_build_m1(NULL, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT(0u, wps_build_m1(&m1, NULL, sizeof out));
    wps_m1_t bad = m1;
    bad.version = 0x30u;
    TEST_ASSERT_EQUAL_UINT(0u, wps_build_m1(&bad, out, sizeof out));
    bad = m1;
    bad.public_key = NULL;
    TEST_ASSERT_EQUAL_UINT(0u, wps_build_m1(&bad, out, sizeof out));
    bad = m1;
    bad.public_key_len = WPS_PUBKEY_LEN + 1u;
    TEST_ASSERT_EQUAL_UINT(0u, wps_build_m1(&bad, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT(0u, wps_build_m2(&m2, out, 20u));
    m2.include_encrypted = true;
    m2.encrypted_settings = NULL;
    TEST_ASSERT_EQUAL_UINT(0u, wps_build_m2(&m2, out, sizeof out));
    /* Exact-fit allocation works; one byte short writes nothing. */
    m2.include_encrypted = false;
    size_t exact = wps_build_m2(&m2, out, sizeof out);
    uint8_t tight[300];
    memset(tight, 0xEE, sizeof tight);
    TEST_ASSERT_EQUAL_UINT(0u, wps_build_m2(&m2, tight, exact - 1u));
    TEST_ASSERT_EQUAL_HEX8(0xEEu, tight[0]);
    TEST_ASSERT_EQUAL_UINT(0u, wps_build_m1(&m1, canary, sizeof canary));
}

static size_t make_msg(uint8_t version, uint8_t type, bool nonces, bool enc, uint8_t *out,
                       size_t cap)
{
    uint8_t n16[WPS_NONCE_LEN];
    fill_pattern(n16, sizeof n16, 0x05u);
    uint8_t blob[4] = {0xDEu, 0xADu, 0xBEu, 0xEFu};
    wps_builder_t b;
    if (!wps_builder_init(&b, out, cap)) {
        return 0u;
    }
    if (wps_tlv_put_u8(&b, WPS_ATTR_VERSION, version) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, type) != AKN_OK) {
        return 0u;
    }
    if (nonces &&
        (wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, n16, sizeof n16) != AKN_OK ||
         wps_tlv_put(&b, WPS_ATTR_REGISTRAR_NONCE, n16, sizeof n16) != AKN_OK)) {
        return 0u;
    }
    if (enc && wps_tlv_put(&b, WPS_ATTR_ENCRYPTED_SETTINGS, blob, sizeof blob) != AKN_OK) {
        return 0u;
    }
    return b.len;
}

static void test_message_classification(void)
{
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M1, wps_msg_kind_from_type(0x01u));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M2, wps_msg_kind_from_type(0x02u));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M2D, wps_msg_kind_from_type(0x03u));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M3, wps_msg_kind_from_type(0x04u));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M4, wps_msg_kind_from_type(0x05u));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M5, wps_msg_kind_from_type(0x06u));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M6, wps_msg_kind_from_type(0x07u));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M7, wps_msg_kind_from_type(0x08u));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M8, wps_msg_kind_from_type(0x09u));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_ACK, wps_msg_kind_from_type(0x0Au));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_NACK, wps_msg_kind_from_type(0x0Bu));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_MSG, wps_msg_kind_from_type(0x0Cu));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_DONE, wps_msg_kind_from_type(0x0Du));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_UNKNOWN, wps_msg_kind_from_type(0x0Eu));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_UNKNOWN, wps_msg_kind_from_type(0xFFu));

    TEST_ASSERT_EQUAL_STRING("?", wps_msg_kind_str(WPS_MSG_UNKNOWN));
    TEST_ASSERT_EQUAL_STRING("M2D", wps_msg_kind_str(WPS_MSG_M2D));
    TEST_ASSERT_EQUAL_STRING("M3", wps_msg_kind_str(WPS_MSG_M3));
    TEST_ASSERT_EQUAL_STRING("M4", wps_msg_kind_str(WPS_MSG_M4));
    TEST_ASSERT_EQUAL_STRING("M5", wps_msg_kind_str(WPS_MSG_M5));
    TEST_ASSERT_EQUAL_STRING("M6", wps_msg_kind_str(WPS_MSG_M6));
    TEST_ASSERT_EQUAL_STRING("M7", wps_msg_kind_str(WPS_MSG_M7));
    TEST_ASSERT_EQUAL_STRING("M8", wps_msg_kind_str(WPS_MSG_M8));
    TEST_ASSERT_EQUAL_STRING("ACK", wps_msg_kind_str(WPS_MSG_ACK));
    TEST_ASSERT_EQUAL_STRING("NACK", wps_msg_kind_str(WPS_MSG_NACK));
    TEST_ASSERT_EQUAL_STRING("MSG", wps_msg_kind_str(WPS_MSG_MSG));
    TEST_ASSERT_EQUAL_STRING("Done", wps_msg_kind_str(WPS_MSG_DONE));
    TEST_ASSERT_EQUAL_STRING("?", wps_msg_kind_str((wps_msg_kind_t)99));
    TEST_ASSERT_EQUAL_STRING("Version", wps_attr_name(WPS_ATTR_VERSION));
    TEST_ASSERT_EQUAL_STRING("Message Type", wps_attr_name(WPS_ATTR_MSG_TYPE));
    TEST_ASSERT_EQUAL_STRING("Encrypted Settings", wps_attr_name(WPS_ATTR_ENCRYPTED_SETTINGS));
    TEST_ASSERT_EQUAL_STRING("WPS State", wps_attr_name(WPS_ATTR_WPS_STATE));
    TEST_ASSERT_EQUAL_STRING("unknown", wps_attr_name(0x1FFFu));

    uint8_t buf[256];
    wps_msg_t msg;
    /* Protocol-correct on-air attribute sets (AKN-0028 confirmed against the
     * WSC reference): M3 has Registrar Nonce + E-Hash1/2; M4 has Enrollee
     * Nonce + R-Hash1/2 + Encrypted Settings; M5/M7 have Registrar Nonce +
     * Encrypted Settings; M6/M8 have Enrollee Nonce + Encrypted Settings. */
    static const uint8_t m_types[] = {0x04u, 0x05u, 0x06u, 0x07u, 0x08u, 0x09u};
    static const wps_msg_kind_t m_kinds[] = {WPS_MSG_M3, WPS_MSG_M4, WPS_MSG_M5,
                                             WPS_MSG_M6, WPS_MSG_M7, WPS_MSG_M8};
    uint8_t n16[WPS_NONCE_LEN];
    uint8_t n32[32];
    fill_pattern(n16, sizeof n16, 0x05u);
    fill_pattern(n32, sizeof n32, 0x60u);
    uint8_t blob[32];
    fill_pattern(blob, sizeof blob, 0x90u);
    for (size_t i = 0u; i < sizeof m_types; i++) {
        wps_builder_t b;
        TEST_ASSERT_TRUE(wps_builder_init(&b, buf, sizeof buf));
        TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
        TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, m_types[i]));
        switch (m_types[i]) {
            case 0x04u: /* M3 */
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_REGISTRAR_NONCE, n16,
                                                      sizeof n16));
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_E_HASH1, n32, sizeof n32));
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_E_HASH2, n32, sizeof n32));
                break;
            case 0x05u: /* M4 */
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, n16,
                                                      sizeof n16));
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_R_HASH1, n32, sizeof n32));
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_R_HASH2, n32, sizeof n32));
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENCRYPTED_SETTINGS, blob,
                                                      sizeof blob));
                break;
            case 0x06u: /* M5 */
            case 0x08u: /* M7 */
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_REGISTRAR_NONCE, n16,
                                                      sizeof n16));
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENCRYPTED_SETTINGS, blob,
                                                      sizeof blob));
                break;
            case 0x07u: /* M6 */
            case 0x09u: /* M8 */
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, n16,
                                                      sizeof n16));
                TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENCRYPTED_SETTINGS, blob,
                                                      sizeof blob));
                break;
            default:
                TEST_FAIL_MESSAGE("unexpected type");
                break;
        }
        TEST_ASSERT_EQUAL(AKN_OK, wps_msg_parse(buf, b.len, &msg));
        TEST_ASSERT_EQUAL_INT(m_kinds[i], msg.kind);
        TEST_ASSERT_EQUAL_UINT8(m_types[i], msg.msg_type);
        TEST_ASSERT_TRUE(wps_msg_valid(buf, &msg));
        if (m_types[i] != 0x04u) {
            const uint8_t *view = NULL;
            size_t view_len = 0u;
            TEST_ASSERT_EQUAL(AKN_OK, wps_msg_get_encrypted_settings(buf, &msg, &view,
                                                                     &view_len));
            TEST_ASSERT_EQUAL_UINT(sizeof blob, view_len);
        }
    }
    wps_builder_t b2;
    TEST_ASSERT_TRUE(wps_builder_init(&b2, buf, sizeof buf));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b2, WPS_ATTR_VERSION, WPS_VERSION_2_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b2, WPS_ATTR_MSG_TYPE, 0x08u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b2, WPS_ATTR_REGISTRAR_NONCE, n16, sizeof n16));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b2, WPS_ATTR_ENCRYPTED_SETTINGS, blob,
                                          sizeof blob));
    TEST_ASSERT_EQUAL(AKN_OK, wps_msg_parse(buf, b2.len, &msg));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_M7, msg.kind);
    TEST_ASSERT_EQUAL_HEX8(WPS_VERSION_2_0, msg.version);
    size_t n = make_msg(WPS_VERSION_1_0, 0x09u, true, false, buf, sizeof buf);
    static const uint8_t simple_types[] = {0x0Au, 0x0Bu, 0x0Cu, 0x0Du};
    for (size_t i = 0u; i < sizeof simple_types; i++) {
        n = make_msg(WPS_VERSION_1_0, simple_types[i], false, false, buf, sizeof buf);
        TEST_ASSERT_EQUAL_UINT(10u, n);
        TEST_ASSERT_EQUAL(AKN_OK, wps_msg_parse(buf, n, &msg));
        TEST_ASSERT_EQUAL_UINT8(simple_types[i], msg.msg_type);
    }
}

static void test_message_rejects(void)
{
    uint8_t buf[300];
    wps_msg_t msg;
    size_t n;

    /* Unknown message type, bad version, missing version/type. */
    n = make_msg(WPS_VERSION_1_0, 0x77u, false, false, buf, sizeof buf);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, wps_msg_parse(buf, n, &msg));
    TEST_ASSERT_EQUAL_INT(WPS_MSG_UNKNOWN, msg.kind);
    n = make_msg(0x30u, WPS_MSGTYPE_ACK, false, false, buf, sizeof buf);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_msg_parse(buf, n, &msg));
    n = make_msg(WPS_VERSION_1_0, WPS_MSGTYPE_ACK, false, false, buf, sizeof buf);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_msg_parse(buf, n - 5u, &msg));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_msg_parse(NULL, 10u, &msg));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_msg_parse(buf, n, NULL));

    /* Missing required attributes per kind. */
    n = make_msg(WPS_VERSION_1_0, WPS_MSGTYPE_M3, true, false, buf, sizeof buf);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_msg_parse(buf, n, &msg));
    n = make_msg(WPS_VERSION_1_0, WPS_MSGTYPE_M8, true, false, buf, sizeof buf);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_msg_parse(buf, n - 20u, &msg));
    n = make_msg(WPS_VERSION_1_0, WPS_MSGTYPE_M2D, true, false, buf, sizeof buf);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_msg_parse(buf, n, &msg));

    /* Duplicate attribute IDs are rejected by the message parser. */
    uint8_t dup[32];
    wps_builder_t b;
    TEST_ASSERT_TRUE(wps_builder_init(&b, dup, sizeof dup));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_ACK));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_msg_parse(dup, b.len, &msg));

    /* M1 requires MAC Address, 16-octet nonce and 192-byte public key. */
    uint8_t key[WPS_PUBKEY_LEN];
    fill_pattern(key, sizeof key, 0x11u);
    uint8_t nonce[WPS_NONCE_LEN];
    fill_pattern(nonce, sizeof nonce, 0x22u);
    uint8_t mac[WPS_MAC_LEN] = {1u, 2u, 3u, 4u, 5u, 6u};
    wps_builder_t b1;
    TEST_ASSERT_TRUE(wps_builder_init(&b1, buf, sizeof buf));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b1, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b1, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M1));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b1, WPS_ATTR_ENROLLEE_NONCE, nonce,
                                          sizeof nonce));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b1, WPS_ATTR_PUBLIC_KEY, key, sizeof key));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_msg_parse(buf, b1.len, &msg));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b1, WPS_ATTR_MAC_ADDRESS, mac, sizeof mac));
    TEST_ASSERT_EQUAL(AKN_OK, wps_msg_parse(buf, b1.len, &msg));
    /* wps_msg_valid rejects a forged copy with mismatched type/kind. */
    msg.kind = WPS_MSG_M2;
    TEST_ASSERT_FALSE(wps_msg_valid(buf, &msg));
    TEST_ASSERT_FALSE(wps_msg_valid(buf, NULL));
    TEST_ASSERT_FALSE(wps_msg_valid(NULL, &msg));
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_tlv_builder_and_parse);
    RUN_TEST(test_tlv_bounds_and_duplicates);
    RUN_TEST(test_vendor_ie);
    RUN_TEST(test_m1_m2_build_parse);
    RUN_TEST(test_message_classification);
    RUN_TEST(test_message_rejects);
    return UNITY_END();
}
