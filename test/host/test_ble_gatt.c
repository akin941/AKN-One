/*
 * test_ble_gatt.c — pure BLE GATT explorer core (TASKS.md AKN-0012,
 * ADR-0062): UUID 16/32/128-bit formatting, property bit-mask decoding, the
 * bounded service/characteristic model, list/value lines and the connection
 * state machine (connect/discover/ready, connect and discovery timeouts,
 * user cancel, remote disconnect, wrap-safe deadlines). Pure core, no radio.
 */
#include <stddef.h>
#include <string.h>

#include "akn_ble_gatt.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static void test_uuid_formatting(void)
{
    akn_gatt_uuid_t u;
    char out[AKN_GATT_UUID_STR];

    akn_gatt_uuid_from_u16(&u, 0x180Du);
    TEST_ASSERT_EQUAL_UINT8(2u, u.len);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_uuid_str(&u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("0x180d", out);

    akn_gatt_uuid_from_u32(&u, 0x00001234u);
    TEST_ASSERT_EQUAL_UINT8(4u, u.len);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_uuid_str(&u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("0x00001234", out);

    /* NimBLE stores 128-bit UUIDs little-endian; canonical order reverses them. */
    static const uint8_t le[16] = {0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa, 0x99, 0x88,
                                   0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x00};
    akn_gatt_uuid_from_le128(&u, le);
    TEST_ASSERT_EQUAL_UINT8(16u, u.len);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_uuid_str(&u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("00112233-4455-6677-8899-aabbccddeeff", out);

    akn_gatt_uuid_t v;
    akn_gatt_uuid_from_le128(&v, le);
    TEST_ASSERT_TRUE(akn_gatt_uuid_eq(&u, &v));
    akn_gatt_uuid_from_u16(&v, 0x180d);
    akn_gatt_uuid_from_u16(&u, 0x180d);
    TEST_ASSERT_TRUE(akn_gatt_uuid_eq(&u, &v));
    akn_gatt_uuid_from_u16(&v, 0x180e);
    TEST_ASSERT_FALSE(akn_gatt_uuid_eq(&u, &v));
    TEST_ASSERT_FALSE(akn_gatt_uuid_eq(NULL, &v));

    /* Bad length, NULL and a short buffer are refused. */
    u.len = 3u;
    out[0] = 'x';
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_uuid_str(&u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("", out);
    akn_gatt_uuid_from_u16(&u, 0x180d);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_uuid_str(&u, out, 4u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_uuid_str(NULL, out, sizeof out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_uuid_str(&u, NULL, sizeof out));
    akn_gatt_uuid_from_u16(NULL, 0x180d); /* ignored */
    akn_gatt_uuid_from_u32(NULL, 1u);
    akn_gatt_uuid_from_le128(NULL, le);
}

static void test_properties_decode(void)
{
    char out[AKN_GATT_PROPS_STR];

    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_props_str(0u, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("-", out);

    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_props_str(AKN_GATT_PROP_READ, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("READ", out);
    TEST_ASSERT_TRUE(akn_gatt_props_has_read(AKN_GATT_PROP_READ));
    TEST_ASSERT_FALSE(akn_gatt_props_has_read(AKN_GATT_PROP_WRITE));

    uint8_t mask = (uint8_t)(AKN_GATT_PROP_READ | AKN_GATT_PROP_WRITE | AKN_GATT_PROP_NOTIFY |
                             AKN_GATT_PROP_INDICATE);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_props_str(mask, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("READ WRITE NOTIFY INDICATE", out);

    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_props_str(0xFFu, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("BROADCAST READ WRITE_NO_RSP WRITE NOTIFY INDICATE SIGNED_WRITE "
                             "EXTENDED",
                             out);

    out[0] = 'x';
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_props_str(AKN_GATT_PROP_READ, out, 4u));
    TEST_ASSERT_EQUAL_STRING("", out);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_props_str(0u, out, 1u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_props_str(0u, NULL, sizeof out));
}

static void test_model_bounds_and_lookup(void)
{
    akn_gatt_model_t m;
    akn_gatt_model_init(&m);
    TEST_ASSERT_EQUAL_UINT16(0u, m.svc_count);
    TEST_ASSERT_EQUAL_UINT16(0u, m.chr_count);

    akn_gatt_uuid_t u;
    akn_gatt_uuid_from_u16(&u, 0x1800u);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_service(&m, &u, 0x0001u, 0x0009u));
    akn_gatt_uuid_from_u16(&u, 0x2A00u);
    TEST_ASSERT_EQUAL(AKN_OK,
                      akn_gatt_model_add_char(&m, 0u, &u, 0x0003u, 0x0004u, AKN_GATT_PROP_READ));
    akn_gatt_uuid_from_u16(&u, 0x2A01u);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_char(&m, 0u, &u, 0x0005u, 0x0006u,
                                                      AKN_GATT_PROP_READ | AKN_GATT_PROP_WRITE));

    akn_gatt_uuid_from_u16(&u, 0x180Fu);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_service(&m, &u, 0x000Bu, 0x000Fu));
    akn_gatt_uuid_from_u16(&u, 0x2A19u);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_char(&m, 1u, &u, 0x000Cu, 0x000Du,
                                                      AKN_GATT_PROP_READ | AKN_GATT_PROP_NOTIFY));

    const akn_gatt_service_t *s0 = akn_gatt_model_service(&m, 0u);
    const akn_gatt_service_t *s1 = akn_gatt_model_service(&m, 1u);
    TEST_ASSERT_NOT_NULL(s0);
    TEST_ASSERT_NOT_NULL(s1);
    TEST_ASSERT_EQUAL_UINT16(0u, s0->chr_first);
    TEST_ASSERT_EQUAL_UINT16(2u, s0->chr_count);
    TEST_ASSERT_EQUAL_UINT16(2u, s1->chr_first);
    TEST_ASSERT_EQUAL_UINT16(1u, s1->chr_count);
    TEST_ASSERT_NULL(akn_gatt_model_service(&m, 2u));

    const akn_gatt_chr_t *c2 = akn_gatt_model_chr(&m, 2u);
    TEST_ASSERT_NOT_NULL(c2);
    TEST_ASSERT_EQUAL_UINT16(0x000Du, c2->val_handle);
    TEST_ASSERT_EQUAL_UINT8(AKN_GATT_PROP_READ | AKN_GATT_PROP_NOTIFY, c2->properties);
    TEST_ASSERT_NULL(akn_gatt_model_chr(&m, 3u));
    TEST_ASSERT_NULL(akn_gatt_model_chr(NULL, 0u));

    /* Validation: NULL, bad UUID length, bad handles, non-last service. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_model_add_service(NULL, &u, 1u, 2u));
    akn_gatt_uuid_t bad = u;
    bad.len = 8u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_model_add_service(&m, &bad, 1u, 2u));
    akn_gatt_uuid_from_u16(&u, 0x1800u);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_model_add_service(&m, &u, 0u, 2u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_model_add_service(&m, &u, 5u, 4u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      akn_gatt_model_add_char(&m, 0u, &u, 0x0001u, 0x0002u, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      akn_gatt_model_add_char(&m, 0u, &u, 0u, 0x0002u, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      akn_gatt_model_add_char(&m, 0u, &u, 0x0001u, 0x0002u, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      akn_gatt_model_add_char(NULL, 1u, &u, 0x0010u, 0x0011u, 0u));

    /* Bounded tables: 12 services, then NO_MEM; 32 chars, then NO_MEM. */
    akn_gatt_model_init(&m);
    for (uint16_t i = 0u; i < AKN_GATT_MAX_SERVICES; i++) {
        TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_service(&m, &u, (uint16_t)(1u + i * 2u),
                                                             (uint16_t)(2u + i * 2u)));
    }
    TEST_ASSERT_EQUAL(AKN_ERR_NO_MEM, akn_gatt_model_add_service(&m, &u, 0x0100u, 0x0101u));
    akn_gatt_model_init(&m);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_service(&m, &u, 1u, 0xFFFFu));
    for (uint16_t i = 0u; i < AKN_GATT_MAX_CHARS; i++) {
        TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_char(&m, 0u, &u, (uint16_t)(1u + i),
                                                          (uint16_t)(100u + i),
                                                          AKN_GATT_PROP_READ));
    }
    TEST_ASSERT_EQUAL_UINT16(AKN_GATT_MAX_CHARS, m.chr_count);
    TEST_ASSERT_EQUAL_UINT16(AKN_GATT_MAX_CHARS, m.svc[0].chr_count);
    TEST_ASSERT_EQUAL(AKN_ERR_NO_MEM,
                      akn_gatt_model_add_char(&m, 0u, &u, 0x0200u, 0x0201u, AKN_GATT_PROP_READ));
    akn_gatt_model_init(NULL); /* ignored */
}

static void test_line_and_value_formatting(void)
{
    akn_gatt_service_t svc;
    memset(&svc, 0, sizeof svc);
    akn_gatt_uuid_from_u16(&svc.uuid, 0x1800u);
    svc.start_handle = 0x0001u;
    svc.end_handle = 0x0009u;
    svc.chr_count = 2u;

    char line[AKN_GATT_LINE_MAX];
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_service_line(&svc, 0u, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("S0 0x1800 h=0001-0009 n=2", line);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_service_line(NULL, 0u, line, sizeof line));

    akn_gatt_chr_t chr;
    memset(&chr, 0, sizeof chr);
    akn_gatt_uuid_from_u16(&chr.uuid, 0x2A00u);
    chr.val_handle = 0x0004u;
    chr.properties = AKN_GATT_PROP_READ | AKN_GATT_PROP_NOTIFY;
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_char_line(&chr, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("0x2a00 h=0004 READ NOTIFY", line);

    /* Full 128-bit service line fits AKN_GATT_LINE_MAX. */
    static const uint8_t le[16] = {0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa, 0x99, 0x88,
                                   0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x00};
    akn_gatt_uuid_from_le128(&svc.uuid, le);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_service_line(&svc, 11u, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("S11 00112233-4455-6677-8899-aabbccddeeff h=0001-0009 n=2", line);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_service_line(&svc, 11u, line, 10u));

    uint8_t data[AKN_GATT_VALUE_MAX];
    for (size_t i = 0u; i < sizeof data; i++) {
        data[i] = (uint8_t)(i + 1u);
    }
    char val[AKN_GATT_VALUE_STR];
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_format_value(data, 3u, val, sizeof val));
    TEST_ASSERT_EQUAL_STRING("010203", val);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_format_value(data, 0u, val, sizeof val));
    TEST_ASSERT_EQUAL_STRING("-", val);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_format_value(data, AKN_GATT_VALUE_MAX, val, sizeof val));
    TEST_ASSERT_EQUAL_STRING("0102030405060708090a0b0c0d0e0f10", val);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      akn_gatt_format_value(data, AKN_GATT_VALUE_MAX + 1u, val, sizeof val));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_format_value(NULL, 1u, val, sizeof val));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_format_value(data, 2u, val, 4u));
}

static void test_state_machine_transitions_and_timeout(void)
{
    akn_gatt_ctrl_t c;
    akn_gatt_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_GATT_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL(AKN_GATT_DISC_NONE, c.reason);
    TEST_ASSERT_FALSE(akn_gatt_ctrl_tick(&c, 100000u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, akn_gatt_ctrl_connected(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, akn_gatt_ctrl_discovered(&c));
    TEST_ASSERT_FALSE(akn_gatt_ctrl_cancel(&c));

    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_gatt_ctrl_connect(NULL, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_ctrl_connect(&c, 1000u));
    TEST_ASSERT_EQUAL(AKN_GATT_STATE_CONNECTING, c.state);
    TEST_ASSERT_EQUAL_UINT32(1000u + AKN_GATT_CONNECT_TIMEOUT_MS, c.deadline_ms);
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, akn_gatt_ctrl_connect(&c, 1000u));

    /* Connect timeout at exactly the deadline, not one ms before. */
    TEST_ASSERT_FALSE(akn_gatt_ctrl_tick(&c, 1000u + AKN_GATT_CONNECT_TIMEOUT_MS - 1u));
    TEST_ASSERT_EQUAL(AKN_GATT_STATE_CONNECTING, c.state);
    TEST_ASSERT_TRUE(akn_gatt_ctrl_tick(&c, 1000u + AKN_GATT_CONNECT_TIMEOUT_MS));
    TEST_ASSERT_EQUAL(AKN_GATT_STATE_DISCONNECTED, c.state);
    TEST_ASSERT_EQUAL(AKN_GATT_DISC_TIMEOUT, c.reason);
    TEST_ASSERT_FALSE(akn_gatt_ctrl_tick(&c, 0xFFFFFFF0u));

    /* Reconnect -> connected -> discovery -> discovery timeout. */
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_ctrl_connect(&c, 20000u));
    TEST_ASSERT_EQUAL(AKN_GATT_DISC_NONE, c.reason);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_ctrl_connected(&c, 21000u));
    TEST_ASSERT_EQUAL(AKN_GATT_STATE_DISCOVERING, c.state);
    TEST_ASSERT_EQUAL_UINT32(21000u + AKN_GATT_DISCOVERY_TIMEOUT_MS, c.deadline_ms);
    TEST_ASSERT_FALSE(akn_gatt_ctrl_tick(&c, 21000u + AKN_GATT_DISCOVERY_TIMEOUT_MS - 1u));
    TEST_ASSERT_TRUE(akn_gatt_ctrl_tick(&c, 21000u + AKN_GATT_DISCOVERY_TIMEOUT_MS));
    TEST_ASSERT_EQUAL(AKN_GATT_DISC_TIMEOUT, c.reason);

    /* Ready flow, remote disconnect, then user cancel. */
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_ctrl_connect(&c, 50000u));
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_ctrl_connected(&c, 51000u));
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_ctrl_discovered(&c));
    TEST_ASSERT_EQUAL(AKN_GATT_STATE_READY, c.state);
    TEST_ASSERT_FALSE(akn_gatt_ctrl_tick(&c, 0xFFFFFFFFu));
    TEST_ASSERT_TRUE(akn_gatt_ctrl_disconnected(&c, AKN_GATT_DISC_REMOTE));
    TEST_ASSERT_EQUAL(AKN_GATT_DISC_REMOTE, c.reason);
    TEST_ASSERT_FALSE(akn_gatt_ctrl_disconnected(&c, AKN_GATT_DISC_REMOTE));

    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_ctrl_connect(&c, 60000u));
    TEST_ASSERT_TRUE(akn_gatt_ctrl_cancel(&c));
    TEST_ASSERT_EQUAL(AKN_GATT_STATE_DISCONNECTED, c.state);
    TEST_ASSERT_EQUAL(AKN_GATT_DISC_USER, c.reason);
    TEST_ASSERT_FALSE(akn_gatt_ctrl_cancel(&c));

    /* A NONE disconnect reason is recorded as ERROR. */
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_ctrl_connect(&c, 70000u));
    TEST_ASSERT_TRUE(akn_gatt_ctrl_disconnected(&c, AKN_GATT_DISC_NONE));
    TEST_ASSERT_EQUAL(AKN_GATT_DISC_ERROR, c.reason);

    /* Wrap-safe deadline across the 32-bit boundary. */
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_ctrl_connect(&c, 0xFFFFFF00u));
    uint32_t deadline = c.deadline_ms;
    TEST_ASSERT_FALSE(akn_gatt_ctrl_tick(&c, deadline - 1u));
    TEST_ASSERT_TRUE(akn_gatt_ctrl_tick(&c, deadline));
    TEST_ASSERT_EQUAL(AKN_GATT_DISC_TIMEOUT, c.reason);

    /* Labels are static non-NULL strings. */
    TEST_ASSERT_EQUAL_STRING("idle", akn_gatt_state_str(AKN_GATT_STATE_IDLE));
    TEST_ASSERT_EQUAL_STRING("connecting", akn_gatt_state_str(AKN_GATT_STATE_CONNECTING));
    TEST_ASSERT_EQUAL_STRING("discovering", akn_gatt_state_str(AKN_GATT_STATE_DISCOVERING));
    TEST_ASSERT_EQUAL_STRING("ready", akn_gatt_state_str(AKN_GATT_STATE_READY));
    TEST_ASSERT_EQUAL_STRING("disconnected", akn_gatt_state_str(AKN_GATT_STATE_DISCONNECTED));
    TEST_ASSERT_EQUAL_STRING("user", akn_gatt_disconnect_reason_str(AKN_GATT_DISC_USER));
    TEST_ASSERT_EQUAL_STRING("timeout", akn_gatt_disconnect_reason_str(AKN_GATT_DISC_TIMEOUT));
    TEST_ASSERT_EQUAL_STRING("remote", akn_gatt_disconnect_reason_str(AKN_GATT_DISC_REMOTE));
    TEST_ASSERT_EQUAL_STRING("error", akn_gatt_disconnect_reason_str(AKN_GATT_DISC_ERROR));
    TEST_ASSERT_NOT_NULL(akn_gatt_state_str((akn_gatt_state_t)99));
    TEST_ASSERT_NOT_NULL(akn_gatt_disconnect_reason_str((akn_gatt_disconnect_reason_t)99));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_uuid_formatting);
    RUN_TEST(test_properties_decode);
    RUN_TEST(test_model_bounds_and_lookup);
    RUN_TEST(test_line_and_value_formatting);
    RUN_TEST(test_state_machine_transitions_and_timeout);
    return UNITY_END();
}
