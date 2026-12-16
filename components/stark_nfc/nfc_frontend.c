/*
 * nfc_frontend.c — the PN532 and RC522 frontends (nfc_frontend.h). Pure.
 *
 * The PN532 half is the reader's former PN532 code, moved here unchanged: the same
 * commands, parameters, timeouts and status mapping.
 */
#include "nfc_frontend.h"
#include <string.h>

#define PN532_EXCHANGE_TIMEOUT_MS 100u
#define PN532_STATUS_TIMEOUT      0x01u

/* ---- PN532 ------------------------------------------------------------------ */

static stark_err_t pn532_fe_detect(void *ctx, nfc_chip_t *chip)
{
    memset(chip, 0, sizeof *chip);
    return pn532_detect((pn532_t *)ctx, &chip->ic, &chip->ver, &chip->rev);
}

static stark_err_t pn532_fe_field(void *ctx, bool on)
{
    return pn532_field((pn532_t *)ctx, on);
}

static stark_err_t pn532_fe_poll(void *ctx, bool *found, nfc_tag_t *tag)
{
    static const uint8_t p[] = {0x01, 0x00}; /* one target, 106 kbit/s type A */
    uint8_t r[64];
    size_t got = 0;
    *found = false;
    STARK_CHECK_RET(pn532_command((pn532_t *)ctx, PN532_CMD_LIST_PASSIVE, p, sizeof p, r, sizeof r,
                                  &got, PN532_EXCHANGE_TIMEOUT_MS));
    if (got < 1 || r[0] == 0) {
        return STARK_OK;
    }
    /* NbTg, Tg, SENS_RES (2), SEL_RES, NFCIDLength, NFCID1 */
    if (got < 6 || (r[5] != 4 && r[5] != 7 && r[5] != 10) || got < 6u + r[5]) {
        return STARK_ERR_IO;
    }
    memset(tag, 0, sizeof *tag);
    tag->atqa = (uint16_t)((r[2] << 8) | r[3]);
    tag->sak = r[4];
    tag->uid_len = r[5];
    memcpy(tag->uid, r + 6, r[5]);
    *found = true;
    return STARK_OK;
}

static stark_err_t pn532_fe_exchange(void *ctx, const uint8_t *cmd, size_t n, uint8_t *out,
                                     size_t cap, size_t *got)
{
    uint8_t p[1 + NFC_EXCHANGE_CMD_MAX];
    uint8_t r[1 + NFC_EXCHANGE_REPLY_MAX];
    size_t rgot = 0;
    if (n > sizeof p - 1 || cap > sizeof r - 1) {
        return STARK_ERR_INVALID_ARG;
    }
    p[0] = 0x01; /* Tg */
    memcpy(p + 1, cmd, n);
    STARK_CHECK_RET(pn532_command((pn532_t *)ctx, PN532_CMD_DATA_EXCH, p, n + 1, r, cap + 1, &rgot,
                                  PN532_EXCHANGE_TIMEOUT_MS));
    uint8_t status = rgot > 0 ? r[0] : 0xFFu; /* no status byte at all: refused */
    if (status != 0) {
        return (status & 0x3Fu) == PN532_STATUS_TIMEOUT ? STARK_ERR_NOT_FOUND : STARK_ERR_IO;
    }
    *got = rgot - 1;
    memcpy(out, r + 1, *got);
    return STARK_OK;
}

static void pn532_fe_release(void *ctx)
{
    static const uint8_t p[] = {0x00}; /* every target */
    uint8_t r[1];
    size_t got = 0;
    (void)pn532_command((pn532_t *)ctx, PN532_CMD_RELEASE, p, sizeof p, r, sizeof r, &got,
                        PN532_EXCHANGE_TIMEOUT_MS);
}

void nfc_frontend_pn532(nfc_frontend_t *fe, pn532_t *d)
{
    fe->name = "pn532";
    fe->detect = pn532_fe_detect;
    fe->field = pn532_fe_field;
    fe->poll = pn532_fe_poll;
    fe->exchange = pn532_fe_exchange;
    fe->release = pn532_fe_release;
    fe->ctx = d;
}

/* ---- RC522 ------------------------------------------------------------------ */

static stark_err_t rc522_fe_detect(void *ctx, nfc_chip_t *chip)
{
    memset(chip, 0, sizeof *chip);
    return rc522_detect((rc522_t *)ctx, &chip->ver);
}

static stark_err_t rc522_fe_field(void *ctx, bool on)
{
    return rc522_field((rc522_t *)ctx, on);
}

static stark_err_t rc522_fe_poll(void *ctx, bool *found, nfc_tag_t *tag)
{
    return rc522_activate((rc522_t *)ctx, found, tag);
}

static stark_err_t rc522_fe_exchange(void *ctx, const uint8_t *cmd, size_t n, uint8_t *out,
                                     size_t cap, size_t *got)
{
    if (n > NFC_EXCHANGE_CMD_MAX || cap > NFC_EXCHANGE_REPLY_MAX) {
        return STARK_ERR_INVALID_ARG;
    }
    /* NOTE: no reply is longer than READ's 16 bytes, so the driver's frame bounds cap. */
    size_t room = cap < RC522_FRAME_MAX ? cap : RC522_FRAME_MAX;
    return rc522_exchange((rc522_t *)ctx, cmd, n, out, room, got);
}

static void rc522_fe_release(void *ctx)
{
    rc522_halt((rc522_t *)ctx);
}

void nfc_frontend_rc522(nfc_frontend_t *fe, rc522_t *d)
{
    fe->name = "rc522";
    fe->detect = rc522_fe_detect;
    fe->field = rc522_fe_field;
    fe->poll = rc522_fe_poll;
    fe->exchange = rc522_fe_exchange;
    fe->release = rc522_fe_release;
    fe->ctx = d;
}
