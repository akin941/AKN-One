/*
 * hid_keymap.c — the US key map (TASKS.md STARK-1201, ADR-0036 §5). See hid_keymap.h.
 *
 * NOTE: letters and digits are computed from their usage ranges (a-z 0x04-0x1D, 1-9 0x1E-0x26,
 * 0 0x27). The rest of printable ASCII is one table of (character, usage, shift). The reference
 * generator builds the same map from the usage rows instead.
 */
#include "hid_keymap.h"

#define USAGE_A     0x04u
#define USAGE_1     0x1Eu
#define USAGE_0     0x27u
#define USAGE_SPACE 0x2Cu
#define USAGE_F1    0x3Au

typedef struct {
    char c;
    uint8_t usage;
    bool shift;
} punct_t;

static const punct_t k_punct[] = {
    {' ', USAGE_SPACE, false}, {'!', 0x1Eu, true},  {'"', 0x34u, true},  {'#', 0x20u, true},
    {'$', 0x21u, true},        {'%', 0x22u, true},  {'&', 0x24u, true},  {'\'', 0x34u, false},
    {'(', 0x26u, true},        {')', 0x27u, true},  {'*', 0x25u, true},  {'+', 0x2Eu, true},
    {',', 0x36u, false},       {'-', 0x2Du, false}, {'.', 0x37u, false}, {'/', 0x38u, false},
    {':', 0x33u, true},        {';', 0x33u, false}, {'<', 0x36u, true},  {'=', 0x2Eu, false},
    {'>', 0x37u, true},        {'?', 0x38u, true},  {'@', 0x1Fu, true},  {'[', 0x2Fu, false},
    {'\\', 0x31u, false},      {']', 0x30u, false}, {'^', 0x23u, true},  {'_', 0x2Du, true},
    {'`', 0x35u, false},       {'{', 0x2Fu, true},  {'|', 0x31u, true},  {'}', 0x30u, true},
    {'~', 0x35u, true},
};

typedef struct {
    const char *name;
    uint8_t usage;
    uint8_t mod;
} name_t;

static const name_t k_names[] = {
    {"ENTER", 0x28u, 0u},       {"ESC", 0x29u, 0u},           {"BACKSPACE", 0x2Au, 0u},
    {"TAB", 0x2Bu, 0u},         {"SPACE", 0x2Cu, 0u},         {"INSERT", 0x49u, 0u},
    {"HOME", 0x4Au, 0u},        {"PGUP", 0x4Bu, 0u},          {"DELETE", 0x4Cu, 0u},
    {"END", 0x4Du, 0u},         {"PGDN", 0x4Eu, 0u},          {"RIGHT", 0x4Fu, 0u},
    {"LEFT", 0x50u, 0u},        {"DOWN", 0x51u, 0u},          {"UP", 0x52u, 0u},
    {"CTRL", 0u, HID_MOD_CTRL}, {"SHIFT", 0u, HID_MOD_SHIFT}, {"ALT", 0u, HID_MOD_ALT},
    {"GUI", 0u, HID_MOD_GUI},
};

static char upper(char c)
{
    unsigned char u = (unsigned char)c;
    if (u >= (unsigned char)'a' && u <= (unsigned char)'z') {
        u = (unsigned char)(u - 0x20u);
    }
    return (char)u;
}

/* A letter or digit's usage, unshifted; 0 for anything else. */
static uint8_t alnum_usage(char c)
{
    char u = upper(c);
    if (u >= 'A' && u <= 'Z') {
        return (uint8_t)(USAGE_A + (uint8_t)(u - 'A'));
    }
    if (c >= '1' && c <= '9') {
        return (uint8_t)(USAGE_1 + (uint8_t)(c - '1'));
    }
    if (c == '0') {
        return USAGE_0;
    }
    return 0u;
}

bool hid_keymap_ascii(char c, hid_key_t *out)
{
    uint8_t usage = alnum_usage(c);
    if (usage != 0u) {
        out->usage = usage;
        out->shift = (c >= 'A' && c <= 'Z');
        return true;
    }
    for (size_t i = 0u; i < sizeof k_punct / sizeof k_punct[0]; i++) {
        if (k_punct[i].c == c) {
            out->usage = k_punct[i].usage;
            out->shift = k_punct[i].shift;
            return true;
        }
    }
    return false;
}

static bool name_equal(const char *table, const char *name, size_t len)
{
    size_t i = 0u;
    for (; i < len; i++) {
        if (table[i] == '\0' || upper(name[i]) != table[i]) {
            return false;
        }
    }
    return table[i] == '\0';
}

/* F1-F12: 'F' then 1-12 with no leading zero. */
static uint8_t function_usage(const char *name, size_t len)
{
    if (len < 2u || len > 3u || upper(name[0]) != 'F' || name[1] < '1' || name[1] > '9') {
        return 0u;
    }
    unsigned n = (unsigned)(name[1] - '0');
    if (len == 3u) {
        if (name[2] < '0' || name[2] > '9') {
            return 0u;
        }
        n = n * 10u + (unsigned)(name[2] - '0');
    }
    return (n >= 1u && n <= 12u) ? (uint8_t)(USAGE_F1 + n - 1u) : 0u;
}

bool hid_keymap_name(const char *name, size_t len, uint8_t *usage, uint8_t *mod)
{
    if (name == NULL || len == 0u) {
        return false;
    }
    if (len == 1u) {
        uint8_t u = alnum_usage(name[0]);
        if (u == 0u) {
            return false;
        }
        *usage = u;
        *mod = 0u;
        return true;
    }
    uint8_t f = function_usage(name, len);
    if (f != 0u) {
        *usage = f;
        *mod = 0u;
        return true;
    }
    for (size_t i = 0u; i < sizeof k_names / sizeof k_names[0]; i++) {
        if (name_equal(k_names[i].name, name, len)) {
            *usage = k_names[i].usage;
            *mod = k_names[i].mod;
            return true;
        }
    }
    return false;
}

bool hid_keymap_char(uint8_t mods, uint8_t usage, char *out)
{
    if (mods != 0u && mods != HID_MOD_SHIFT) {
        return false;
    }
    for (unsigned c = 0x20u; c <= 0x7Eu; c++) {
        hid_key_t k;
        if (hid_keymap_ascii((char)c, &k) && k.usage == usage &&
            k.shift == (mods == HID_MOD_SHIFT)) {
            *out = (char)c;
            return true;
        }
    }
    return false;
}
