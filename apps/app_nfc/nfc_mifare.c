/*
 * nfc_mifare.c — the NFC app's MIFARE Classic tools (TASKS.md AKN-0013/AKN-0014,
 * ADR-0054, ADR-0063): dictionary dump of the present Classic tag saved to
 * captures/mf_NNNN.mfd with metadata and read back for verification, per-block
 * reads and confirmed single-block writes. Sector trailer writes need a second
 * explicit "ARM trailer write" confirmation; the screen states that the RC522
 * cannot emulate a card and that nested/hardnested recovery is a PC/offline
 * task. Every write names the UID, block and bytes; nothing happens without a
 * fresh OK.
 */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "akn_app.h"
#include "akn_log.h"
#include "akn_storage.h"
#include "nfcapp.h"
#include "ui_dialog.h"

#define MF_DUMP_ROW     0
#define MF_BLOCK0_ROW   3 /* two notice rows above the block list */
#define MF_ROWS         (MF_BLOCK0_ROW + 2 * MIFARE_MAX_BLOCKS)

static EXT_RAM_BSS_ATTR mifare_dump_t s_dump;
static EXT_RAM_BSS_ATTR mifare_dump_t s_verify;
static EXT_RAM_BSS_ATTR ui_menu_item_t s_items[MF_ROWS];
static EXT_RAM_BSS_ATTR char s_labels[2 * MIFARE_MAX_BLOCKS][28];
static atomic_bool s_busy; /* a dump/read/write or the dump save holds the buffers */
static enum { OP_NONE, OP_DUMP, OP_READ, OP_WRITE } s_op;
static uint8_t s_block;
static uint8_t s_data[MIFARE_BLOCK_BYTES];
static uint8_t s_read_data[MIFARE_BLOCK_BYTES];
static bool s_pending_armed;

static void uid_hex(const nfc_tag_t *t, char *out, size_t len)
{
    size_t n = 0;
    out[0] = '\0';
    for (unsigned i = 0; i < t->uid_len && n + 3 <= len; i++) {
        n += (size_t)snprintf(out + n, len - n, "%02X", t->uid[i]);
    }
}

static void data_hex(const uint8_t data[MIFARE_BLOCK_BYTES], char out[2 * MIFARE_BLOCK_BYTES + 1])
{
    for (unsigned i = 0; i < MIFARE_BLOCK_BYTES; i++) {
        (void)snprintf(out + 2 * i, 3, "%02X", data[i]);
    }
}

static void lab_payload(uint8_t block, uint8_t out[MIFARE_BLOCK_BYTES])
{
    static const char k_text[14] = {'A', 'K', 'N', '-', 'O', 'N', 'E', '-',
                                    'M', 'I', 'F', 'A', 'R', 'E'};
    memcpy(out, k_text, sizeof k_text);
    out[14] = block;
    out[15] = 0x01;
}

const ui_menu_item_t *nfcmifare_items(size_t *count)
{
    size_t n = 0;
    s_items[n++] = (ui_menu_item_t){.label = "Dump sectors"};
    s_items[n++] = (ui_menu_item_t){.label = "No card emulation (MFRC522)", .disabled = true};
    s_items[n++] = (ui_menu_item_t){.label = "Nested/hardnested: PC only", .disabled = true};
    const akn_nfc_read_t *r = nfcview_tag();
    if (r != NULL && mifare_tech_is_classic(r->tag.tech)) {
        uint16_t blocks = mifare_block_count(r->tag.tech);
        if (blocks > MIFARE_MAX_BLOCKS) {
            blocks = MIFARE_MAX_BLOCKS;
        }
        for (uint16_t b = 0; b < blocks; b++) {
            bool trailer = mifare_block_is_trailer(r->tag.tech, (uint8_t)b);
            (void)snprintf(s_labels[2 * b], sizeof s_labels[0], "Read block %u%s",
                           (unsigned)b, trailer ? " trailer" : "");
            s_items[n++] = (ui_menu_item_t){.label = s_labels[2 * b]};
            (void)snprintf(s_labels[2 * b + 1], sizeof s_labels[0], "Write block %u%s",
                           (unsigned)b, trailer ? " trailer" : "");
            s_items[n++] = (ui_menu_item_t){.label = s_labels[2 * b + 1]};
        }
    }
    *count = n;
    return s_items;
}

/* ---- dump ---------------------------------------------------------------- */

static bool scan(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    (void)mifare_dump_name_scan(ctx, name);
    return true;
}

static akn_err_t write_dump(char *name, size_t len)
{
    uint32_t highest = 0;
    AKN_CHECK_RET(akn_storage_list(AKN_DIR_CAPTURES, scan, &highest));
    AKN_CHECK_RET(mifare_dump_name_next(highest, name, len));
    akn_file_t *f = NULL;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_WRITE_ATOMIC, &f));
    char chunk[256];
    size_t cursor = 0;
    size_t n;
    while ((n = mifare_dump_format(&s_dump, &cursor, chunk, sizeof chunk)) > 0) {
        akn_err_t err = akn_storage_write(f, chunk, n);
        if (err != AKN_OK) {
            akn_storage_discard(f);
            return err;
        }
    }
    return akn_storage_close(f);
}

static bool same_dump(const mifare_dump_t *a, const mifare_dump_t *b)
{
    if (a->tag.uid_len != b->tag.uid_len || a->tag.atqa != b->tag.atqa ||
        a->tag.sak != b->tag.sak || a->tag.tech != b->tag.tech ||
        a->n_blocks != b->n_blocks || a->uptime_s != b->uptime_s ||
        a->sectors_authed != b->sectors_authed || a->sectors_failed != b->sectors_failed ||
        memcmp(a->tag.uid, b->tag.uid, a->tag.uid_len) != 0) {
        return false;
    }
    uint8_t sectors = mifare_sector_count(a->tag.tech);
    for (uint8_t sec = 0; sec < sectors; sec++) {
        if (a->sector_kind[sec] != b->sector_kind[sec] ||
            a->sector_index[sec] != b->sector_index[sec] ||
            a->sector_ok[sec] != b->sector_ok[sec] ||
            memcmp(a->sector_key[sec], b->sector_key[sec], MIFARE_KEY_BYTES) != 0) {
            return false;
        }
    }
    return memcmp(a->mem, b->mem, (size_t)a->n_blocks * MIFARE_BLOCK_BYTES) == 0;
}

/* Reads the file back through the strict parser and compares it with the dump. */
static bool verify_dump(const char *name)
{
    mifare_dump_parser_t p;
    mifare_dump_parse_init(&p, &s_verify);
    akn_file_t *f = NULL;
    if (akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_READ, &f) != AKN_OK) {
        return false;
    }
    char chunk[256];
    bool ok = true;
    while (ok) {
        size_t got = 0;
        if (akn_storage_read(f, chunk, sizeof chunk, &got) != AKN_OK) {
            ok = false;
        } else if (got == 0) {
            break;
        } else if (mifare_dump_parse_feed(&p, chunk, got) != AKN_OK) {
            ok = false;
        }
    }
    (void)akn_storage_close(f);
    return ok && mifare_dump_parse_finish(&p) == AKN_OK && same_dump(&s_verify, &s_dump);
}

static void save_worker(void *ctx)
{
    (void)ctx;
    char name[16];
    akn_err_t err = write_dump(name, sizeof name);
    if (err == AKN_OK) {
        if (verify_dump(name)) {
            AKN_LOGI("nfcapp", "mifare saved %s read back match", name);
        } else {
            AKN_LOGW("nfcapp", "mifare verify failed %s", name);
            err = AKN_ERR_IO;
        }
    } else {
        AKN_LOGW("nfcapp", "mifare save failed: %s", akn_err_str(err));
    }
    atomic_store(&s_busy, false);
}

static void dump_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("nfcapp", "mifare dump cancelled");
        return;
    }
    s_op = OP_DUMP;
    atomic_store(&s_busy, true);
    akn_err_t err = akn_nfc_request_mifare_dump(&s_dump);
    if (err != AKN_OK) {
        s_op = OP_NONE;
        atomic_store(&s_busy, false);
        nfcview_status("mifare: refused");
        AKN_LOGW("nfcapp", "mifare dump refused: %s", akn_err_str(err));
    }
}

static void start_dump(void)
{
    const akn_nfc_read_t *r = nfcview_tag();
    if (r == NULL || !mifare_tech_is_classic(r->tag.tech)) {
        AKN_LOGI("nfcapp", "mifare dump refused: no Classic tag");
        return;
    }
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        nfcview_status("mifare: no card");
        AKN_LOGI("nfcapp", "mifare dump refused: %s", akn_storage_state_str(state));
        return;
    }
    if (atomic_load(&s_busy)) {
        AKN_LOGI("nfcapp", "mifare dump refused: busy");
        return;
    }
    char uid[2 * NFC_UID_MAX + 1];
    uid_hex(&r->tag, uid, sizeof uid);
    char msg[160];
    (void)snprintf(msg, sizeof msg,
                   "%s: try the default key dictionary on %u sectors and save to captures? "
                   "Own cards only. No emulation.",
                   uid, (unsigned)mifare_sector_count(r->tag.tech));
    AKN_LOGI("nfcapp", "confirm %s", msg);
    (void)akn_ui_dialog_confirm("Dump MIFARE card?", msg, dump_confirmed, NULL);
}

/* ---- block read ---------------------------------------------------------- */

static void start_read(uint8_t block)
{
    const akn_nfc_read_t *r = nfcview_tag();
    if (r == NULL || !mifare_tech_is_classic(r->tag.tech) ||
        !mifare_block_valid(r->tag.tech, block)) {
        AKN_LOGI("nfcapp", "mifare read refused: no Classic tag");
        return;
    }
    if (atomic_load(&s_busy)) {
        AKN_LOGI("nfcapp", "mifare read refused: busy");
        return;
    }
    s_block = block;
    s_op = OP_READ;
    atomic_store(&s_busy, true);
    AKN_LOGI("nfcapp", "mifare read block %u", (unsigned)block);
    akn_err_t err = akn_nfc_mifare_read_block(block, s_read_data);
    if (err != AKN_OK) {
        s_op = OP_NONE;
        atomic_store(&s_busy, false);
        nfcview_status("read: refused");
        AKN_LOGW("nfcapp", "mifare read refused: %s", akn_err_str(err));
    }
}

/* ---- block write --------------------------------------------------------- */

static void write_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("nfcapp", "mifare write cancelled");
        return;
    }
    s_op = OP_WRITE;
    atomic_store(&s_busy, true);
    akn_err_t err =
        akn_nfc_mifare_write_block(s_block, s_data, s_pending_armed);
    if (err != AKN_OK) {
        s_op = OP_NONE;
        atomic_store(&s_busy, false);
        nfcview_status("write: refused");
        AKN_LOGW("nfcapp", "mifare write refused: %s", akn_err_str(err));
    }
}

static void trailer_first_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("nfcapp", "mifare write cancelled");
        return;
    }
    const akn_nfc_read_t *r = nfcview_tag();
    if (r == NULL) {
        AKN_LOGI("nfcapp", "mifare write cancelled");
        return;
    }
    char uid[2 * NFC_UID_MAX + 1];
    uid_hex(&r->tag, uid, sizeof uid);
    char msg[160];
    (void)snprintf(msg, sizeof msg,
                   "ARM trailer write: %s block %u sector trailer. This can change keys or "
                   "access bits and lock the card permanently. Own cards only.",
                   uid, (unsigned)s_block);
    s_pending_armed = true;
    AKN_LOGI("nfcapp", "confirm %s", msg);
    (void)akn_ui_dialog_confirm("ARM trailer write?", msg, write_confirmed, NULL);
}

static void start_write(uint8_t block)
{
    const akn_nfc_read_t *r = nfcview_tag();
    if (r == NULL || !mifare_tech_is_classic(r->tag.tech) ||
        !mifare_block_valid(r->tag.tech, block)) {
        AKN_LOGI("nfcapp", "mifare write refused: no Classic tag");
        return;
    }
    if (atomic_load(&s_busy)) {
        AKN_LOGI("nfcapp", "mifare write refused: busy");
        return;
    }
    s_block = block;
    lab_payload(block, s_data);
    char uid[2 * NFC_UID_MAX + 1];
    char hex[2 * MIFARE_BLOCK_BYTES + 1];
    uid_hex(&r->tag, uid, sizeof uid);
    data_hex(s_data, hex);
    bool trailer = mifare_block_is_trailer(r->tag.tech, block);
    char msg[160];
    if (trailer) {
        s_pending_armed = false;
        (void)snprintf(msg, sizeof msg, "%s: block %u is a SECTOR TRAILER (keys/access bits). "
                                        "Continue to the arming step? Own cards only.",
                       uid, (unsigned)block);
        AKN_LOGI("nfcapp", "confirm %s", msg);
        (void)akn_ui_dialog_confirm("Write sector trailer?", msg, trailer_first_confirmed, NULL);
        return;
    }
    s_pending_armed = false;
    (void)snprintf(msg, sizeof msg, "%s: write block %u (%s)? Own cards only.",
                   uid, (unsigned)block, hex);
    AKN_LOGI("nfcapp", "confirm %s", msg);
    (void)akn_ui_dialog_confirm("Write MIFARE block?", msg, write_confirmed, NULL);
}

void nfcmifare_activate(size_t index)
{
    if (index == MF_DUMP_ROW) {
        start_dump();
    } else if (index >= MF_BLOCK0_ROW) {
        size_t rel = index - MF_BLOCK0_ROW;
        size_t block = rel / 2;
        if (block < MIFARE_MAX_BLOCKS) {
            if (rel % 2 == 0) {
                start_read((uint8_t)block);
            } else {
                start_write((uint8_t)block);
            }
        }
    }
}

void nfcmifare_event(const akn_event_t *e)
{
    if (e->type != AKN_EVT_SYSTEM || e->system.id != AKN_SYS_NFC || s_op == OP_NONE) {
        return;
    }
    if (e->system.arg == AKN_NFC_EVT_MIFARE_DONE) {
        if (s_op == OP_DUMP) {
            nfcview_status("mifare: dump ok");
            AKN_LOGI("nfcapp", "mifare dump %u blocks, %u sectors", (unsigned)s_dump.blocks_read,
                       (unsigned)s_dump.sectors_authed);
            s_op = OP_NONE;
            akn_err_t err = akn_app_worker_start(save_worker, NULL);
            if (err != AKN_OK) {
                AKN_LOGW("nfcapp", "mifare save failed: %s", akn_err_str(err));
                atomic_store(&s_busy, false);
            }
        } else if (s_op == OP_READ) {
            char hex[2 * MIFARE_BLOCK_BYTES + 1];
            data_hex(s_read_data, hex);
            nfcview_status("read: ok");
            AKN_LOGI("nfcapp", "mifare read block %u %s", (unsigned)s_block, hex);
            s_op = OP_NONE;
            atomic_store(&s_busy, false);
        } else if (s_op == OP_WRITE) {
            nfcview_status("write: ok");
            AKN_LOGI("nfcapp", "mifare wrote block %u", (unsigned)s_block);
            s_op = OP_NONE;
            atomic_store(&s_busy, false);
        }
    } else if (e->system.arg == AKN_NFC_EVT_MIFARE_FAILED) {
        if (s_op == OP_DUMP) {
            nfcview_status("mifare: failed");
            AKN_LOGW("nfcapp", "mifare dump failed: %s",
                       akn_err_str(akn_nfc_mifare_dump_result()));
        } else if (s_op == OP_READ) {
            nfcview_status("read: failed");
            AKN_LOGW("nfcapp", "mifare read failed: %s",
                       akn_err_str(akn_nfc_mifare_read_result()));
        } else if (s_op == OP_WRITE) {
            nfcview_status("write: failed");
            AKN_LOGW("nfcapp", "mifare write failed: %s",
                       akn_err_str(akn_nfc_mifare_write_result()));
        }
        s_op = OP_NONE;
        atomic_store(&s_busy, false);
    }
}

void nfcmifare_stop(void)
{
    atomic_store(&s_busy, false); /* the worker is joined before on_stop */
    s_op = OP_NONE;
}
