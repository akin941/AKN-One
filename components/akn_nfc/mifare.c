/*
 * mifare.c — MIFARE Classic geometry, access bits, default dictionary, auth/dump flow
 * and the dump text format (mifare.h). Pure.
 */
#include "mifare.h"
#include <stdio.h>
#include <string.h>

/* ---- default key dictionary ---------------------------------------------- */

static const mifare_key_t k_default_keys[] = {
    {"factory FFFF", {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
    {"transport A0A1", {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5}},
    {"extension D3F7", {0xD3, 0xF7, 0xD3, 0xF7, 0xD3, 0xF7}},
    {"zeroes 0000", {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {"B0B1B2B3B4B5", {0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5}},
    {"4D3A99C351DD", {0x4D, 0x3A, 0x99, 0xC3, 0x51, 0xDD}},
    {"1A982C7E459A", {0x1A, 0x98, 0x2C, 0x7E, 0x45, 0x9A}},
    {"AABBCCDDEEFF", {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF}},
    {"714C5C886E97", {0x71, 0x4C, 0x5C, 0x88, 0x6E, 0x97}},
    {"587EE5F9350F", {0x58, 0x7E, 0xE5, 0xF9, 0x35, 0x0F}},
    {"A0478CC39091", {0xA0, 0x47, 0x8C, 0xC3, 0x90, 0x91}},
    {"533CB6C723F6", {0x53, 0x3C, 0xB6, 0xC7, 0x23, 0xF6}},
    {"8FD0A4F256E9", {0x8F, 0xD0, 0xA4, 0xF2, 0x56, 0xE9}},
};

const mifare_key_t *mifare_default_keys(size_t *count)
{
    if (count != NULL) {
        *count = sizeof k_default_keys / sizeof k_default_keys[0];
    }
    return k_default_keys;
}

/* ---- geometry ------------------------------------------------------------ */

bool mifare_tech_is_classic(nfc_tech_t tech)
{
    return tech == NFC_TECH_CLASSIC_MINI || tech == NFC_TECH_CLASSIC_1K ||
           tech == NFC_TECH_CLASSIC_4K;
}

uint16_t mifare_block_count(nfc_tech_t tech)
{
    if (tech == NFC_TECH_CLASSIC_MINI) {
        return 20;
    }
    if (tech == NFC_TECH_CLASSIC_1K) {
        return 64;
    }
    return tech == NFC_TECH_CLASSIC_4K ? 256 : 0;
}

uint8_t mifare_sector_count(nfc_tech_t tech)
{
    if (tech == NFC_TECH_CLASSIC_MINI) {
        return 5;
    }
    if (tech == NFC_TECH_CLASSIC_1K) {
        return 16;
    }
    return tech == NFC_TECH_CLASSIC_4K ? 40 : 0;
}

bool mifare_block_valid(nfc_tech_t tech, uint8_t block)
{
    return (uint16_t)block < mifare_block_count(tech);
}

uint8_t mifare_sector_first_block(nfc_tech_t tech, uint8_t sector)
{
    if (sector >= mifare_sector_count(tech)) {
        return MIFARE_SECTOR_NONE;
    }
    if (tech == NFC_TECH_CLASSIC_4K && sector >= 32u) {
        return (uint8_t)(128u + (unsigned)(sector - 32u) * 16u);
    }
    return (uint8_t)(sector * 4u);
}

uint8_t mifare_sector_blocks(nfc_tech_t tech, uint8_t sector)
{
    if (sector >= mifare_sector_count(tech)) {
        return 0;
    }
    return tech == NFC_TECH_CLASSIC_4K && sector >= 32u ? 16u : 4u;
}

uint8_t mifare_block_sector(nfc_tech_t tech, uint8_t block)
{
    if (!mifare_block_valid(tech, block)) {
        return MIFARE_SECTOR_NONE;
    }
    if (tech == NFC_TECH_CLASSIC_4K && block >= 128u) {
        return (uint8_t)(32u + (unsigned)(block - 128u) / 16u);
    }
    return (uint8_t)(block / 4u);
}

bool mifare_block_is_trailer(nfc_tech_t tech, uint8_t block)
{
    uint8_t sector = mifare_block_sector(tech, block);
    if (sector == MIFARE_SECTOR_NONE) {
        return false;
    }
    uint8_t first = mifare_sector_first_block(tech, sector);
    return (uint8_t)(block - first) == (uint8_t)(mifare_sector_blocks(tech, sector) - 1u);
}

bool mifare_block_group(nfc_tech_t tech, uint8_t block, uint8_t *group)
{
    if (group == NULL || !mifare_block_valid(tech, block)) {
        return false;
    }
    uint8_t sector = mifare_block_sector(tech, block);
    uint8_t rel = (uint8_t)(block - mifare_sector_first_block(tech, sector));
    /* A 4-block sector has one condition per block; a 16-block sector groups
     * 5 blocks under each of the first three conditions and the trailer alone. */
    *group = mifare_sector_blocks(tech, sector) == 4u ? rel : (rel == 15u ? 3u : rel / 5u);
    return true;
}

/* ---- access bits --------------------------------------------------------- */

bool mifare_access_decode(const uint8_t trailer[MIFARE_BLOCK_BYTES], mifare_access_t *out)
{
    if (trailer == NULL || out == NULL) {
        return false;
    }
    memset(out, 0, sizeof *out);
    for (unsigned i = 0; i < 4u; i++) {
        unsigned c1_not = ((unsigned)trailer[6] >> i) & 1u;
        unsigned c2_not = ((unsigned)trailer[6] >> (4u + i)) & 1u;
        unsigned c3_not = ((unsigned)trailer[7] >> i) & 1u;
        unsigned c1 = ((unsigned)trailer[7] >> (4u + i)) & 1u;
        unsigned c3 = ((unsigned)trailer[8] >> (4u + i)) & 1u;
        unsigned c2 = ((unsigned)trailer[8] >> i) & 1u;
        if (((c1_not ^ c1) != 1u) || ((c2_not ^ c2) != 1u) || ((c3_not ^ c3) != 1u)) {
            return false;
        }
        out->cond[i] = (uint8_t)((c1 << 2) | (c2 << 1) | c3);
    }
    out->valid = true;
    return true;
}

/* Data-block access conditions (datasheet Table 7), indexed by C1C2C3. */
static const uint8_t k_data_read[8] = {
    MIFARE_KEYS_AB, MIFARE_KEYS_AB, MIFARE_KEYS_AB, MIFARE_KEYS_B,
    MIFARE_KEYS_AB, MIFARE_KEYS_B,  MIFARE_KEYS_AB, MIFARE_KEYS_NONE,
};
static const uint8_t k_data_write[8] = {
    MIFARE_KEYS_AB, MIFARE_KEYS_NONE, MIFARE_KEYS_NONE, MIFARE_KEYS_B,
    MIFARE_KEYS_B,  MIFARE_KEYS_NONE, MIFARE_KEYS_B,   MIFARE_KEYS_NONE,
};

/* Sector-trailer permissions (datasheet Table 8), indexed by C1C2C3. Key A is
 * never readable. */
static const uint8_t k_trailer_key_a_write[8] = {
    MIFARE_KEYS_A, MIFARE_KEYS_A, MIFARE_KEYS_NONE, MIFARE_KEYS_B,
    MIFARE_KEYS_B, MIFARE_KEYS_NONE, MIFARE_KEYS_NONE, MIFARE_KEYS_NONE,
};
static const uint8_t k_trailer_access_write[8] = {
    MIFARE_KEYS_NONE, MIFARE_KEYS_A, MIFARE_KEYS_NONE, MIFARE_KEYS_B,
    MIFARE_KEYS_NONE, MIFARE_KEYS_NONE, MIFARE_KEYS_NONE, MIFARE_KEYS_NONE,
};
static const uint8_t k_trailer_key_b_read[8] = {
    MIFARE_KEYS_A, MIFARE_KEYS_A, MIFARE_KEYS_A, MIFARE_KEYS_NONE,
    MIFARE_KEYS_NONE, MIFARE_KEYS_NONE, MIFARE_KEYS_NONE, MIFARE_KEYS_NONE,
};
static const uint8_t k_trailer_key_b_write[8] = {
    MIFARE_KEYS_A, MIFARE_KEYS_A, MIFARE_KEYS_NONE, MIFARE_KEYS_B,
    MIFARE_KEYS_B, MIFARE_KEYS_NONE, MIFARE_KEYS_NONE, MIFARE_KEYS_NONE,
};

static mifare_key_mask_t mask_of(const uint8_t table[8], uint8_t cond)
{
    return (mifare_key_mask_t)table[cond & 7u];
}

mifare_key_mask_t mifare_data_read_keys(uint8_t cond)
{
    return mask_of(k_data_read, cond);
}

mifare_key_mask_t mifare_data_write_keys(uint8_t cond)
{
    return mask_of(k_data_write, cond);
}

mifare_key_mask_t mifare_trailer_key_a_write_keys(uint8_t cond)
{
    return mask_of(k_trailer_key_a_write, cond);
}

mifare_key_mask_t mifare_trailer_access_write_keys(uint8_t cond)
{
    return mask_of(k_trailer_access_write, cond);
}

mifare_key_mask_t mifare_trailer_key_b_read_keys(uint8_t cond)
{
    return mask_of(k_trailer_key_b_read, cond);
}

mifare_key_mask_t mifare_trailer_key_b_write_keys(uint8_t cond)
{
    return mask_of(k_trailer_key_b_write, cond);
}

/* ---- command codec ------------------------------------------------------- */

void mifare_auth_frame(bool key_b, uint8_t block, const uint8_t key[MIFARE_KEY_BYTES],
                       uint8_t out[8])
{
    out[0] = key_b ? MIFARE_CMD_AUTH_B : MIFARE_CMD_AUTH_A;
    out[1] = block;
    memcpy(out + 2, key, MIFARE_KEY_BYTES);
}

void mifare_read_command(uint8_t block, uint8_t out[2])
{
    out[0] = MIFARE_CMD_READ;
    out[1] = block;
}

void mifare_write_command(uint8_t block, uint8_t out[2])
{
    out[0] = MIFARE_CMD_WRITE;
    out[1] = block;
}

void mifare_halt_command(uint8_t out[2])
{
    out[0] = MIFARE_CMD_HALT;
    out[1] = 0x00;
}

/* ---- dictionary auth / dump flow ----------------------------------------- */

void mifare_session_init(mifare_session_t *s, const nfc_tag_t *tag)
{
    memset(s, 0, sizeof *s);
    s->tech = tag != NULL ? tag->tech : NFC_TECH_UNKNOWN;
    if (tag != NULL) {
        s->tag = *tag;
    }
    memset(s->index, 0xFF, sizeof s->index);
    s->authed_sector = MIFARE_SECTOR_NONE;
}

/* Re-selects the session's tag after a failed auth put it in IDLE: the same
 * UID must answer. */
static akn_err_t reactivate(rc522_t *d, const mifare_session_t *s)
{
    bool found = false;
    nfc_tag_t now;
    memset(&now, 0, sizeof now);
    AKN_CHECK_RET(rc522_activate(d, &found, &now));
    if (!found) {
        return AKN_ERR_NOT_FOUND;
    }
    if (now.uid_len != s->tag.uid_len ||
        memcmp(now.uid, s->tag.uid, s->tag.uid_len) != 0) {
        return AKN_ERR_STATE;
    }
    return AKN_OK;
}

/*
 * One authentication attempt. *matched is true only when the chip reports
 * Crypto1 on. A rejected key leaves the tag in IDLE; the card is re-selected
 * and the attempt is reported as a normal miss. Card removal, another card,
 * a timeout or a transport error is returned.
 */
static akn_err_t try_key(rc522_t *d, const mifare_session_t *s, uint8_t sector, bool key_b,
                         const uint8_t key[MIFARE_KEY_BYTES], bool *matched)
{
    *matched = false;
    uint8_t block = mifare_sector_first_block(s->tech, sector);
    if (block == MIFARE_SECTOR_NONE) {
        return AKN_ERR_INVALID_ARG;
    }
    rc522_auth_result_t res = RC522_AUTH_ERROR;
    akn_err_t err = rc522_authenticate(d, block, key_b, key, &res);
    if (err == AKN_ERR_INVALID_ARG) {
        return err;
    }
    if (err == AKN_ERR_NOT_FOUND || res == RC522_AUTH_NO_ANSWER) {
        /* No answer: a rejected key may have put the card in IDLE, or it left. */
        return reactivate(d, s);
    }
    if (err != AKN_OK) {
        return err;
    }
    if (res == RC522_AUTH_OK) {
        *matched = true;
        return AKN_OK;
    }
    return reactivate(d, s);
}

static akn_err_t auth_with_stored(rc522_t *d, mifare_session_t *s, uint8_t sector, bool *ok)
{
    *ok = false;
    if (s->kind[sector] == MIFARE_KEY_NONE) {
        return AKN_OK;
    }
    bool matched = false;
    AKN_CHECK_RET(try_key(d, s, sector, s->kind[sector] == MIFARE_KEY_B, s->key[sector],
                          &matched));
    *ok = matched;
    return AKN_OK;
}

akn_err_t mifare_auth_sector(rc522_t *d, mifare_session_t *s, uint8_t sector)
{
    if (d == NULL || s == NULL || !mifare_tech_is_classic(s->tech) ||
        sector >= mifare_sector_count(s->tech)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s->authed_sector == sector) {
        return AKN_OK;
    }
    bool ok = false;
    AKN_CHECK_RET(auth_with_stored(d, s, sector, &ok));
    if (ok) {
        s->authed_sector = sector;
        return AKN_OK;
    }
    if (s->kind[sector] != MIFARE_KEY_NONE) {
        /* The stored key was changed on the card: search again. */
        s->kind[sector] = MIFARE_KEY_NONE;
        s->index[sector] = 0xFF;
        memset(s->key[sector], 0, MIFARE_KEY_BYTES);
    }
    size_t nkeys = 0;
    const mifare_key_t *keys = mifare_default_keys(&nkeys);
    for (size_t i = 0; i < nkeys; i++) {
        bool matched = false;
        AKN_CHECK_RET(try_key(d, s, sector, false, keys[i].key, &matched));
        if (matched) {
            s->kind[sector] = MIFARE_KEY_A;
            s->index[sector] = (uint8_t)i;
            memcpy(s->key[sector], keys[i].key, MIFARE_KEY_BYTES);
            s->authed_sector = sector;
            return AKN_OK;
        }
        AKN_CHECK_RET(try_key(d, s, sector, true, keys[i].key, &matched));
        if (matched) {
            s->kind[sector] = MIFARE_KEY_B;
            s->index[sector] = (uint8_t)i;
            memcpy(s->key[sector], keys[i].key, MIFARE_KEY_BYTES);
            s->authed_sector = sector;
            return AKN_OK;
        }
    }
    s->authed_sector = MIFARE_SECTOR_NONE;
    return AKN_ERR_NOT_SUPPORTED;
}

static akn_err_t ensure_sector(rc522_t *d, mifare_session_t *s, uint8_t block)
{
    uint8_t sector = mifare_block_sector(s->tech, block);
    if (sector == MIFARE_SECTOR_NONE) {
        return AKN_ERR_INVALID_ARG;
    }
    return mifare_auth_sector(d, s, sector);
}

akn_err_t mifare_read_block(rc522_t *d, mifare_session_t *s, uint8_t block,
                            uint8_t out[MIFARE_BLOCK_BYTES])
{
    if (d == NULL || s == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!mifare_tech_is_classic(s->tech)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (!mifare_block_valid(s->tech, block)) {
        return AKN_ERR_INVALID_ARG;
    }
    AKN_CHECK_RET(ensure_sector(d, s, block));
    return rc522_read_block(d, block, out);
}

akn_err_t mifare_write_block(rc522_t *d, mifare_session_t *s, uint8_t block,
                             const uint8_t data[MIFARE_BLOCK_BYTES], bool trailer_armed)
{
    if (d == NULL || s == NULL || data == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!mifare_tech_is_classic(s->tech)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (!mifare_block_valid(s->tech, block)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (mifare_block_is_trailer(s->tech, block) && !trailer_armed) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    AKN_CHECK_RET(ensure_sector(d, s, block));
    return rc522_write_block(d, block, data);
}

void mifare_dump_init(mifare_dump_t *out, const nfc_tag_t *tag)
{
    memset(out, 0, sizeof *out);
    if (tag != NULL) {
        out->tag = *tag;
        out->n_blocks = mifare_block_count(tag->tech);
    }
    memset(out->sector_index, 0xFF, sizeof out->sector_index);
}

akn_err_t mifare_dump_card(rc522_t *d, const nfc_tag_t *tag, mifare_dump_t *out)
{
    if (d == NULL || tag == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!mifare_tech_is_classic(tag->tech)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    mifare_dump_init(out, tag);
    mifare_session_t s;
    mifare_session_init(&s, tag);
    uint8_t sectors = mifare_sector_count(tag->tech);
    for (uint8_t sec = 0; sec < sectors; sec++) {
        akn_err_t err = mifare_auth_sector(d, &s, sec);
        if (err == AKN_ERR_NOT_SUPPORTED) {
            out->sectors_failed++;
            s.authed_sector = MIFARE_SECTOR_NONE;
            continue;
        }
        AKN_CHECK_RET(err);
        out->sector_kind[sec] = s.kind[sec];
        out->sector_index[sec] = s.index[sec];
        memcpy(out->sector_key[sec], s.key[sec], MIFARE_KEY_BYTES);
        out->sectors_authed++;
        uint8_t first = mifare_sector_first_block(tag->tech, sec);
        uint8_t count = mifare_sector_blocks(tag->tech, sec);
        bool broken = false;
        for (uint8_t i = 0; i < count; i++) {
            uint8_t block = (uint8_t)(first + i);
            err = rc522_read_block(d, block, out->mem[block]);
            if (err == AKN_OK) {
                out->blocks_read++;
                continue;
            }
            if (err == AKN_ERR_NOT_FOUND || err == AKN_ERR_TIMEOUT) {
                rc522_deauthenticate(d);
                return err; /* card removed or chip lost: abort with partial data */
            }
            /* The tag refused this block (access bits): stop this sector and
             * select the card again for the next one. */
            out->sectors_failed++;
            s.authed_sector = MIFARE_SECTOR_NONE;
            rc522_deauthenticate(d);
            err = reactivate(d, &s);
            if (err != AKN_OK) {
                return err;
            }
            broken = true;
            break;
        }
        if (!broken) {
            out->sector_ok[sec] = 1;
        }
    }
    rc522_deauthenticate(d);
    return AKN_OK;
}

/* ---- dump text format ---------------------------------------------------- */

static const char k_hex[] = "0123456789ABCDEF";

static size_t hex_bytes(const uint8_t *b, size_t n, char *out)
{
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = k_hex[b[i] >> 4];
        out[2 * i + 1] = k_hex[b[i] & 0x0Fu];
    }
    out[2 * n] = '\0';
    return 2 * n;
}

#define DUMP_FIELDS 10

static size_t dump_line_at(const mifare_dump_t *d, size_t i, char *line)
{
    char hex[2 * MIFARE_BLOCK_BYTES + 1];
    size_t sec = (size_t)mifare_sector_count(d->tag.tech);
    switch (i) {
        case 0:
            return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "akn-mifare 2\n");
        case 1:
            (void)hex_bytes(d->tag.uid, d->tag.uid_len, hex);
            return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "uid %s\n", hex);
        case 2:
            return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "atqa %04X\n",
                                    (unsigned)d->tag.atqa);
        case 3:
            return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "sak %02X\n",
                                    (unsigned)d->tag.sak);
        case 4:
            return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "tech %s\n",
                                    nfc_tech_name(d->tag.tech));
        case 5:
            return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "blocks %u\n",
                                    (unsigned)d->n_blocks);
        case 6:
            return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "sectors %u\n", (unsigned)sec);
        case 7:
            return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "date uptime %lus\n",
                                    (unsigned long)d->uptime_s);
        case 8:
            return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "keys %u\n",
                                    (unsigned)d->sectors_authed);
        case 9:
            return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "failed %u\n",
                                    (unsigned)d->sectors_failed);
        default:
            break;
    }
    size_t rel = i - DUMP_FIELDS;
    if (rel < sec) {
        const char *kind = d->sector_kind[rel] == MIFARE_KEY_A
                               ? "A"
                               : (d->sector_kind[rel] == MIFARE_KEY_B ? "B" : "-");
        uint8_t idx = d->sector_kind[rel] == MIFARE_KEY_NONE ? 0xFFu : d->sector_index[rel];
        (void)hex_bytes(d->sector_key[rel], MIFARE_KEY_BYTES, hex);
        return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "sector %u key %s %u %s %s\n",
                                (unsigned)rel, kind, (unsigned)idx, hex,
                                d->sector_ok[rel] ? "ok" : "fail");
    }
    rel -= sec;
    (void)hex_bytes(d->mem[rel], MIFARE_BLOCK_BYTES, hex);
    return (size_t)snprintf(line, MIFARE_DUMP_LINE_MAX, "block %u %s\n", (unsigned)rel, hex);
}

size_t mifare_dump_format(const mifare_dump_t *d, size_t *cursor, char *out, size_t cap)
{
    if (d == NULL || cursor == NULL || out == NULL || cap < MIFARE_DUMP_LINE_MAX ||
        d->tag.uid_len > NFC_UID_MAX || d->n_blocks > MIFARE_MAX_BLOCKS ||
        !mifare_tech_is_classic(d->tag.tech)) {
        return 0;
    }
    size_t sectors = (size_t)mifare_sector_count(d->tag.tech);
    size_t total = DUMP_FIELDS + sectors + (size_t)d->n_blocks;
    size_t n = 0;
    out[0] = '\0';
    while (*cursor < total) {
        char line[MIFARE_DUMP_LINE_MAX];
        size_t len = dump_line_at(d, *cursor, line);
        if (n + len + 1 > cap) {
            break;
        }
        memcpy(out + n, line, len + 1);
        n += len;
        (*cursor)++;
    }
    return n;
}

bool mifare_dump_name_scan(uint32_t *highest, const char *name)
{
    if (highest == NULL || name == NULL || strlen(name) != 11 || strncmp(name, "mf_", 3) != 0 ||
        strcmp(name + 7, ".mfd") != 0) {
        return false;
    }
    uint32_t n = 0;
    for (int i = 3; i < 7; i++) {
        if (name[i] < '0' || name[i] > '9') {
            return false;
        }
        n = n * 10u + (uint32_t)(name[i] - '0');
    }
    if (n > *highest) {
        *highest = n;
    }
    return true;
}

akn_err_t mifare_dump_name_next(uint32_t highest, char *out, size_t len)
{
    if (out == NULL || len < 12) {
        return AKN_ERR_INVALID_ARG;
    }
    if (highest + 1 >= MIFARE_DUMP_NAME_MAX) {
        return AKN_ERR_NO_SPACE;
    }
    (void)snprintf(out, len, "mf_%04u.mfd", (unsigned)(highest + 1));
    return AKN_OK;
}

/* ---- dump parser --------------------------------------------------------- */

static int hex_digit(char c)
{
    const char *p = c != '\0' ? strchr(k_hex, c) : NULL;
    return p != NULL ? (int)(p - k_hex) : -1;
}

static bool parse_hex(const char *s, size_t slen, uint8_t *out, size_t n)
{
    if (slen != 2 * n) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        int hi = hex_digit(s[2 * i]);
        int lo = hex_digit(s[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static bool parse_u32(const char *s, size_t slen, uint32_t *out)
{
    if (slen == 0 || slen > 10 || (slen > 1 && s[0] == '0')) {
        return false;
    }
    uint64_t v = 0;
    for (size_t i = 0; i < slen; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
        v = v * 10u + (uint64_t)(s[i] - '0');
        if (v > UINT32_MAX) {
            return false;
        }
    }
    *out = (uint32_t)v;
    return true;
}

static bool parse_dec(const char *s, size_t slen, unsigned max, unsigned *out)
{
    uint32_t v = 0;
    if (!parse_u32(s, slen, &v) || v > max) {
        return false;
    }
    *out = (unsigned)v;
    return true;
}

/* "key value": the value of a line that starts with key and one space. */
static bool field(const char *line, size_t n, const char *key, const char **value, size_t *vlen)
{
    size_t k = strlen(key);
    if (n <= k + 1 || memcmp(line, key, k) != 0 || line[k] != ' ') {
        return false;
    }
    *value = line + k + 1;
    *vlen = n - k - 1;
    return true;
}

/* Single-space separated tokens; no empty or trailing token. */
static int tokens(const char *s, size_t n, const char **tok, size_t *tlen, int max)
{
    int count = 0;
    size_t pos = 0;
    while (pos < n) {
        if (count == max) {
            return -1;
        }
        const char *start = s + pos;
        const char *sp = memchr(start, ' ', n - pos);
        size_t len = sp != NULL ? (size_t)(sp - start) : n - pos;
        if (len == 0 || (sp != NULL && (size_t)(sp - start) + 1 == n - pos)) {
            return -1; /* empty token or trailing space */
        }
        tok[count] = start;
        tlen[count] = len;
        count++;
        pos += len + (sp != NULL ? 1u : 0u);
    }
    return count;
}

static bool parse_tech(const char *v, size_t vlen, nfc_tech_t *out)
{
    for (int t = 0; t < NFC_TECH_COUNT; t++) {
        const char *name = nfc_tech_name((nfc_tech_t)t);
        if (mifare_tech_is_classic((nfc_tech_t)t) && strlen(name) == vlen &&
            memcmp(name, v, vlen) == 0) {
            *out = (nfc_tech_t)t;
            return true;
        }
    }
    return false;
}

static akn_err_t parse_sector_line(mifare_dump_parser_t *p, const char *line, size_t n,
                                   size_t want)
{
    const char *v;
    size_t vlen;
    if (!field(line, n, "sector", &v, &vlen)) {
        return AKN_ERR_INVALID_ARG;
    }
    const char *tok[6];
    size_t tlen[6];
    if (tokens(v, vlen, tok, tlen, 6) != 6) {
        return AKN_ERR_INVALID_ARG;
    }
    unsigned num;
    if (!parse_dec(tok[0], tlen[0], MIFARE_MAX_SECTORS - 1, &num) || num != want) {
        return AKN_ERR_INVALID_ARG;
    }
    if (tlen[1] != 3 || memcmp(tok[1], "key", 3) != 0 || tlen[2] != 1) {
        return AKN_ERR_INVALID_ARG;
    }
    mifare_key_kind_t kind;
    if (tok[2][0] == 'A') {
        kind = MIFARE_KEY_A;
    } else if (tok[2][0] == 'B') {
        kind = MIFARE_KEY_B;
    } else if (tok[2][0] == '-') {
        kind = MIFARE_KEY_NONE;
    } else {
        return AKN_ERR_INVALID_ARG;
    }
    unsigned idx;
    if (!parse_dec(tok[3], tlen[3], 255, &idx)) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t key[MIFARE_KEY_BYTES];
    if (!parse_hex(tok[4], tlen[4], key, MIFARE_KEY_BYTES)) {
        return AKN_ERR_INVALID_ARG;
    }
    bool ok;
    if (tlen[5] == 2 && memcmp(tok[5], "ok", 2) == 0) {
        ok = true;
    } else if (tlen[5] == 4 && memcmp(tok[5], "fail", 4) == 0) {
        ok = false;
    } else {
        return AKN_ERR_INVALID_ARG;
    }
    if (kind == MIFARE_KEY_NONE) {
        static const uint8_t zero[MIFARE_KEY_BYTES] = {0};
        if (idx != 255 || ok || memcmp(key, zero, MIFARE_KEY_BYTES) != 0) {
            return AKN_ERR_INVALID_ARG;
        }
    } else {
        size_t nkeys = 0;
        const mifare_key_t *keys = mifare_default_keys(&nkeys);
        if (idx >= nkeys || memcmp(key, keys[idx].key, MIFARE_KEY_BYTES) != 0) {
            return AKN_ERR_INVALID_ARG;
        }
        p->parsed_authed++;
    }
    if (!ok) {
        p->parsed_failed++;
    }
    mifare_dump_t *d = p->out;
    d->sector_kind[want] = (uint8_t)kind;
    d->sector_index[want] = kind == MIFARE_KEY_NONE ? 0xFFu : (uint8_t)idx;
    memcpy(d->sector_key[want], key, MIFARE_KEY_BYTES);
    d->sector_ok[want] = ok ? 1u : 0u;
    p->next_sector++;
    return AKN_OK;
}

static akn_err_t parse_block_line(mifare_dump_parser_t *p, const char *line, size_t n,
                                  size_t want)
{
    const char *v;
    size_t vlen;
    if (!field(line, n, "block", &v, &vlen)) {
        return AKN_ERR_INVALID_ARG;
    }
    const char *tok[2];
    size_t tlen[2];
    if (tokens(v, vlen, tok, tlen, 2) != 2) {
        return AKN_ERR_INVALID_ARG;
    }
    unsigned num;
    if (!parse_dec(tok[0], tlen[0], MIFARE_MAX_BLOCKS - 1, &num) || num != want) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!parse_hex(tok[1], tlen[1], p->out->mem[want], MIFARE_BLOCK_BYTES)) {
        return AKN_ERR_INVALID_ARG;
    }
    p->next_block++;
    return AKN_OK;
}

static akn_err_t parse_line(mifare_dump_parser_t *p)
{
    const char *line = p->line;
    size_t n = p->line_len;
    mifare_dump_t *d = p->out;
    const char *v;
    size_t vlen;
    unsigned num;
    if (p->line_no >= DUMP_FIELDS + p->sectors + p->blocks) {
        return AKN_ERR_INVALID_ARG; /* trailing data */
    }
    switch (p->line_no) {
        case 0:
            if (n != 12 || memcmp(line, "akn-mifare 2", 12) != 0) {
                return AKN_ERR_INVALID_ARG;
            }
            break;
        case 1: {
            if (!field(line, n, "uid", &v, &vlen) ||
                (vlen != 8 && vlen != 14 && vlen != 20) ||
                !parse_hex(v, vlen, d->tag.uid, vlen / 2)) {
                return AKN_ERR_INVALID_ARG;
            }
            d->tag.uid_len = (uint8_t)(vlen / 2);
            break;
        }
        case 2: {
            uint8_t two[2];
            if (!field(line, n, "atqa", &v, &vlen) || !parse_hex(v, vlen, two, 2)) {
                return AKN_ERR_INVALID_ARG;
            }
            d->tag.atqa = (uint16_t)((two[0] << 8) | two[1]);
            break;
        }
        case 3:
            if (!field(line, n, "sak", &v, &vlen) ||
                !parse_hex(v, vlen, &d->tag.sak, 1)) {
                return AKN_ERR_INVALID_ARG;
            }
            break;
        case 4:
            if (!field(line, n, "tech", &v, &vlen) ||
                !parse_tech(v, vlen, &d->tag.tech)) {
                return AKN_ERR_INVALID_ARG;
            }
            break;
        case 5:
            if (!field(line, n, "blocks", &v, &vlen) ||
                !parse_dec(v, vlen, MIFARE_MAX_BLOCKS, &num) ||
                num != mifare_block_count(d->tag.tech)) {
                return AKN_ERR_INVALID_ARG;
            }
            d->n_blocks = (uint16_t)num;
            p->blocks = num;
            break;
        case 6:
            if (!field(line, n, "sectors", &v, &vlen) ||
                !parse_dec(v, vlen, MIFARE_MAX_SECTORS, &num) ||
                num != mifare_sector_count(d->tag.tech)) {
                return AKN_ERR_INVALID_ARG;
            }
            p->sectors = num;
            break;
        case 7: {
            if (!field(line, n, "date", &v, &vlen)) {
                return AKN_ERR_INVALID_ARG;
            }
            const char *tok[2];
            size_t tlen[2];
            if (tokens(v, vlen, tok, tlen, 2) != 2 || tlen[0] != 6 ||
                memcmp(tok[0], "uptime", 6) != 0 || tlen[1] < 2 || tok[1][tlen[1] - 1] != 's') {
                return AKN_ERR_INVALID_ARG;
            }
            uint32_t up = 0;
            if (!parse_u32(tok[1], tlen[1] - 1, &up)) {
                return AKN_ERR_INVALID_ARG;
            }
            d->uptime_s = up;
            break;
        }
        case 8:
            if (!field(line, n, "keys", &v, &vlen) ||
                !parse_dec(v, vlen, MIFARE_MAX_SECTORS, &num)) {
                return AKN_ERR_INVALID_ARG;
            }
            p->meta_keys = num;
            p->have_keys = true;
            break;
        case 9:
            if (!field(line, n, "failed", &v, &vlen) ||
                !parse_dec(v, vlen, MIFARE_MAX_SECTORS, &num)) {
                return AKN_ERR_INVALID_ARG;
            }
            p->meta_failed = num;
            p->have_failed = true;
            break;
        default: {
            akn_err_t err = p->line_no < DUMP_FIELDS + p->sectors
                                ? parse_sector_line(p, line, n, p->line_no - DUMP_FIELDS)
                                : parse_block_line(p, line, n,
                                                   p->line_no - DUMP_FIELDS - p->sectors);
            if (err != AKN_OK) {
                return err;
            }
            break;
        }
    }
    p->line_no++;
    return AKN_OK;
}

void mifare_dump_parse_init(mifare_dump_parser_t *p, mifare_dump_t *out)
{
    if (p == NULL) {
        return;
    }
    memset(p, 0, sizeof *p);
    p->out = out;
    if (out != NULL) {
        memset(out, 0, sizeof *out);
        memset(out->sector_index, 0xFF, sizeof out->sector_index);
    }
}

akn_err_t mifare_dump_parse_feed(mifare_dump_parser_t *p, const char *data, size_t len)
{
    if (p == NULL || p->out == NULL || (data == NULL && len > 0)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (p->failed) {
        return AKN_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < len; i++) {
        char c = data[i];
        if (c == '\n') {
            akn_err_t err = parse_line(p);
            if (err != AKN_OK) {
                p->failed = true;
                return err;
            }
            p->line_len = 0;
        } else if (c == '\r') {
            p->failed = true;
            return AKN_ERR_INVALID_ARG;
        } else {
            if (p->line_len >= sizeof p->line - 1) {
                p->failed = true;
                return AKN_ERR_INVALID_ARG;
            }
            p->line[p->line_len++] = c;
        }
    }
    return AKN_OK;
}

akn_err_t mifare_dump_parse_finish(mifare_dump_parser_t *p)
{
    if (p == NULL || p->out == NULL || p->failed) {
        return AKN_ERR_INVALID_ARG;
    }
    if (p->line_len > 0) {
        akn_err_t err = parse_line(p);
        if (err != AKN_OK) {
            p->failed = true;
            return err;
        }
        p->line_len = 0;
    }
    if (p->line_no != DUMP_FIELDS + p->sectors + p->blocks || !p->have_keys ||
        !p->have_failed || p->meta_keys != p->parsed_authed ||
        p->meta_failed != p->parsed_failed) {
        p->failed = true;
        return AKN_ERR_INVALID_ARG;
    }
    mifare_dump_t *d = p->out;
    d->sectors_authed = (uint8_t)p->parsed_authed;
    d->sectors_failed = (uint8_t)p->parsed_failed;
    uint16_t read = 0;
    for (size_t sec = 0; sec < p->sectors; sec++) {
        if (d->sector_ok[sec]) {
            read = (uint16_t)(read + mifare_sector_blocks(d->tag.tech, (uint8_t)sec));
        }
    }
    d->blocks_read = read;
    return AKN_OK;
}

akn_err_t mifare_dump_parse(const char *text, size_t len, mifare_dump_t *out)
{
    if (text == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    mifare_dump_parser_t p;
    mifare_dump_parse_init(&p, out);
    akn_err_t err = mifare_dump_parse_feed(&p, text, len);
    if (err != AKN_OK) {
        return err;
    }
    return mifare_dump_parse_finish(&p);
}
