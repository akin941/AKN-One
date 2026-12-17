/*
 * nfc_write.c — the NFC app's write (TASKS.md AKN-0404, ADR-0020 §5): one
 * of the project's own lab payloads, written to the present tag only after a
 * confirmation that names the tag and the content. The device has no text
 * entry, so the payloads are fixed.
 */
#include <stdio.h>
#include <string.h>
#include "ndef.h"
#include "nfcapp.h"
#include "akn_log.h"
#include "ui_dialog.h"

typedef struct {
    const char *label;
    const char *lang; /* NULL: a URI record */
    const char *text;
} payload_t;

static const payload_t k_payloads[] = {
    {"https://example.com/akn", NULL, "https://example.com/akn"},
    {"https://example.org/lab", NULL, "https://example.org/lab"},
    {"Text: AKN ONE lab", "en", "AKN ONE lab"},
};
#define N_PAYLOADS (sizeof k_payloads / sizeof k_payloads[0])

static ui_menu_item_t s_items[N_PAYLOADS];
static uint8_t s_msg[96];
static size_t s_len;
static nfc_tag_t s_tag;
static char s_uid[2 * NFC_UID_MAX + 1];

/* What the tag view's Status row shows for a write outcome. */
static void write_status(akn_err_t err)
{
    switch (err) {
        case AKN_OK:
            nfcview_status("write: ok");
            break;
        case AKN_ERR_NO_SPACE:
            nfcview_status("write: too big");
            break;
        case AKN_ERR_NOT_SUPPORTED:
            nfcview_status("write: protected");
            break;
        case AKN_ERR_IO:
            nfcview_status("write: verify failed");
            break;
        case AKN_ERR_NOT_FOUND:
            nfcview_status("write: tag gone");
            break;
        case AKN_ERR_STATE:
            nfcview_status("write: tag changed");
            break;
        case AKN_ERR_INVALID_ARG:
        case AKN_ERR_NO_MEM:
        case AKN_ERR_TIMEOUT:
        case AKN_ERR_BUSY:
        case AKN_ERR_CANCELLED:
            nfcview_status("write: failed");
            break;
    }
}

const ui_menu_item_t *nfcwrite_items(size_t *count)
{
    for (size_t i = 0; i < N_PAYLOADS; i++) {
        s_items[i] = (ui_menu_item_t){.label = k_payloads[i].label};
    }
    *count = N_PAYLOADS;
    return s_items;
}

static void confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("nfcapp", "write cancelled");
        return;
    }
    akn_err_t err = akn_nfc_write_ndef(s_tag.uid, s_tag.uid_len, s_msg, s_len);
    if (err != AKN_OK) {
        write_status(err);
        AKN_LOGW("nfcapp", "write refused: %s", akn_err_str(err));
    }
}

void nfcwrite_activate(size_t index)
{
    const char *why = NULL;
    const akn_nfc_read_t *r = nfcview_writable(&why);
    if (index >= N_PAYLOADS || r == NULL) {
        if (why != NULL && strcmp(why, "read-only") == 0) {
            nfcview_status("write: protected");
        } else {
            nfcview_status("write: refused");
        }
        AKN_LOGI("nfcapp", "write refused: %s", why != NULL ? why : "no payload");
        return;
    }
    const payload_t *p = &k_payloads[index];
    uint8_t payload[64];
    ndef_record_t rec;
    akn_err_t err = p->lang == NULL
                          ? ndef_uri_make(p->text, payload, sizeof payload, &rec)
                          : ndef_text_make(p->lang, p->text, payload, sizeof payload, &rec);
    s_len = err == AKN_OK ? ndef_encode(&rec, 1, s_msg, sizeof s_msg) : 0;
    if (s_len == 0 || s_len > r->ndef_capacity) {
        nfcview_status("write: too big");
        AKN_LOGI("nfcapp", "write refused: too large");
        return;
    }
    s_tag = r->tag;
    for (unsigned i = 0; i < s_tag.uid_len; i++) {
        (void)snprintf(s_uid + 2 * i, 3, "%02X", s_tag.uid[i]);
    }
    s_uid[2 * s_tag.uid_len] = '\0';
    char what[48];
    char msg[128];
    ndef_describe(&rec, what, sizeof what);
    /* SECURITY_SCOPE §2: say exactly what will be written, and to which tag. */
    (void)snprintf(msg, sizeof msg, "%s: %s (%u B of %u). Own tags only.", s_uid, what,
                   (unsigned)s_len, (unsigned)r->ndef_capacity);
    AKN_LOGI("nfcapp", "confirm %s", msg);
    (void)akn_ui_dialog_confirm("Write NFC tag?", msg, confirmed, NULL);
}

void nfcwrite_event(const akn_event_t *e)
{
    if (e->type != AKN_EVT_SYSTEM || e->system.id != AKN_SYS_NFC) {
        return;
    }
    if (e->system.arg == AKN_NFC_EVT_WRITE_DONE) {
        write_status(AKN_OK);
        AKN_LOGI("nfcapp", "wrote %s", s_uid);
    } else if (e->system.arg == AKN_NFC_EVT_WRITE_FAILED) {
        akn_err_t err = akn_nfc_write_result();
        write_status(err);
        AKN_LOGW("nfcapp", "write failed: %s", akn_err_str(err));
    }
}
