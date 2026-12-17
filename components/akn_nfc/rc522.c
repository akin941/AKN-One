/*
 * rc522.c — the MFRC522 driver (rc522.h). Pure.
 */
#include "rc522.h"
#include <string.h>

/* One transceive's reply, as the chip reports it. */
typedef struct {
    size_t len;        /* bytes read from the FIFO */
    uint8_t last_bits; /* valid bits of the last byte; 0: all 8 */
    bool collision;
    uint8_t coll_pos; /* 1..32: the first colliding bit, counted as the frame sits in the FIFO */
} rx_t;

void rc522_bind(rc522_t *d, const rc522_io_t *io)
{
    memset(d, 0, sizeof *d);
    d->io = *io;
}

uint16_t rc522_crc_a(const uint8_t *data, size_t n)
{
    uint16_t crc = 0x6363u;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = (uint8_t)(data[i] ^ (uint8_t)crc);
        b = (uint8_t)(b ^ (uint8_t)(b << 4));
        crc = (uint16_t)((crc >> 8) ^ ((uint16_t)b << 8) ^ ((uint16_t)b << 3) ^ (b >> 4));
    }
    return crc;
}

bool rc522_version_known(uint8_t version)
{
    return version == 0x91u || version == 0x92u || version == 0x88u || version == 0x12u ||
           version == 0xB2u;
}

static akn_err_t bus(rc522_t *d, akn_err_t err)
{
    if (err != AKN_OK) {
        d->stats.bus_errors++;
    }
    return err;
}

static akn_err_t wr(rc522_t *d, uint8_t reg, uint8_t val)
{
    return bus(d, d->io.write(d->io.ctx, reg, &val, 1));
}

static akn_err_t rd(rc522_t *d, uint8_t reg, uint8_t *val)
{
    *val = 0;
    return bus(d, d->io.read(d->io.ctx, reg, val, 1));
}

/* Waits for the reply: RxIRq (or IdleIRq) is a reply, TimerIRq none at all. */
static akn_err_t wait_reply(rc522_t *d)
{
    uint32_t start = d->io.now_ms(d->io.ctx);
    for (unsigned spins = 0;; spins++) {
        uint8_t irq = 0;
        AKN_CHECK_RET(rd(d, RC522_REG_COM_IRQ, &irq));
        if ((irq & (RC522_IRQ_RX | RC522_IRQ_IDLE)) != 0) {
            return AKN_OK;
        }
        if ((irq & RC522_IRQ_TIMER) != 0) {
            d->stats.no_answer++;
            return AKN_ERR_NOT_FOUND;
        }
        if (d->io.now_ms(d->io.ctx) - start >= RC522_CHIP_TIMEOUT_MS) {
            d->stats.chip_timeouts++;
            return AKN_ERR_TIMEOUT;
        }
        if (spins >= RC522_SPINS) {
            d->io.delay_ms(d->io.ctx, 1);
        }
    }
}

/*
 * One Transceive: n bytes out (tx_last_bits of the last one; 0 = all 8), the reply into rx
 * (its first byte stored from bit rx_align on). AKN_ERR_NOT_FOUND: no reply;
 * AKN_ERR_IO: parity, framing or overflow, or more than cap bytes; a bit collision is
 * AKN_OK with r->collision set.
 */
static akn_err_t transceive(rc522_t *d, const uint8_t *tx, size_t n, uint8_t tx_last_bits,
                              uint8_t rx_align, uint8_t *rx, size_t cap, rx_t *r)
{
    memset(r, 0, sizeof *r);
    uint8_t framing = (uint8_t)((rx_align << 4) | tx_last_bits);
    AKN_CHECK_RET(wr(d, RC522_REG_COMMAND, RC522_CMD_IDLE));
    AKN_CHECK_RET(wr(d, RC522_REG_COM_IRQ, RC522_IRQ_CLEAR_ALL));
    AKN_CHECK_RET(wr(d, RC522_REG_FIFO_LEVEL, RC522_FIFO_FLUSH));
    AKN_CHECK_RET(bus(d, d->io.write(d->io.ctx, RC522_REG_FIFO_DATA, tx, n)));
    AKN_CHECK_RET(wr(d, RC522_REG_BIT_FRAMING, framing));
    AKN_CHECK_RET(wr(d, RC522_REG_COMMAND, RC522_CMD_TRANSCEIVE));
    AKN_CHECK_RET(wr(d, RC522_REG_BIT_FRAMING, (uint8_t)(framing | RC522_START_SEND)));
    AKN_CHECK_RET(wait_reply(d));
    uint8_t err = 0;
    AKN_CHECK_RET(rd(d, RC522_REG_ERROR, &err));
    if ((err & RC522_ERR_RESERVED) != 0) {
        /* NOTE: SPI has no acknowledge; a chip that is gone reads as all ones on a pulled-up
         * MISO, and that must count towards a lost module, not look like "no tag". */
        d->stats.chip_timeouts++;
        return AKN_ERR_TIMEOUT;
    }
    if ((err & (RC522_ERR_BUF_OVFL | RC522_ERR_PARITY | RC522_ERR_PROTOCOL)) != 0) {
        d->stats.protocol_errors++;
        return AKN_ERR_IO;
    }
    uint8_t level = 0;
    AKN_CHECK_RET(rd(d, RC522_REG_FIFO_LEVEL, &level));
    level &= 0x7Fu;
    if (level > cap) {
        d->stats.protocol_errors++;
        return AKN_ERR_IO;
    }
    if (level > 0) {
        AKN_CHECK_RET(bus(d, d->io.read(d->io.ctx, RC522_REG_FIFO_DATA, rx, level)));
    }
    r->len = level;
    uint8_t control = 0;
    AKN_CHECK_RET(rd(d, RC522_REG_CONTROL, &control));
    r->last_bits = (uint8_t)(control & 0x07u);
    if ((err & RC522_ERR_COLL) != 0) {
        uint8_t coll = 0;
        AKN_CHECK_RET(rd(d, RC522_REG_COLL, &coll));
        if ((coll & RC522_COLL_POS_NONE) != 0) {
            d->stats.protocol_errors++;
            return AKN_ERR_IO;
        }
        r->collision = true;
        r->coll_pos = (uint8_t)((coll & 0x1Fu) == 0 ? 32u : (coll & 0x1Fu));
    }
    return AKN_OK;
}

/* A whole-byte frame with CRC_A both ways (or a 4-bit ACK/NAK back). */
static akn_err_t crc_frame(rc522_t *d, const uint8_t *cmd, size_t n, uint8_t *out, size_t cap,
                             size_t *got)
{
    uint8_t tx[RC522_FRAME_MAX];
    uint8_t rx[RC522_FRAME_MAX];
    rx_t r;
    *got = 0;
    if (n > sizeof tx - 2 || cap > sizeof rx) {
        return AKN_ERR_INVALID_ARG;
    }
    memcpy(tx, cmd, n);
    uint16_t crc = rc522_crc_a(cmd, n);
    tx[n] = (uint8_t)crc;
    tx[n + 1] = (uint8_t)(crc >> 8);
    AKN_CHECK_RET(transceive(d, tx, n + 2, 0, 0, rx, sizeof rx, &r));
    if (r.collision) {
        d->stats.protocol_errors++;
        return AKN_ERR_IO;
    }
    if (r.len == 1 && r.last_bits == 4) { /* ACK or NAK */
        return (rx[0] & 0x0Fu) == RC522_ACK ? AKN_OK : AKN_ERR_IO;
    }
    if (r.last_bits != 0 || r.len < 3) {
        d->stats.protocol_errors++;
        return AKN_ERR_IO;
    }
    crc = rc522_crc_a(rx, r.len - 2);
    if (rx[r.len - 2] != (uint8_t)crc || rx[r.len - 1] != (uint8_t)(crc >> 8)) {
        d->stats.crc_errors++;
        return AKN_ERR_IO;
    }
    if (r.len - 2 > cap) {
        d->stats.protocol_errors++;
        return AKN_ERR_IO;
    }
    if (r.len > 2) {
        memcpy(out, rx, r.len - 2);
    }
    *got = r.len - 2;
    return AKN_OK;
}

akn_err_t rc522_detect(rc522_t *d, uint8_t *version)
{
    *version = 0;
    AKN_CHECK_RET(wr(d, RC522_REG_COMMAND, RC522_CMD_SOFT_RESET));
    uint8_t cmd = RC522_POWER_DOWN;
    for (unsigned i = 0; i < 3 && (cmd & RC522_POWER_DOWN) != 0; i++) {
        d->io.delay_ms(d->io.ctx, RC522_RESET_MS);
        AKN_CHECK_RET(rd(d, RC522_REG_COMMAND, &cmd));
    }
    AKN_CHECK_RET(rd(d, RC522_REG_VERSION, version));
    if (*version == 0x00u || *version == 0xFFu) {
        return AKN_ERR_NOT_FOUND;
    }
    if (!rc522_version_known(*version)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if ((cmd & RC522_POWER_DOWN) != 0) {
        return AKN_ERR_TIMEOUT; /* still in reset */
    }
    static const uint8_t init[][2] = {
        {RC522_REG_T_MODE, 0x80},      /* TAuto: the timer starts when a frame is sent */
        {RC522_REG_T_PRESCALER, 0xA9}, /* 13.56 MHz / (2 x 169 + 1): a 25 us tick */
        {RC522_REG_T_RELOAD_HI, 0x03}, /* 1000 ticks: no reply within 25 ms is none */
        {RC522_REG_T_RELOAD_LO, 0xE8},
        {RC522_REG_TX_ASK, 0x40},  /* 100 % ASK, as type A needs */
        {RC522_REG_MODE, 0x3D},    /* CRC preset 6363 (unused: CRC_A is ours) */
        {RC522_REG_TX_MODE, 0x00}, /* 106 kbit/s, no hardware CRC */
        {RC522_REG_RX_MODE, 0x00},
        {RC522_REG_COM_IEN, 0x00}, /* polled: the IRQ pin is not used */
    };
    for (size_t i = 0; i < sizeof init / sizeof init[0]; i++) {
        AKN_CHECK_RET(wr(d, init[i][0], init[i][1]));
    }
    d->version = *version;
    return rc522_field(d, false);
}

akn_err_t rc522_present(rc522_t *d)
{
    uint8_t v = 0;
    AKN_CHECK_RET(rd(d, RC522_REG_VERSION, &v));
    return v == d->version && rc522_version_known(v) ? AKN_OK : AKN_ERR_NOT_FOUND;
}

akn_err_t rc522_field(rc522_t *d, bool on)
{
    uint8_t v = 0;
    AKN_CHECK_RET(rd(d, RC522_REG_TX_CONTROL, &v));
    v = on ? (uint8_t)(v | RC522_TX_RF_ON) : (uint8_t)(v & (uint8_t)~RC522_TX_RF_ON);
    return wr(d, RC522_REG_TX_CONTROL, v);
}

/* RF trouble is "no tag", as the PN532 reports a failed activation; the rest is returned. */
static bool rf_trouble(akn_err_t err)
{
    return err == AKN_ERR_NOT_FOUND || err == AKN_ERR_IO;
}

/*
 * The anticollision loop of one cascade level (ISO/IEC 14443-3 §6.5.3): cl gets the
 * level's 4 UID bytes and BCC. At a collision the bit is taken as 1 and the loop goes on
 * with the bits known so far. *ok false: no single tag answered cleanly.
 *
 * NOTE: CollReg's CollPos is read as the first colliding bit's position in the frame as
 * it is stored in the FIFO (RxAlign included, 1-based). The data sheet does not spell out
 * how CollPos counts with RxAlign != 0; only a second collision in the same level depends
 * on it, and reading it wrong makes that poll see no tag — never a wrong UID, since the
 * BCC and the select's SAK with CRC_A still have to match. UNVERIFIED on hardware.
 */
static akn_err_t anticollision(rc522_t *d, uint8_t sel, uint8_t cl[5], bool *ok)
{
    *ok = false;
    memset(cl, 0, 5);
    unsigned known = 0; /* UID CLn bits known, 0..32 */
    for (unsigned round = 0; round <= 32u; round++) {
        unsigned full = known / 8u;
        unsigned extra = known % 8u;
        uint8_t tx[7];
        tx[0] = sel;
        tx[1] = (uint8_t)(((2u + full) << 4) | extra); /* NVB */
        size_t n = 2u + full + (extra != 0 ? 1u : 0u);
        memcpy(tx + 2, cl, n - 2u);
        uint8_t rx[5];
        rx_t r;
        akn_err_t err =
            transceive(d, tx, n, (uint8_t)extra, (uint8_t)extra, rx, sizeof rx - full, &r);
        if (rf_trouble(err)) {
            return AKN_OK;
        }
        AKN_CHECK_RET(err);
        if (r.len > 0) {
            uint8_t low = (uint8_t)((1u << extra) - 1u); /* the bits we sent ourselves */
            rx[0] = (uint8_t)((rx[0] & (uint8_t)~low) | (cl[full] & low));
            memcpy(cl + full, rx, r.len);
        }
        if (!r.collision) {
            if (full + r.len != 5u || r.last_bits != 0) {
                d->stats.protocol_errors++;
                return AKN_OK;
            }
            if ((uint8_t)(cl[0] ^ cl[1] ^ cl[2] ^ cl[3]) != cl[4]) {
                d->stats.protocol_errors++; /* BCC */
                return AKN_OK;
            }
            *ok = true;
            return AKN_OK;
        }
        unsigned pos = full * 8u + r.coll_pos; /* 1-based UID CLn bit */
        if (pos <= known || pos > 32u) {
            d->stats.protocol_errors++;
            return AKN_OK;
        }
        d->stats.collisions++;
        unsigned bit = pos - 1u;
        uint8_t keep = (uint8_t)((2u << (bit % 8u)) - 1u); /* bits 0..bit of that byte */
        cl[bit / 8u] = (uint8_t)((cl[bit / 8u] & keep) | (1u << (bit % 8u)));
        memset(cl + bit / 8u + 1u, 0, 4u - bit / 8u);
        known = pos;
    }
    return AKN_OK;
}

akn_err_t rc522_activate(rc522_t *d, bool *found, nfc_tag_t *tag)
{
    static const uint8_t sel[3] = {RC522_PICC_SEL_CL1, RC522_PICC_SEL_CL2, RC522_PICC_SEL_CL3};
    *found = false;
    AKN_CHECK_RET(wr(d, RC522_REG_COLL, 0x00)); /* ValuesAfterColl 0: bits after it read 0 */
    const uint8_t wupa = RC522_PICC_WUPA;
    uint8_t atqa[2] = {0};
    rx_t r;
    akn_err_t err = transceive(d, &wupa, 1, 7, 0, atqa, sizeof atqa, &r);
    if (rf_trouble(err)) {
        return AKN_OK;
    }
    AKN_CHECK_RET(err);
    /* NOTE: several tags answer ATQA at once; a collision there is normal and the
     * anticollision loop below picks one. */
    if (r.len != 2 || (r.last_bits != 0 && !r.collision)) {
        d->stats.protocol_errors++;
        return AKN_OK;
    }
    nfc_tag_t t;
    memset(&t, 0, sizeof t);
    t.atqa = (uint16_t)((atqa[1] << 8) | atqa[0]);
    for (unsigned level = 0; level < 3u; level++) {
        uint8_t cl[5];
        bool ok = false;
        AKN_CHECK_RET(anticollision(d, sel[level], cl, &ok));
        if (!ok) {
            return AKN_OK;
        }
        uint8_t cmd[7] = {sel[level], 0x70};
        memcpy(cmd + 2, cl, 5);
        uint8_t sak = 0;
        size_t got = 0;
        err = crc_frame(d, cmd, sizeof cmd, &sak, 1, &got);
        if (rf_trouble(err)) {
            return AKN_OK;
        }
        AKN_CHECK_RET(err);
        if (got != 1) {
            d->stats.protocol_errors++;
            return AKN_OK;
        }
        if ((sak & RC522_SAK_CASCADE) == 0) {
            memcpy(t.uid + t.uid_len, cl, 4);
            t.uid_len = (uint8_t)(t.uid_len + 4u);
            t.sak = sak;
            *tag = t;
            *found = true;
            return AKN_OK;
        }
        if (cl[0] != RC522_CASCADE_TAG || level == 2u) {
            d->stats.protocol_errors++;
            return AKN_OK;
        }
        memcpy(t.uid + t.uid_len, cl + 1, 3);
        t.uid_len = (uint8_t)(t.uid_len + 3u);
    }
    return AKN_OK;
}

akn_err_t rc522_exchange(rc522_t *d, const uint8_t *cmd, size_t n, uint8_t *out, size_t cap,
                           size_t *got)
{
    return crc_frame(d, cmd, n, out, cap, got);
}

void rc522_halt(rc522_t *d)
{
    static const uint8_t cmd[2] = {RC522_PICC_HLTA, 0x00};
    size_t got = 0;
    /* A halted tag answers nothing; whatever comes back changes nothing. */
    (void)crc_frame(d, cmd, sizeof cmd, NULL, 0, &got);
}

/* ---- MIFARE Classic (AKN-0013, ADR-0054) --------------------------------- */

void rc522_deauthenticate(rc522_t *d)
{
    uint8_t status2 = 0;
    if (d == NULL || rd(d, RC522_REG_STATUS2, &status2) != AKN_OK) {
        return;
    }
    (void)wr(d, RC522_REG_STATUS2, (uint8_t)(status2 & (uint8_t)~RC522_STATUS2_CRYPTO1));
}

bool rc522_crypto_on(rc522_t *d)
{
    uint8_t status2 = 0;
    if (d == NULL || rd(d, RC522_REG_STATUS2, &status2) != AKN_OK) {
        return false;
    }
    return (status2 & RC522_STATUS2_CRYPTO1) != 0;
}

akn_err_t rc522_authenticate(rc522_t *d, uint8_t block, bool key_b,
                             const uint8_t key[6], rc522_auth_result_t *result)
{
    if (d == NULL || key == NULL || result == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *result = RC522_AUTH_ERROR;
    rc522_deauthenticate(d);
    AKN_CHECK_RET(wr(d, RC522_REG_COMMAND, RC522_CMD_IDLE));
    AKN_CHECK_RET(wr(d, RC522_REG_COM_IRQ, RC522_IRQ_CLEAR_ALL));
    AKN_CHECK_RET(wr(d, RC522_REG_FIFO_LEVEL, RC522_FIFO_FLUSH));
    uint8_t frame[8] = {key_b ? RC522_MF_AUTH_KEY_B : RC522_MF_AUTH_KEY_A, block};
    memcpy(frame + 2, key, 6);
    AKN_CHECK_RET(bus(d, d->io.write(d->io.ctx, RC522_REG_FIFO_DATA, frame, sizeof frame)));
    AKN_CHECK_RET(wr(d, RC522_REG_COMMAND, RC522_CMD_MFAUTHENT));
    akn_err_t err = wait_reply(d);
    if (err == AKN_ERR_NOT_FOUND) {
        *result = RC522_AUTH_NO_ANSWER;
        return err;
    }
    if (err != AKN_OK) {
        return err;
    }
    uint8_t err_reg = 0;
    AKN_CHECK_RET(rd(d, RC522_REG_ERROR, &err_reg));
    if ((err_reg & RC522_ERR_RESERVED) != 0) {
        d->stats.chip_timeouts++;
        return AKN_ERR_TIMEOUT;
    }
    uint8_t status2 = 0;
    AKN_CHECK_RET(rd(d, RC522_REG_STATUS2, &status2));
    if ((status2 & RC522_STATUS2_CRYPTO1) != 0) {
        *result = RC522_AUTH_OK;
        return AKN_OK;
    }
    *result = RC522_AUTH_FAILED;
    d->stats.auth_failed++;
    return AKN_OK;
}

akn_err_t rc522_read_block(rc522_t *d, uint8_t block, uint8_t out[16])
{
    if (d == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    const uint8_t cmd[2] = {RC522_MF_READ, block};
    size_t got = 0;
    AKN_CHECK_RET(crc_frame(d, cmd, sizeof cmd, out, 16, &got));
    if (got != 16) {
        d->stats.protocol_errors++;
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

akn_err_t rc522_write_block(rc522_t *d, uint8_t block, const uint8_t data[16])
{
    if (d == NULL || data == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    const uint8_t cmd[2] = {RC522_MF_WRITE, block};
    size_t got = 0;
    AKN_CHECK_RET(crc_frame(d, cmd, sizeof cmd, NULL, 0, &got));
    if (got != 0) {
        d->stats.protocol_errors++;
        return AKN_ERR_IO;
    }
    AKN_CHECK_RET(crc_frame(d, data, 16, NULL, 0, &got));
    if (got != 0) {
        d->stats.protocol_errors++;
        return AKN_ERR_IO;
    }
    return AKN_OK;
}
