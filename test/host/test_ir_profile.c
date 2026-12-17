/*
 * test_ir_profile.c — `.ir` profile names and the documented format's
 * round-trip for every listed protocol plus raw (TASKS.md AKN-0015).
 */
#include <string.h>
#include "ir_codec.h"
#include "ir_profile.h"
#include "ir_raw.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static void test_base_rules(void)
{
    TEST_ASSERT_TRUE(ir_profile_base_valid("a", NULL));
    TEST_ASSERT_TRUE(ir_profile_base_valid("ir_0001", NULL));
    TEST_ASSERT_TRUE(ir_profile_base_valid("ABC-def_1.2", NULL));
    char longest[IR_PROFILE_BASE_MAX + 1];
    memset(longest, 'x', IR_PROFILE_BASE_MAX);
    longest[IR_PROFILE_BASE_MAX] = '\0';
    TEST_ASSERT_TRUE(ir_profile_base_valid(longest, NULL));
    char too_long[IR_PROFILE_BASE_MAX + 2];
    memset(too_long, 'x', IR_PROFILE_BASE_MAX + 1);
    too_long[IR_PROFILE_BASE_MAX + 1] = '\0';

    const char *why = NULL;
    TEST_ASSERT_FALSE(ir_profile_base_valid(NULL, &why));
    TEST_ASSERT_EQUAL_STRING("empty", why);
    TEST_ASSERT_FALSE(ir_profile_base_valid("", &why));
    TEST_ASSERT_EQUAL_STRING("empty", why);
    TEST_ASSERT_FALSE(ir_profile_base_valid(".hidden", &why));
    TEST_ASSERT_EQUAL_STRING("starts with .", why);
    TEST_ASSERT_FALSE(ir_profile_base_valid(too_long, &why));
    TEST_ASSERT_EQUAL_STRING("too long", why);
    TEST_ASSERT_FALSE(ir_profile_base_valid("a b", &why));
    TEST_ASSERT_EQUAL_STRING("bad char", why);
    TEST_ASSERT_FALSE(ir_profile_base_valid("a/b", &why));
    TEST_ASSERT_FALSE(ir_profile_base_valid("a\tb", &why));
}

static void test_build_and_names(void)
{
    char out[IR_PROFILE_NAME_MAX + 1];
    const char *why = NULL;
    TEST_ASSERT_EQUAL(AKN_OK, ir_profile_build("living_room", out, sizeof out, &why));
    TEST_ASSERT_EQUAL_STRING("living_room.ir", out);
    TEST_ASSERT_TRUE(ir_profile_name_valid(out));
    TEST_ASSERT_TRUE(ir_profile_name_valid("ir_0001.ir"));
    TEST_ASSERT_TRUE(ir_profile_name_valid("A.B-C_1.ir"));
    TEST_ASSERT_FALSE(ir_profile_name_valid(NULL));
    TEST_ASSERT_FALSE(ir_profile_name_valid(".ir"));
    TEST_ASSERT_FALSE(ir_profile_name_valid("a.irx"));
    TEST_ASSERT_FALSE(ir_profile_name_valid("a.IR"));
    TEST_ASSERT_FALSE(ir_profile_name_valid("a b.ir"));
    TEST_ASSERT_FALSE(ir_profile_name_valid("ir_0001.ir.tmp"));
    TEST_ASSERT_FALSE(ir_profile_name_valid("123456789012345678901234567890.ir")); /* 33 */

    char full[32];
    TEST_ASSERT_EQUAL(AKN_OK, ir_profile_build("abc", full, sizeof full, &why));
    char base[IR_PROFILE_BASE_MAX + 1];
    TEST_ASSERT_TRUE(ir_profile_base_of(full, base, sizeof base));
    TEST_ASSERT_EQUAL_STRING("abc", base);
    TEST_ASSERT_FALSE(ir_profile_base_of(full, base, 3)); /* no room for NUL */
    TEST_ASSERT_FALSE(ir_profile_base_of("bad", base, sizeof base));
    TEST_ASSERT_FALSE(ir_profile_base_of(NULL, base, sizeof base));

    char small[6];
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ir_profile_build("abcdef", small, sizeof small, &why));
    TEST_ASSERT_NOT_NULL(why);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ir_profile_build(".bad", out, sizeof out, &why));
    TEST_ASSERT_EQUAL_STRING("starts with .", why);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ir_profile_build("ok", NULL, 10, &why));
}

static void test_same_name(void)
{
    TEST_ASSERT_TRUE(ir_profile_same_name("Remote.ir", "remote.ir"));
    TEST_ASSERT_TRUE(ir_profile_same_name("A_B-1.ir", "a_b-1.IR"));
    TEST_ASSERT_FALSE(ir_profile_same_name("a.ir", "b.ir"));
    TEST_ASSERT_FALSE(ir_profile_same_name("a.ir", "a.ir2"));
    TEST_ASSERT_FALSE(ir_profile_same_name(NULL, "a.ir"));
    TEST_ASSERT_FALSE(ir_profile_same_name("a.ir", NULL));
}

static void round_trip(const ir_signal_t *s, const char *label)
{
    char text[IR_RAW_TEXT_MAX];
    size_t n = ir_raw_format(s, text, sizeof text);
    TEST_ASSERT_TRUE_MESSAGE(n > 0, label);
    ir_signal_t r;
    TEST_ASSERT_EQUAL_MESSAGE(AKN_OK, ir_raw_parse(text, n, &r), label);
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(s->timings.n, r.timings.n, label);
    TEST_ASSERT_EQUAL_UINT16_ARRAY_MESSAGE(s->timings.us, r.timings.us, s->timings.n, label);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(s->carrier_hz, r.carrier_hz, label);
    TEST_ASSERT_EQUAL_INT_MESSAGE(s->frame.protocol, r.frame.protocol, label);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(s->frame.address, r.frame.address, label);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(s->frame.command, r.frame.command, label);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(s->frame.toggle, r.frame.toggle, label);
    TEST_ASSERT_EQUAL_MESSAGE(s->frame.repeat, r.frame.repeat, label);
}

static void test_profile_round_trip_all_protocols(void)
{
    static const struct {
        ir_protocol_t protocol;
        uint16_t address, command;
        uint8_t toggle;
    } frames[] = {
        {IR_PROTO_NEC, 0x10, 0x12, 0},
        {IR_PROTO_NECX, 0x1234, 0x56, 0},
        {IR_PROTO_RC5, 0x05, 0x35, 1},
        {IR_PROTO_RC6, 0x10, 0x20, 1},
        {IR_PROTO_SIRC12, 0x01, 0x15, 0},
        {IR_PROTO_SIRC15, 0x42, 0x2A, 0},
        {IR_PROTO_SIRC20, 0x1A5, 0x33, 0},
    };
    for (size_t i = 0; i < sizeof frames / sizeof frames[0]; i++) {
        ir_signal_t s = {
            .frame = {.protocol = frames[i].protocol,
                      .address = frames[i].address,
                      .command = frames[i].command,
                      .toggle = frames[i].toggle}};
        TEST_ASSERT_EQUAL(AKN_OK, ir_encode(&s.frame, &s.timings, &s.carrier_hz));
        round_trip(&s, ir_protocol_name(frames[i].protocol));
    }
    ir_signal_t repeat = {.frame = {.protocol = IR_PROTO_NEC, .repeat = true}};
    TEST_ASSERT_EQUAL(AKN_OK, ir_encode(&repeat.frame, &repeat.timings, &repeat.carrier_hz));
    repeat.carrier_hz = 38000;
    round_trip(&repeat, "NEC repeat");

    ir_signal_t raw = {
        .carrier_hz = 38000,
        .timings = {.n = 7, .us = {3000, 700, 900, 700, 900, 700, 900}},
    };
    round_trip(&raw, "raw");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_base_rules);
    RUN_TEST(test_build_and_names);
    RUN_TEST(test_same_name);
    RUN_TEST(test_profile_round_trip_all_protocols);
    return UNITY_END();
}
