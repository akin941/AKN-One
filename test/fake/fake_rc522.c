/*
 * fake_rc522.c — a test-only MFRC522 (fake_rc522.h). Pure.
 *
 * NOTE: the CRC_A, bit packing and anticollision answers here are deliberately not
 * akn_nfc's: a bug shared by the driver and the fake would cancel out. The two meet
 * only on the register values and FIFO bytes.
 */
#include "fake_rc522.h"
#include <string.h>

#define REG_COMMAND     0x01u
#define REG_COM_IRQ     0x04u
#define REG_ERROR       0x06u
#define REG_STATUS2     0x08u
#define REG_FIFO_DATA   0x09u
#define REG_FIFO_LEVEL  0x0Au
#define REG_CONTROL     0x0Cu
#define REG_BIT_FRAMING 0x0Du
#define REG_COLL        0x0Eu
#define REG_TX_CONTROL  0x14u
#define REG_VERSION     0x37u

#define FIFO_SIZE       64u
#define MAX_BITS        (FIFO_SIZE * 8u)
#define TAGS            2u
#define STATUS2_CRYPTO1 0x08u

typedef enum { ST_IDLE, ST_READY, ST_ACTIVE, ST_HALT } tag_state_t;

typedef struct {
    bool present;
    fake_tag_t tag;
    tag_state_t state;
    unsigned level; /* the cascade level being resolved while READY */
    bool write_pending;
    uint8_t write_block;
} sim_tag_t;

typedef struct { /* a reply, one bit per byte, LSB of each byte first */
    uint8_t bit[MAX_BITS];
    unsigned n;
} bits_t;

static struct {
    uint8_t version;
    uint8_t reg[0x40];
    uint8_t fifo[FIFO_SIZE];
    unsigned level;
    unsigned rd;
    fake_rc522_fault_t fault;
    int times;
    sim_tag_t tag[TAGS];
    bool vanish_armed;
    unsigned vanish_left;
    struct {
        uint8_t key_a[FAKE_RC522_MAX_SECTORS][6];
        uint8_t key_b[FAKE_RC522_MAX_SECTORS][6];
        uint8_t mem[FAKE_RC522_MAX_BLOCKS][16];
    } classic;
    fake_rc522_stats_t st;
} s;

static bool take(fake_rc522_fault_t f)
{
    if (s.fault != f || s.times == 0) {
        return false;
    }
    if (s.times > 0 && --s.times == 0) {
        s.fault = FAKE_RC522_NONE;
    }
    return true;
}

static void soft_reset(void)
{
    memset(s.reg, 0, sizeof s.reg);
    s.reg[REG_COMMAND] = 0x20;
    s.reg[0x02] = 0x80;
    s.reg[REG_COM_IRQ] = 0x14;
    s.reg[REG_CONTROL] = 0x10;
    s.reg[REG_COLL] = 0x80;
    s.reg[0x11] = 0x3F;
    s.reg[REG_TX_CONTROL] = 0x80;
    s.reg[REG_VERSION] = s.version;
    s.level = 0;
    s.rd = 0;
    s.st.field = false;
    for (unsigned i = 0; i < TAGS; i++) {
        s.tag[i].state = ST_IDLE;
        s.tag[i].write_pending = false;
        s.tag[i].write_block = 0;
    }
}

void fake_rc522_reset(uint8_t version)
{
    memset(&s, 0, sizeof s);
    s.version = version;
    soft_reset();
}

void fake_rc522_fault(fake_rc522_fault_t f, int times)
{
    s.fault = f;
    s.times = f == FAKE_RC522_NONE ? 0 : times;
}

static void place(sim_tag_t *t, const fake_tag_t *src)
{
    memset(t, 0, sizeof *t);
    if (src != NULL) {
        t->present = true;
        t->tag = *src;
    }
}

static bool classic_sak(uint8_t sak)
{
    return sak == 0x08u || sak == 0x88u || sak == 0x09u || sak == 0x18u;
}

static uint16_t classic_blocks(uint8_t sak)
{
    if (sak == 0x09u) {
        return 20;
    }
    if (sak == 0x18u) {
        return 256;
    }
    return 64;
}

static uint8_t classic_block_sector(uint8_t sak, uint8_t block)
{
    if (sak == 0x18u && block >= 128u) {
        return (uint8_t)(32u + (unsigned)(block - 128u) / 16u);
    }
    return (uint8_t)(block / 4u);
}

static void classic_init(void)
{
    memset(s.classic.key_a, 0xFF, sizeof s.classic.key_a);
    memset(s.classic.key_b, 0xFF, sizeof s.classic.key_b);
    for (unsigned b = 0; b < FAKE_RC522_MAX_BLOCKS; b++) {
        for (unsigned j = 0; j < 16u; j++) {
            s.classic.mem[b][j] = (uint8_t)((b * 16u + j) & 0xFFu);
        }
    }
}

void fake_rc522_tag(const fake_tag_t *t)
{
    place(&s.tag[0], t);
    s.vanish_armed = false;
    if (t != NULL && classic_sak(t->sak)) {
        classic_init();
    }
}

void fake_rc522_classic_set_key(uint8_t sector, bool key_b, const uint8_t key[6])
{
    if (sector >= FAKE_RC522_MAX_SECTORS || key == NULL) {
        return;
    }
    memcpy(key_b ? s.classic.key_b[sector] : s.classic.key_a[sector], key, 6);
}

void fake_rc522_classic_set_block(uint8_t block, const uint8_t data[16])
{
    if (data == NULL) {
        return;
    }
    memcpy(s.classic.mem[block], data, 16);
}

const uint8_t *fake_rc522_classic_block(uint8_t block)
{
    return s.classic.mem[block];
}

void fake_rc522_second_tag(const fake_tag_t *t)
{
    place(&s.tag[1], t);
}

void fake_rc522_vanish_after(unsigned exchanges)
{
    s.vanish_armed = true;
    s.vanish_left = exchanges;
}

const fake_tag_t *fake_rc522_current_tag(void)
{
    return s.tag[0].present ? &s.tag[0].tag : NULL;
}

const fake_rc522_stats_t *fake_rc522_stats(void)
{
    return &s.st;
}

/* ---- the tag side ------------------------------------------------------------ */

static uint16_t crc_a(const uint8_t *p, size_t n)
{
    uint32_t crc = 0x6363u;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) {
            crc = (crc & 1u) != 0 ? (crc >> 1) ^ 0x8408u : crc >> 1;
        }
    }
    return (uint16_t)crc;
}

static bool crc_ok(const uint8_t *p, size_t n)
{
    if (n < 3) {
        return false;
    }
    uint16_t c = crc_a(p, n - 2);
    return p[n - 2] == (uint8_t)(c & 0xFFu) && p[n - 1] == (uint8_t)(c >> 8);
}

static void put_bytes(bits_t *b, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        for (unsigned k = 0; k < 8; k++) {
            b->bit[b->n++] = (uint8_t)((p[i] >> k) & 1u);
        }
    }
}

static void put_crc_frame(bits_t *b, const uint8_t *p, size_t n)
{
    uint8_t f[20];
    memcpy(f, p, n);
    uint16_t c = crc_a(p, n);
    f[n] = (uint8_t)(c & 0xFFu);
    f[n + 1] = (uint8_t)(c >> 8);
    if (take(FAKE_RC522_BAD_CRC)) {
        f[n + 1] ^= 0x5Au;
    }
    put_bytes(b, f, n + 2);
}

static void put_nibble(bits_t *b, uint8_t v)
{
    for (unsigned k = 0; k < 4; k++) {
        b->bit[b->n++] = (uint8_t)((v >> k) & 1u);
    }
}

/* Cascade levels: 1, 2 or 3 for a 4-, 7- or 10-byte UID. */
static unsigned levels_of(const fake_tag_t *t)
{
    return t->uid_len == 4 ? 1u : t->uid_len == 7 ? 2u : 3u;
}

/* The UID CLn of cascade level lv: 4 bytes (cascade tag first unless last) and BCC. */
static void cln(const fake_tag_t *t, unsigned lv, uint8_t out[5])
{
    unsigned last = levels_of(t) - 1u;
    if (lv < last) {
        out[0] = 0x88;
        memcpy(out + 1, t->uid + 3u * lv, 3);
    } else {
        memcpy(out, t->uid + 3u * lv, 4);
    }
    out[4] = (uint8_t)(out[0] ^ out[1] ^ out[2] ^ out[3]);
}

static void to_idle(sim_tag_t *t)
{
    t->state = ST_IDLE;
    t->level = 0;
    t->write_pending = false;
    t->write_block = 0;
}

/* A short frame (7 bits). */
static void on_short(sim_tag_t *t, uint8_t cmd, bits_t *b)
{
    if (cmd == 0x52u || (cmd == 0x26u && t->state != ST_HALT)) {
        t->state = ST_READY;
        t->level = 0;
        const uint8_t atqa[2] = {(uint8_t)(t->tag.atqa & 0xFFu), (uint8_t)(t->tag.atqa >> 8)};
        put_bytes(b, atqa, 2);
    }
}

/* SEL / NVB frames while READY: anticollision or select. */
static void on_select(sim_tag_t *t, const uint8_t *tx, size_t n, unsigned last_bits, bits_t *b)
{
    static const uint8_t sel[3] = {0x93, 0x95, 0x97};
    if (n < 2 || t->level >= levels_of(&t->tag) || tx[0] != sel[t->level]) {
        to_idle(t);
        return;
    }
    uint8_t c[5];
    cln(&t->tag, t->level, c);
    if (tx[1] == 0x70) { /* SELECT */
        if (n != 9 || last_bits != 0 || !crc_ok(tx, n) || memcmp(tx + 2, c, 5) != 0) {
            if (n == 9 && !crc_ok(tx, n)) {
                s.st.bad_crc_in++;
            }
            to_idle(t);
            return;
        }
        uint8_t sak = 0x04; /* cascade: the UID goes on */
        if (t->level + 1u == levels_of(&t->tag)) {
            sak = t->tag.sak;
            t->state = ST_ACTIVE;
        } else {
            t->level++;
        }
        put_crc_frame(b, &sak, 1);
        return;
    }
    unsigned nbytes = tx[1] >> 4;
    unsigned nbits = tx[1] & 0x0Fu;
    unsigned known = (nbytes - 2u) * 8u + nbits;
    if (nbytes < 2 || nbits > 7 || known > 32 || n != nbytes + (nbits != 0 ? 1u : 0u) ||
        (nbits != 0 && last_bits != nbits)) {
        to_idle(t);
        return;
    }
    for (unsigned i = 0; i < known; i++) { /* only a tag whose UID starts so answers */
        if (((tx[2 + i / 8u] >> (i % 8u)) & 1u) != ((c[i / 8u] >> (i % 8u)) & 1u)) {
            return;
        }
    }
    for (unsigned i = known; i < 40u; i++) {
        b->bit[b->n++] = (uint8_t)((c[i / 8u] >> (i % 8u)) & 1u);
    }
}

/* A frame to the ACTIVE tag. */
static void on_command(sim_tag_t *t, const uint8_t *tx, size_t n, bits_t *b)
{
    if (!crc_ok(tx, n)) {
        s.st.bad_crc_in++;
        return; /* a tag ignores a corrupt frame */
    }
    n -= 2;
    if (n == 2 && tx[0] == 0x50 && tx[1] == 0x00) {
        t->state = ST_HALT;
        return;
    }
    s.st.tag_frames++;
    if (t == &s.tag[0] && s.vanish_armed) {
        if (s.vanish_left == 0) {
            t->present = false;
            s.vanish_armed = false;
            return;
        }
        s.vanish_left--;
    }
    const fake_tag_t *g = &t->tag;
    if (g->type2 && tx[0] == 0x30 && n == 2 && tx[1] < g->pages) { /* READ, rolling over */
        uint8_t r[16];
        for (unsigned i = 0; i < 16; i++) {
            unsigned page = (tx[1] + i / 4u) % g->pages;
            r[i] = g->mem[page * 4u + i % 4u];
        }
        put_crc_frame(b, r, sizeof r);
        return;
    }
    if (g->type2 && tx[0] == 0xA2 && n == 6 && tx[1] < g->pages) { /* WRITE */
        if (s.st.writes < FAKE_MAX_WRITES) {
            s.st.write_page[s.st.writes] = tx[1];
        }
        s.st.writes++;
        if (g->ro_from == 0 || tx[1] < g->ro_from) {
            memcpy(&t->tag.mem[tx[1] * 4u], tx + 2, 4);
        }
        put_nibble(b, 0x0A);
        return;
    }
    if (g->type2 && g->has_version && tx[0] == 0x60 && n == 1) { /* GET_VERSION */
        put_crc_frame(b, g->version, 8);
        return;
    }
    if (!g->type2 && classic_sak(g->sak)) {
        if ((s.reg[REG_STATUS2] & STATUS2_CRYPTO1) == 0) {
            put_nibble(b, 0x00); /* not authenticated yet */
            to_idle(t);
            return;
        }
        uint16_t total = classic_blocks(g->sak);
        if (t->write_pending) {
            if (n == 16 && t->write_block < total) {
                memcpy(s.classic.mem[t->write_block], tx, 16);
                s.st.classic_writes++;
                if (s.st.classic_writes <= FAKE_MAX_WRITES) {
                    s.st.classic_write_block[s.st.classic_writes - 1u] = t->write_block;
                }
                if (s.st.writes < FAKE_MAX_WRITES) {
                    s.st.write_page[s.st.writes] = t->write_block;
                }
                s.st.writes++;
                t->write_pending = false;
                put_nibble(b, 0x0A);
                return;
            }
            put_nibble(b, 0x00);
            to_idle(t);
            return;
        }
        if (tx[0] == 0x30 && n == 2 && tx[1] < total) { /* READ */
            s.st.classic_reads++;
            put_crc_frame(b, s.classic.mem[tx[1]], 16);
            return;
        }
        if (tx[0] == 0xA0 && n == 2 && tx[1] < total) { /* WRITE, data follows */
            t->write_pending = true;
            t->write_block = tx[1];
            put_nibble(b, 0x0A);
            return;
        }
    }
    put_nibble(b, 0x00); /* NAK: back to IDLE, select again */
    to_idle(t);
}

static void tag_rx(sim_tag_t *t, const uint8_t *tx, size_t n, unsigned last_bits, bits_t *b)
{
    b->n = 0;
    if (!t->present) {
        return;
    }
    if (n == 1 && last_bits == 7) {
        on_short(t, (uint8_t)(tx[0] & 0x7Fu), b);
        return;
    }
    switch (t->state) {
        case ST_READY:
            on_select(t, tx, n, last_bits, b);
            return;
        case ST_ACTIVE:
            on_command(t, tx, n, b);
            return;
        case ST_IDLE:
        case ST_HALT:
        default:
            return;
    }
}

/* ---- the chip side ----------------------------------------------------------- */

static void set_irq(uint8_t bits)
{
    s.reg[REG_COM_IRQ] = (uint8_t)(s.reg[REG_COM_IRQ] | bits);
}

/* Bits into the FIFO from bit rx_align of its first byte. */
static void deliver(const bits_t *b, unsigned rx_align)
{
    memset(s.fifo, 0, sizeof s.fifo);
    unsigned total = rx_align + b->n;
    if (total > MAX_BITS) {
        s.reg[REG_ERROR] = (uint8_t)(s.reg[REG_ERROR] | 0x10u); /* BufferOvfl */
        total = MAX_BITS;
    }
    for (unsigned i = rx_align; i < total; i++) {
        s.fifo[i / 8u] = (uint8_t)(s.fifo[i / 8u] | (b->bit[i - rx_align] << (i % 8u)));
    }
    s.level = (total + 7u) / 8u;
    s.rd = 0;
    s.reg[REG_CONTROL] = (uint8_t)((s.reg[REG_CONTROL] & 0xF8u) | (total % 8u));
}

static void transceive(void)
{
    uint8_t tx[FIFO_SIZE];
    size_t n = s.level;
    memcpy(tx, s.fifo, n);
    unsigned last_bits = s.reg[REG_BIT_FRAMING] & 0x07u;
    unsigned rx_align = (s.reg[REG_BIT_FRAMING] >> 4) & 0x07u;
    s.level = 0;
    s.rd = 0;
    s.reg[REG_ERROR] = 0;
    s.reg[REG_CONTROL] = (uint8_t)(s.reg[REG_CONTROL] & 0xF8u);
    s.st.transceives++;
    /* What the reader sent, counted once whoever answers. */
    if (n == 1 && last_bits == 7 && (tx[0] & 0x7Fu) == 0x52u) {
        s.st.wupa++;
    } else if (n >= 2 && (tx[0] == 0x93u || tx[0] == 0x95u || tx[0] == 0x97u)) {
        if (tx[1] == 0x70u) {
            s.st.selects++;
        } else {
            s.st.anticoll++;
        }
    } else if (n == 4 && tx[0] == 0x50u && tx[1] == 0x00u) {
        s.st.hlta++;
    }
    if (take(FAKE_RC522_STUCK)) {
        return;
    }
    static bits_t r[TAGS];
    unsigned answering = 0;
    for (unsigned i = 0; i < TAGS; i++) {
        r[i].n = 0;
        if (s.st.field) {
            tag_rx(&s.tag[i], tx, n, last_bits, &r[i]);
        }
        answering += r[i].n > 0 ? 1u : 0u;
    }
    if (answering == 0) {
        set_irq(0x01); /* TimerIRq: nobody answered in time */
        return;
    }
    static bits_t out;
    out.n = 0;
    int coll = -1;
    for (unsigned i = 0; i < TAGS; i++) {
        if (r[i].n == 0) {
            continue;
        }
        if (out.n == 0) {
            out = r[i];
            continue;
        }
        unsigned m = r[i].n > out.n ? r[i].n : out.n;
        for (unsigned k = 0; k < m && coll < 0; k++) {
            if (k >= r[i].n || k >= out.n || r[i].bit[k] != out.bit[k]) {
                coll = (int)k;
            }
        }
        if (r[i].n > out.n) {
            out.n = r[i].n;
        }
    }
    if (coll >= 0) {
        if ((s.reg[REG_COLL] & 0x80u) == 0) { /* ValuesAfterColl 0: cleared from there on */
            for (unsigned k = (unsigned)coll; k < out.n; k++) {
                out.bit[k] = 0;
            }
        }
        unsigned pos = rx_align + (unsigned)coll + 1u; /* as the frame sits in the FIFO */
        s.reg[REG_COLL] = (uint8_t)((s.reg[REG_COLL] & 0x80u) | (pos >= 32u ? 0u : pos));
        s.reg[REG_ERROR] = (uint8_t)(s.reg[REG_ERROR] | 0x08u);
    }
    if (take(FAKE_RC522_PARITY)) {
        s.reg[REG_ERROR] = (uint8_t)(s.reg[REG_ERROR] | 0x02u);
    }
    deliver(&out, rx_align);
    set_irq(s.reg[REG_ERROR] != 0 ? 0x22u : 0x20u); /* RxIRq (and ErrIRq) */
}

/* MFAuthent execution: FIFO holds auth command (0x60/0x61), block, 6-byte key. */
static void run_mfauthent(void)
{
    uint8_t frame[8] = {0};
    size_t n = s.level;
    if (n > sizeof frame) {
        n = sizeof frame;
    }
    memcpy(frame, s.fifo, n);
    s.level = 0;
    s.rd = 0;
    s.reg[REG_ERROR] = 0;
    s.reg[REG_STATUS2] = (uint8_t)(s.reg[REG_STATUS2] & (uint8_t)~STATUS2_CRYPTO1);
    if (take(FAKE_RC522_STUCK)) {
        return;
    }
    sim_tag_t *t = NULL;
    for (unsigned i = 0; i < TAGS; i++) {
        if (s.tag[i].present && !s.tag[i].tag.type2 && classic_sak(s.tag[i].tag.sak) &&
            s.tag[i].state == ST_ACTIVE) {
            t = &s.tag[i];
            break;
        }
    }
    if (!s.st.field || t == NULL || n != 8 || (frame[0] != 0x60u && frame[0] != 0x61u)) {
        set_irq(0x01); /* TimerIRq: no tag answered */
        return;
    }
    if (t == &s.tag[0] && s.vanish_armed) {
        if (s.vanish_left == 0) {
            t->present = false;
            s.vanish_armed = false;
            set_irq(0x01);
            return;
        }
        s.vanish_left--;
    }
    if (frame[1] >= classic_blocks(t->tag.sak)) {
        s.st.mfauthent_fail++;
        s.reg[REG_ERROR] = (uint8_t)(s.reg[REG_ERROR] | 0x01u);
        to_idle(t);
        set_irq(0x10);
        return;
    }
    uint8_t sector = classic_block_sector(t->tag.sak, frame[1]);
    const uint8_t *key = frame[0] == 0x61u ? s.classic.key_b[sector] : s.classic.key_a[sector];
    if (memcmp(key, frame + 2, 6) == 0) {
        s.reg[REG_STATUS2] = (uint8_t)(s.reg[REG_STATUS2] | STATUS2_CRYPTO1);
        s.st.mfauthent_ok++;
        set_irq(0x10); /* IdleIRq: authenticated, Crypto1 on */
        return;
    }
    s.st.mfauthent_fail++;
    s.reg[REG_ERROR] = (uint8_t)(s.reg[REG_ERROR] | 0x01u); /* ProtocolErr: auth failed */
    to_idle(t);
    set_irq(0x10);
}

static void write_one(uint8_t reg, uint8_t v)
{
    switch (reg) {
        case REG_COMMAND: {
            uint8_t cmd = v & 0x0Fu;
            if (cmd == 0x0Fu) {
                soft_reset();
                return;
            }
            if (cmd == 0x0Eu) {
                s.st.mfauthent++;
                s.reg[REG_COMMAND] = (uint8_t)((s.reg[REG_COMMAND] & 0xF0u) | cmd);
                run_mfauthent();
                return;
            } else if (cmd != 0x00u && cmd != 0x0Cu) {
                s.st.other_cmds++;
            }
            s.reg[REG_COMMAND] = (uint8_t)((s.reg[REG_COMMAND] & 0xF0u) | cmd);
            return;
        }
        case REG_COM_IRQ:
            if ((v & 0x80u) != 0) {
                s.reg[REG_COM_IRQ] = (uint8_t)(s.reg[REG_COM_IRQ] | (v & 0x7Fu));
            } else {
                s.reg[REG_COM_IRQ] = (uint8_t)(s.reg[REG_COM_IRQ] & ~(v & 0x7Fu));
            }
            return;
        case REG_FIFO_DATA:
            if (s.level < FIFO_SIZE) {
                s.fifo[s.level++] = v;
            } else {
                s.reg[REG_ERROR] = (uint8_t)(s.reg[REG_ERROR] | 0x10u);
            }
            return;
        case REG_FIFO_LEVEL:
            if ((v & 0x80u) != 0) {
                s.level = 0;
                s.rd = 0;
            }
            return;
        case REG_BIT_FRAMING:
            s.reg[reg] = (uint8_t)(v & 0x7Fu);
            if ((v & 0x80u) != 0 && (s.reg[REG_COMMAND] & 0x0Fu) == 0x0Cu) {
                transceive();
            }
            return;
        case REG_COLL:
            s.reg[reg] = (uint8_t)((s.reg[reg] & 0x7Fu) | (v & 0x80u));
            return;
        case REG_TX_CONTROL: {
            bool on = (v & 0x03u) == 0x03u;
            if (on && !s.st.field) {
                s.st.field_on_cnt++;
            }
            if (!on) {
                s.reg[REG_STATUS2] = (uint8_t)(s.reg[REG_STATUS2] & (uint8_t)~STATUS2_CRYPTO1);
                for (unsigned i = 0; i < TAGS; i++) {
                    to_idle(&s.tag[i]); /* no field, no power: a HALT is forgotten */
                }
            }
            s.st.field = on;
            s.reg[reg] = v;
            return;
        }
        case REG_VERSION:
        case REG_ERROR:
        case REG_CONTROL:
            return; /* read-only here */
        default:
            s.reg[reg & 0x3Fu] = v;
            return;
    }
}

akn_err_t fake_rc522_write(uint8_t reg, const uint8_t *buf, size_t len)
{
    if (take(FAKE_RC522_BUS_ERROR)) {
        return AKN_ERR_IO;
    }
    if (take(FAKE_RC522_ABSENT) || take(FAKE_RC522_FLOATING)) {
        return AKN_OK;
    }
    if (reg >= 0x40u || buf == NULL || len == 0 || (len > 1 && reg != REG_FIFO_DATA)) {
        return AKN_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < len; i++) {
        write_one(reg, buf[i]);
    }
    return AKN_OK;
}

akn_err_t fake_rc522_read(uint8_t reg, uint8_t *buf, size_t len)
{
    if (take(FAKE_RC522_BUS_ERROR)) {
        return AKN_ERR_IO;
    }
    if (reg >= 0x40u || buf == NULL || len == 0 || (len > 1 && reg != REG_FIFO_DATA)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (take(FAKE_RC522_ABSENT)) {
        memset(buf, 0, len);
        return AKN_OK;
    }
    if (take(FAKE_RC522_FLOATING)) {
        memset(buf, 0xFF, len);
        return AKN_OK;
    }
    for (size_t i = 0; i < len; i++) {
        switch (reg) {
            case REG_FIFO_DATA:
                buf[i] = s.rd < s.level ? s.fifo[s.rd++] : 0;
                break;
            case REG_FIFO_LEVEL:
                buf[i] = (uint8_t)(s.level - s.rd);
                break;
            default:
                buf[i] = s.reg[reg];
                break;
        }
    }
    return AKN_OK;
}
