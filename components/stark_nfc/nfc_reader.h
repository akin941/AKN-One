/*
 * nfc_reader.h — private to stark_nfc: finding and reading a tag through a
 * frontend (TASKS.md STARK-0403; nfc_frontend.h, STARK-1603). Pure: it runs on
 * the PN532 or RC522 driver, so the host tests read every catalogue tag through
 * each driver and its fake.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nfc_dump.h"
#include "nfc_types.h"
#include "nfc_frontend.h"
#include "stark_nfc.h"

/* One 106 kbit/s type A target (InListPassiveTarget, or WUPA and select): *found and its UID,
 * ATQA and SAK (tech and pages are left for nfc_reader_read()). */
stark_err_t nfc_reader_poll(const nfc_frontend_t *fe, bool *found, nfc_tag_t *tag);

/* Selects again and checks it is the same tag: STARK_ERR_NOT_FOUND when the
 * field is empty, STARK_ERR_STATE when another tag answers. */
stark_err_t nfc_reader_reselect(const nfc_frontend_t *fe, const nfc_tag_t *expect);

/* A frame to the selected tag (InDataExchange, or a CRC_A frame): STARK_ERR_NOT_FOUND when it did
 * not answer (it left), STARK_ERR_IO when it refused; cap <= 32. */
stark_err_t nfc_reader_exchange(const nfc_frontend_t *fe, const uint8_t *cmd, size_t n,
                                uint8_t *out, size_t cap, size_t *got);

/* InRelease, or HLTA. */
void nfc_reader_release(const nfc_frontend_t *fe);

/*
 * Reads the tag nfc_reader_poll() found: GET_VERSION for SAK 0x00, the
 * identification, and for Type 2 the CC and the NDEF TLV's value. Never
 * fails as a whole: out->read_err says where it stopped, the identification
 * is kept, and nothing of an earlier read survives. Releases the tag.
 */
void nfc_reader_read(const nfc_frontend_t *fe, const nfc_tag_t *found, stark_nfc_read_t *out);

/*
 * A dump of the tag `tag` describes (STARK-0405): selected again (same UID),
 * then for Type 2 every page 0 .. tag->pages-1 read 4 at a time; an
 * identification-only tag dumps no pages. Errors as nfc_reader_reselect() and
 * nfc_reader_exchange(); out->n_pages counts the pages read either way.
 */
stark_err_t nfc_reader_dump(const nfc_frontend_t *fe, const nfc_tag_t *tag, nfc_dump_t *out);
