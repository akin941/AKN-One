/*
 * ui_port_nfc.c — host UI test port: settable akn_nfc backend
 * (ui_port_nfc.h). Writes complete at once.
 */
#include <string.h>
#include "akn_event.h"
#include "ui_port_nfc.h"

static akn_nfc_module_t s_module;
static akn_nfc_read_t s_tag;
static bool s_has_tag;
static bool s_polling;
static int s_writes;
static uint8_t s_msg[NFC_NDEF_MAX];
static size_t s_len;
static akn_err_t s_result, s_refuse, s_last;

static void publish(int32_t what)
{
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_NFC;
    e.system.arg = what;
    (void)akn_event_publish(&e);
}

void ui_port_nfc_reset(void)
{
    s_module = AKN_NFC_ABSENT;
    s_has_tag = s_polling = false;
    s_writes = 0;
    s_len = 0;
    s_result = s_refuse = s_last = AKN_OK;
}

void ui_port_nfc_set_module(akn_nfc_module_t m)
{
    s_module = m;
    publish(AKN_NFC_EVT_MODULE);
}

void ui_port_nfc_set_tag(const akn_nfc_read_t *r)
{
    s_has_tag = r != NULL;
    if (r != NULL) {
        s_tag = *r;
    }
    publish(r != NULL ? AKN_NFC_EVT_TAG : AKN_NFC_EVT_LEFT);
}

bool ui_port_nfc_polling(void)
{
    return s_polling;
}

int ui_port_nfc_writes(void)
{
    return s_writes;
}

const uint8_t *ui_port_nfc_last_write(size_t *len)
{
    *len = s_len;
    return s_msg;
}

void ui_port_nfc_write_outcome(akn_err_t result, akn_err_t refuse)
{
    s_result = result;
    s_refuse = refuse;
}

akn_err_t akn_nfc_init(void)
{
    return AKN_OK;
}

akn_nfc_module_t akn_nfc_module(void)
{
    return s_module;
}

akn_err_t akn_nfc_start(void)
{
    if (s_module == AKN_NFC_ABSENT || s_module == AKN_NFC_NOT_FITTED) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    s_polling = true;
    return AKN_OK;
}

akn_err_t akn_nfc_stop(void)
{
    s_polling = false;
    return AKN_OK;
}

akn_err_t akn_nfc_take(akn_nfc_read_t *out)
{
    if (!s_has_tag) {
        return AKN_ERR_NOT_FOUND;
    }
    *out = s_tag;
    return AKN_OK;
}

akn_err_t akn_nfc_write_ndef(const uint8_t *uid, uint8_t uid_len, const uint8_t *msg,
                                 size_t len)
{
    (void)uid;
    (void)uid_len;
    if (s_refuse != AKN_OK) {
        return s_refuse;
    }
    s_writes++;
    memcpy(s_msg, msg, len);
    s_len = len;
    s_last = s_result;
    publish(s_result == AKN_OK ? AKN_NFC_EVT_WRITE_DONE : AKN_NFC_EVT_WRITE_FAILED);
    return AKN_OK;
}

akn_err_t akn_nfc_write_result(void)
{
    return s_last;
}

/* A dump of the snapshot: pages filled with their own index. */
akn_err_t akn_nfc_request_dump(nfc_dump_t *out)
{
    if (!s_has_tag) {
        return AKN_ERR_STATE;
    }
    memset(out, 0, sizeof *out);
    out->tag = s_tag.tag;
    out->n_pages = s_tag.tag.pages;
    for (size_t i = 0; i < (size_t)out->n_pages * NFC_T2_PAGE_BYTES; i++) {
        out->mem[i] = (uint8_t)(i / NFC_T2_PAGE_BYTES);
    }
    publish(AKN_NFC_EVT_DUMP_DONE);
    return AKN_OK;
}

akn_err_t akn_nfc_dump_result(void)
{
    return AKN_OK;
}
