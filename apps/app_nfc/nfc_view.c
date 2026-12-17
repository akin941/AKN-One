/*
 * nfc_view.c — the NFC app's tag view (TASKS.md AKN-0404): the module
 * state, or the present tag's technology, UID, ATQA/SAK and size, one row per
 * NDEF record, and `Write URI` — enabled only for a writable Type 2 tag.
 */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "gfx_font.h"
#include "ndef.h"
#include "nfcapp.h"
#include "akn_log.h"

#define ROWS_MAX   (5 + 2 * NDEF_MAX_RECORDS + 2) /* a record may take two rows (AKN-1602) */
#define LABEL_SIZE 40

/* NOTE: the view's copy of the read (about 900 B) in PSRAM: akn_nfc_take() copies into it on the
 * UI task, and nothing else touches it (ADR-0042 §5). */
static EXT_RAM_BSS_ATTR akn_nfc_read_t s_read;
static bool s_has_tag;
/* NOTE: view tables live in PSRAM (AKN-1605): the narrow layout grew them, and the
 * 200000 B internal floor has no room left (ADR-0044 revisit trigger). */
static EXT_RAM_BSS_ATTR ui_menu_item_t s_items[ROWS_MAX];
static EXT_RAM_BSS_ATTR char s_labels[NDEF_MAX_RECORDS + 1][LABEL_SIZE];
static EXT_RAM_BSS_ATTR char s_more[NDEF_MAX_RECORDS]
                                   [LABEL_SIZE]; /* a record's second row on a narrow panel */
static char s_values[4][24];
static EXT_RAM_BSS_ATTR const char *s_value_of[ROWS_MAX];
static size_t s_count;
static size_t s_write_row = (size_t)-1;
static size_t s_save_row = (size_t)-1;
static size_t s_mifare_row = (size_t)-1;

void nfcview_refresh(void)
{
    s_has_tag = akn_nfc_take(&s_read) == AKN_OK;
}

void nfcview_log_records(void)
{
    ndef_message_t m;
    if (!s_has_tag || !s_read.ndef_present ||
        ndef_parse(s_read.ndef, s_read.ndef_len, &m) != AKN_OK) {
        return;
    }
    for (uint8_t i = 0; i < m.count; i++) {
        char line[64];
        ndef_describe(&m.rec[i], line, sizeof line);
        AKN_LOGI("nfcapp", "record %s", line);
    }
}

static void row(const char *label, const char *value, bool enabled)
{
    s_items[s_count] = (ui_menu_item_t){.label = label, .disabled = !enabled};
    s_value_of[s_count++] = value;
}

const akn_nfc_read_t *nfcview_writable(const char **why)
{
    if (!s_has_tag) {
        *why = "no tag";
    } else if (s_read.tag.pages == 0 || s_read.ndef_capacity == 0) {
        *why = "not NDEF";
    } else if (!s_read.writable) {
        *why = "read-only";
    } else if (s_read.read_err != AKN_OK) {
        *why = "read again";
    } else {
        return &s_read;
    }
    return NULL;
}

/* Bytes of the first `cells` code points of `s`. */
static size_t utf8_prefix(const char *s, size_t cells)
{
    size_t bytes = 0;
    for (size_t c = 0; c < cells && s[bytes] != '\0'; c++) {
        bytes++;
        while (((unsigned char)s[bytes] & 0xC0u) == 0x80u) {
            bytes++;
        }
    }
    return bytes;
}

/*
 * A record's row: its text as one row, as a 320-px row shows it (at most LABEL_SIZE - 1 = 39
 * cells, the inset and scroll bar margin included), else cut after what a row holds with the rest
 * on a second, indented row (a 240-px panel, AKN-1602): the text is the record's content, so
 * none of it is clipped away.
 */
static void record_rows(char *text, char *more)
{
    size_t cols = (size_t)akn_ui_text_cols(gfx_font_mono16.w, true);
    size_t cut = utf8_prefix(text, cols);
    if (text[cut] == '\0' || cols + 2u >= LABEL_SIZE - 1u || cols < 3u) {
        row(text, NULL, false);
        return;
    }
    (void)snprintf(more, LABEL_SIZE, "  %s", text + cut);
    text[cut] = '\0';
    row(text, NULL, false);
    row(more, NULL, false);
}

static void tag_rows(void)
{
    const nfc_tag_t *t = &s_read.tag;
    size_t n = 0;
    for (unsigned i = 0; i < t->uid_len; i++) {
        n += (size_t)snprintf(s_values[0] + n, sizeof s_values[0] - n, "%02X", t->uid[i]);
    }
    (void)snprintf(s_values[1], sizeof s_values[1], "%04X/%02X", (unsigned)t->atqa,
                   (unsigned)t->sak);
    (void)snprintf(s_values[2], sizeof s_values[2], "%u pages", (unsigned)t->pages);
    (void)snprintf(s_values[3], sizeof s_values[3], "%s",
                   s_read.read_err == AKN_OK ? "read" : akn_err_str(s_read.read_err));
    row(nfc_tech_name(t->tech), s_values[3], false);
    row("UID", s_values[0], false);
    row("ATQA/SAK", s_values[1], false);
    row("Size", t->pages > 0 ? s_values[2] : "-", false);
    ndef_message_t m;
    if (s_read.ndef_present && s_read.ndef_len == 0) {
        row("NDEF: empty", NULL, false);
    } else if (s_read.ndef_present && ndef_parse(s_read.ndef, s_read.ndef_len, &m) == AKN_OK) {
        for (uint8_t i = 0; i < m.count; i++) {
            ndef_describe(&m.rec[i], s_labels[i], LABEL_SIZE);
            record_rows(s_labels[i], s_more[i]);
        }
    } else if (s_read.ndef_present) {
        row("NDEF: malformed", NULL, false);
    } else if (t->pages > 0) {
        row("No NDEF", NULL, false);
    }
}

const ui_menu_item_t *nfcview_items(size_t *count)
{
    s_count = 0;
    s_write_row = (size_t)-1;
    s_save_row = (size_t)-1;
    s_mifare_row = (size_t)-1;
    switch (akn_nfc_module()) {
        case AKN_NFC_READY:
            if (s_has_tag) {
                tag_rows();
            } else {
                row("Hold a tag near", NULL, false);
            }
            break;
        case AKN_NFC_LOST:
            row("NFC module lost", "retrying", false);
            *count = s_count;
            return s_items;
        case AKN_NFC_ABSENT:
        case AKN_NFC_NOT_FITTED:
        default:
            row("No NFC module", akn_nfc_module() == AKN_NFC_ABSENT ? "absent" : "not fitted",
                false);
            *count = s_count;
            return s_items;
    }
    const char *why = NULL;
    bool writable = nfcview_writable(&why) != NULL;
    s_write_row = s_count;
    row("Write URI", writable ? NULL : why, writable);
    s_save_row = s_count;
    row("Save dump", s_has_tag ? NULL : "no tag", s_has_tag);
    if (s_has_tag && mifare_tech_is_classic(s_read.tag.tech)) {
        s_mifare_row = s_count;
        bool supported = akn_nfc_mifare_supported();
        row("MIFARE tools", supported ? NULL : "RC522 only", supported);
    }
    *count = s_count;
    return s_items;
}

const akn_nfc_read_t *nfcview_tag(void)
{
    return s_has_tag ? &s_read : NULL;
}

const char *nfcview_value(size_t index)
{
    return index < s_count ? s_value_of[index] : NULL;
}

bool nfcview_is_write_row(size_t index)
{
    return index == s_write_row;
}

bool nfcview_is_save_row(size_t index)
{
    return index == s_save_row;
}

bool nfcview_is_mifare_row(size_t index)
{
    return index == s_mifare_row;
}
