/*
 * mifare.h — private to akn_nfc: MIFARE Classic geometry, access bits, the default key
 * dictionary, the dictionary auth/dump flow and the dump text format (TASKS.md AKN-0013,
 * ADR-0054). Pure: Crypto1 is performed by the MFRC522 RF chip (MFAuthent, rc522.h), so
 * this core has no Crypto1/PRNG/parity cipher code; it builds the commands, checks access
 * bits, walks the dictionary and owns the timeout/card-removed flow.
 *
 * SECURITY_SCOPE §3.4, ADR-0054: sector trailer writes are refused unless the caller
 * explicitly arms them (trailer_armed true) after a confirmation; there is no card
 * emulation or UID change (the MFRC522 hardware cannot).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nfc_types.h"
#include "rc522.h"
#include "akn_err.h"

#define MIFARE_BLOCK_BYTES 16u
#define MIFARE_KEY_BYTES   6u
#define MIFARE_MAX_BLOCKS  256u /* Classic 4K */
#define MIFARE_MAX_SECTORS 40u
#define MIFARE_SECTOR_NONE 0xFFu

/* MIFARE Classic commands (NXP MF1S50/MF1S70 datasheets). */
#define MIFARE_CMD_READ   0x30u
#define MIFARE_CMD_WRITE  0xA0u
#define MIFARE_CMD_AUTH_A 0x60u
#define MIFARE_CMD_AUTH_B 0x61u
#define MIFARE_CMD_HALT   0x50u

/* One key in the built-in dictionary. */
typedef struct {
    const char *name;
    uint8_t key[MIFARE_KEY_BYTES];
} mifare_key_t;

/* The built-in default key list (spec-derived: factory / widely documented defaults). */
const mifare_key_t *mifare_default_keys(size_t *count);

/* ---- geometry ------------------------------------------------------------ */

/* Classic Mini (5 sectors x 4 blocks), Classic 1K (16 x 4), Classic 4K
 * (32 x 4 + 8 x 16). */
bool mifare_tech_is_classic(nfc_tech_t tech);
uint16_t mifare_block_count(nfc_tech_t tech);
uint8_t mifare_sector_count(nfc_tech_t tech);
bool mifare_block_valid(nfc_tech_t tech, uint8_t block);
uint8_t mifare_block_sector(nfc_tech_t tech, uint8_t block); /* MIFARE_SECTOR_NONE if invalid */
uint8_t mifare_sector_first_block(nfc_tech_t tech, uint8_t sector);
uint8_t mifare_sector_blocks(nfc_tech_t tech, uint8_t sector);
bool mifare_block_is_trailer(nfc_tech_t tech, uint8_t block);
/* Access-condition group of a block inside its sector (0..3): for a 4-block
 * sector the block index, for a 16-block sector 0..4 -> 0, 5..9 -> 1,
 * 10..14 -> 2, trailer (15) -> 3. */
bool mifare_block_group(nfc_tech_t tech, uint8_t block, uint8_t *group);

/* ---- access bits --------------------------------------------------------- */

/* Decoded access bits of a sector trailer: cond[i] is the 3-bit condition
 * (C1 C2 C3, values 0..7) of group i (0..3). valid false when the inverted
 * copies disagree (a corrupt trailer). */
typedef struct {
    bool valid;
    uint8_t cond[4];
} mifare_access_t;

bool mifare_access_decode(const uint8_t trailer[MIFARE_BLOCK_BYTES], mifare_access_t *out);

/* Which keys grant each operation for a condition code (0..7). MIFARE Key A
 * is never readable; the trailer's access bytes are writable only in the two
 * conditions the data sheet allows. */
typedef enum {
    MIFARE_KEYS_NONE = 0u,
    MIFARE_KEYS_A = 1u,
    MIFARE_KEYS_B = 2u,
    MIFARE_KEYS_AB = 3u,
} mifare_key_mask_t;

mifare_key_mask_t mifare_data_read_keys(uint8_t cond);
mifare_key_mask_t mifare_data_write_keys(uint8_t cond);
mifare_key_mask_t mifare_trailer_key_a_write_keys(uint8_t cond);
mifare_key_mask_t mifare_trailer_access_write_keys(uint8_t cond);
mifare_key_mask_t mifare_trailer_key_b_read_keys(uint8_t cond);
mifare_key_mask_t mifare_trailer_key_b_write_keys(uint8_t cond);

/* ---- command codec ------------------------------------------------------- */

/* MFAuthent FIFO contents (data sheet §10.3.1.6): auth command, block, 6-byte key. */
void mifare_auth_frame(bool key_b, uint8_t block, const uint8_t key[MIFARE_KEY_BYTES],
                       uint8_t out[8]);
void mifare_read_command(uint8_t block, uint8_t out[2]);
void mifare_write_command(uint8_t block, uint8_t out[2]);
void mifare_halt_command(uint8_t out[2]);

/* ---- dictionary auth / dump flow ----------------------------------------- */

typedef enum {
    MIFARE_KEY_NONE = 0,
    MIFARE_KEY_A,
    MIFARE_KEY_B,
} mifare_key_kind_t;

typedef struct {
    nfc_tech_t tech;
    nfc_tag_t tag; /* the tag this session is bound to (UID checked on re-activation) */
    uint8_t kind[MIFARE_MAX_SECTORS];  /* mifare_key_kind_t found per sector */
    uint8_t index[MIFARE_MAX_SECTORS]; /* dictionary index, 0xFF none */
    uint8_t key[MIFARE_MAX_SECTORS][MIFARE_KEY_BYTES];
    uint8_t authed_sector; /* MIFARE_SECTOR_NONE when Crypto1 is not active */
} mifare_session_t;

void mifare_session_init(mifare_session_t *s, const nfc_tag_t *tag);

/* Finds a dictionary key for the sector (Key A, then Key B, in list order),
 * authenticates it, and records it. A failed attempt leaves the tag in IDLE;
 * the flow re-activates the same UID before the next key, so a removed card
 * aborts immediately with AKN_ERR_NOT_FOUND, another card is AKN_ERR_STATE,
 * a chip timeout AKN_ERR_TIMEOUT and a bus/protocol error AKN_ERR_IO.
 * AKN_ERR_NOT_SUPPORTED when no dictionary key authenticates the sector and
 * AKN_ERR_INVALID_ARG for a bad sector / arithmetic. */
akn_err_t mifare_auth_sector(rc522_t *d, mifare_session_t *s, uint8_t sector);

/* Reads/writes one block, authenticating its sector through the session's
 * dictionary key when needed. Both reject invalid blocks with
 * AKN_ERR_INVALID_ARG and tags that are not MIFARE Classic with
 * AKN_ERR_NOT_SUPPORTED. A sector trailer write is refused with
 * AKN_ERR_NOT_SUPPORTED unless trailer_armed is true. */
akn_err_t mifare_read_block(rc522_t *d, mifare_session_t *s, uint8_t block,
                            uint8_t out[MIFARE_BLOCK_BYTES]);
akn_err_t mifare_write_block(rc522_t *d, mifare_session_t *s, uint8_t block,
                             const uint8_t data[MIFARE_BLOCK_BYTES], bool trailer_armed);

/* ---- dump ----------------------------------------------------------------- */

typedef struct {
    nfc_tag_t tag;
    uint16_t n_blocks; /* blocks in the tag's geometry */
    uint8_t mem[MIFARE_MAX_BLOCKS][MIFARE_BLOCK_BYTES];
    uint8_t sector_kind[MIFARE_MAX_SECTORS];  /* mifare_key_kind_t; NONE if not opened */
    uint8_t sector_index[MIFARE_MAX_SECTORS]; /* dictionary index, 0xFF none */
    uint8_t sector_key[MIFARE_MAX_SECTORS][MIFARE_KEY_BYTES];
    uint8_t sector_ok[MIFARE_MAX_SECTORS]; /* 1: authenticated and every block read */
    uint8_t sectors_authed;
    uint8_t sectors_failed;
    uint16_t blocks_read;
    uint32_t uptime_s; /* AKN-0014 metadata: monotonic uptime seconds at capture */
} mifare_dump_t;

/*
 * Dictionary dump of a selected MIFARE Classic tag (the tag must already be
 * activated, e.g. by rc522_activate): every sector is authenticated with the
 * dictionary, and each block of an authenticated sector is read. A sector
 * with no dictionary key (or a block read it refuses) is counted in
 * sectors_failed and left empty. Card removal / timeout / transport errors
 * abort at once and return the error; the blocks read so far stay in *out
 * with blocks_read and the sector counters truthful.
 */
akn_err_t mifare_dump_card(rc522_t *d, const nfc_tag_t *tag, mifare_dump_t *out);
void mifare_dump_init(mifare_dump_t *out, const nfc_tag_t *tag);

/* Streams `akn-mifare 2` text: uid, atqa, sak, tech, blocks, sectors, date,
 * keys (sectors authenticated), failed (sectors failed), one
 * `sector <n> key <A|B|-> <index> <hex> <ok|fail>` line per sector and one
 * `block <n> <32 hex>` line per block; lines are consecutive from 0. */
#define MIFARE_DUMP_LINE_MAX 48
size_t mifare_dump_format(const mifare_dump_t *d, size_t *cursor, char *out, size_t cap);

/*
 * Strict, bounded parser for the same text (AKN-0014): verifies the header,
 * geometry, dictionary key lines, sector statuses, metadata counts and every
 * block; rejects malformed, truncated or trailing input. Incremental
 * (feed chunks) so a saved capture can be read back and compared without a
 * full-file buffer; `mifare_dump_parse` is the one-shot wrapper.
 */
typedef struct {
    mifare_dump_t *out;
    size_t line_no;
    size_t line_len;
    char line[MIFARE_DUMP_LINE_MAX];
    size_t sectors;
    size_t blocks;
    size_t next_sector;
    size_t next_block;
    unsigned meta_keys;
    unsigned meta_failed;
    unsigned parsed_authed;
    unsigned parsed_failed;
    bool have_keys;
    bool have_failed;
    bool failed;
} mifare_dump_parser_t;

void mifare_dump_parse_init(mifare_dump_parser_t *p, mifare_dump_t *out);
akn_err_t mifare_dump_parse_feed(mifare_dump_parser_t *p, const char *data, size_t len);
akn_err_t mifare_dump_parse_finish(mifare_dump_parser_t *p);
akn_err_t mifare_dump_parse(const char *text, size_t len, mifare_dump_t *out);

/* Capture file names: captures/mf_NNNN.mfd, numbered upwards. */
#define MIFARE_DUMP_NAME_MAX 10000u
bool mifare_dump_name_scan(uint32_t *highest, const char *name);
akn_err_t mifare_dump_name_next(uint32_t highest, char *out, size_t len);
