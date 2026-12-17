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
static bool s_mifare_supported;
static int s_mf_writes;
static uint8_t s_mf_block;
static uint8_t s_mf_data[MIFARE_BLOCK_BYTES];
static bool s_mf_armed;
static akn_err_t s_mf_result, s_mf_refuse, s_mf_last;
static int s_mf_reads;
static uint8_t s_mf_read_block;
static akn_err_t s_mf_read_result, s_mf_read_refuse, s_mf_read_last;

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
    s_mifare_supported = true;
    s_mf_writes = 0;
    s_mf_block = 0;
    s_mf_armed = false;
    memset(s_mf_data, 0, sizeof s_mf_data);
    s_mf_result = s_mf_refuse = s_mf_last = AKN_OK;
    s_mf_reads = 0;
    s_mf_read_block = 0;
    s_mf_read_result = s_mf_read_refuse = s_mf_read_last = AKN_OK;
}

void ui_port_nfc_set_mifare_supported(bool supported)
{
    s_mifare_supported = supported;
}

int ui_port_nfc_mifare_writes(void)
{
    return s_mf_writes;
}

uint8_t ui_port_nfc_last_mifare_block(void)
{
    return s_mf_block;
}

bool ui_port_nfc_last_mifare_armed(void)
{
    return s_mf_armed;
}

const uint8_t *ui_port_nfc_last_mifare_data(void)
{
    return s_mf_data;
}

void ui_port_nfc_mifare_outcome(akn_err_t result, akn_err_t refuse)
{
    s_mf_result = result;
    s_mf_refuse = refuse;
}

int ui_port_nfc_mifare_reads(void)
{
    return s_mf_reads;
}

uint8_t ui_port_nfc_last_mifare_read_block(void)
{
    return s_mf_read_block;
}

void ui_port_nfc_mifare_read_outcome(akn_err_t result, akn_err_t refuse)
{
    s_mf_read_result = result;
    s_mf_read_refuse = refuse;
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

bool akn_nfc_mifare_supported(void)
{
    return s_mifare_supported;
}

akn_err_t akn_nfc_request_mifare_dump(mifare_dump_t *out)
{
    if (!s_has_tag) {
        return AKN_ERR_STATE;
    }
    if (s_mf_refuse != AKN_OK) {
        return s_mf_refuse;
    }
    mifare_dump_init(out, &s_tag.tag);
    out->sectors_authed = 1;
    out->sectors_failed = (uint8_t)(mifare_sector_count(s_tag.tag.tech) - 1u);
    out->blocks_read = out->n_blocks;
    out->uptime_s = 42;
    for (unsigned b = 0; b < out->n_blocks; b++) {
        for (unsigned j = 0; j < MIFARE_BLOCK_BYTES; j++) {
            out->mem[b][j] = (uint8_t)((b * 16u + j) & 0xFFu);
        }
    }
    out->sector_kind[0] = MIFARE_KEY_A;
    out->sector_index[0] = 0;
    out->sector_ok[0] = 1;
    memset(out->sector_key[0], 0xFF, MIFARE_KEY_BYTES);
    s_mf_last = s_mf_result;
    publish(s_mf_result == AKN_OK ? AKN_NFC_EVT_MIFARE_DONE : AKN_NFC_EVT_MIFARE_FAILED);
    return AKN_OK;
}

akn_err_t akn_nfc_mifare_dump_result(void)
{
    return s_mf_last;
}

akn_err_t akn_nfc_mifare_write_block(uint8_t block, const uint8_t data[MIFARE_BLOCK_BYTES],
                                     bool trailer_armed)
{
    if (s_mf_refuse != AKN_OK) {
        return s_mf_refuse;
    }
    s_mf_writes++;
    s_mf_block = block;
    memcpy(s_mf_data, data, MIFARE_BLOCK_BYTES);
    s_mf_armed = trailer_armed;
    s_mf_last = s_mf_result;
    publish(s_mf_result == AKN_OK ? AKN_NFC_EVT_MIFARE_DONE : AKN_NFC_EVT_MIFARE_FAILED);
    return AKN_OK;
}

akn_err_t akn_nfc_mifare_write_result(void)
{
    return s_mf_last;
}

akn_err_t akn_nfc_mifare_read_block(uint8_t block, uint8_t out[MIFARE_BLOCK_BYTES])
{
    if (s_mf_read_refuse != AKN_OK) {
        return s_mf_read_refuse;
    }
    s_mf_reads++;
    s_mf_read_block = block;
    for (unsigned j = 0; j < MIFARE_BLOCK_BYTES; j++) {
        out[j] = (uint8_t)((block * 16u + j) & 0xFFu);
    }
    s_mf_read_last = s_mf_read_result;
    publish(s_mf_read_result == AKN_OK ? AKN_NFC_EVT_MIFARE_DONE : AKN_NFC_EVT_MIFARE_FAILED);
    return AKN_OK;
}

akn_err_t akn_nfc_mifare_read_result(void)
{
    return s_mf_read_last;
}
