/*
 * nfc_types.h — NFC types shared by every part of akn_nfc (TASKS.md V0.4
 * "Common definitions", ADR-0020). Pure.
 */
#pragma once

#include <stdint.h>

#define NFC_UID_MAX       10 /* ISO 14443A: 4, 7 or 10 bytes */
#define NFC_T2_PAGE_BYTES 4
#define NFC_T2_MAX_PAGES  231 /* NTAG216: pages 0..230 */
#define NFC_NDEF_MAX      872 /* the largest Type 2 data area supported: NTAG216, CC size 0x6D x 8 */

typedef enum {
    NFC_TECH_UNKNOWN = 0,
    NFC_TECH_NTAG213,
    NFC_TECH_NTAG215,
    NFC_TECH_NTAG216,
    NFC_TECH_ULTRALIGHT,
    NFC_TECH_TYPE2, /* another Type 2 tag */
    NFC_TECH_CLASSIC_MINI,
    NFC_TECH_CLASSIC_1K,
    NFC_TECH_CLASSIC_4K,
    NFC_TECH_ISO_DEP,
    NFC_TECH_COUNT
} nfc_tech_t;

/* "NTAG213", "CLASSIC_1K", ... — the spelling used in logs, dumps and the app
 * (nfc_ident.c). */
const char *nfc_tech_name(nfc_tech_t tech);

/* Human-readable inferred type for the tag view (AKN-0014): "MIFARE Classic 1K",
 * "NTAG213 (Type 2)", "unsupported (ISO-DEP)" or "unknown". Never guesses: a
 * technology outside those inferred from ATQA/SAK/GET_VERSION is "unknown". */
const char *nfc_tech_label(nfc_tech_t tech);

/* Which toolkit actions the inferred type supports (AKN-0014). Type 2 tags get the
 * NDEF read/write/dump actions, Classic cards get the MIFARE tools, everything else
 * (unknown/unsupported) gets none. */
typedef enum {
    NFC_TOOL_NONE       = 0u,
    NFC_TOOL_NDEF_READ  = 1u << 0,
    NFC_TOOL_NDEF_WRITE = 1u << 1,
    NFC_TOOL_NDEF_DUMP  = 1u << 2,
    NFC_TOOL_MIFARE     = 1u << 3,
} nfc_tool_t;
uint32_t nfc_tech_tools(nfc_tech_t tech);

typedef struct {
    uint8_t uid[NFC_UID_MAX];
    uint8_t uid_len;
    uint16_t atqa; /* SENS_RES, as sent (MSB first) */
    uint8_t sak;   /* SEL_RES */
    nfc_tech_t tech;
    uint16_t pages; /* Type 2: total pages; 0 otherwise */
} nfc_tag_t;
