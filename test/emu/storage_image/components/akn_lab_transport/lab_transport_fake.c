/*
 * lab_transport_fake.c — test substitute for components/akn_lab_transport (ADR-0023 §2): the
 * same API, answered by the test-only pad model (test/fake/fake_lab.c) instead of the GPIO
 * matrix. Test image only. Like production it applies the shared pin guard
 * (akn_lab_pad_ok(), akn_lab_pad_hiz_ok()), so it can never touch a pin the policy
 * refuses; the pad model itself knows no policy.
 *
 * Scenarios steer the model through GDB pokes (scripts/test_emu.py POKE_VARS), each applied
 * before the next pad call after it changes:
 *   emu_lab_ext_pin   the pad an external source is on (default 38)
 *   emu_lab_ext_mode  0 none, 1 high, 2 low (a short to ground), 3 square wave
 *   emu_lab_ext_hz    ... its frequency and
 *   emu_lab_ext_duty  ... duty in percent, for mode 3
 *   emu_lab_wire      from * 64 + to: that pad's output (or PWM) is the external source of `to`
 *                     (0 removes the wire)
 *   emu_lab_fault     a fake_lab_fault_t on any pad, until it changes again (0 clears it)
 * With a wire in place a PWM start is followed by the model's own check: the destination pad is
 * sampled 1000 times over four periods and `lab: wire <from> -> <to> edges=<n> high=<pct>%`
 * is logged. The model's clock is the emulated clock, so a square wave runs in emulated time.
 * The edge capture (AKN-0703) stamps the edges of the pad's source (the external one, or a wire)
 * at 240 MHz from that clock, and then waits the window out in 10 ms slices like the hardware, so
 * a measurement takes the time it would; the tick is the model's, not the CPU's.
 * The I2C group (AKN-0704) is the same bus as everything else in this image: the five lab devices
 * of the model (0x23, 0x3C, 0x48, 0x68, 0x76), the module ID EEPROMs of the fake 24C02 transport at
 * 0x50 and 0x51 and the fake PN532 at 0x24 (both asked through their own transports, so one scan
 * shows one consistent bus and a NACK from either is a NACK here), behind the production header's
 * guard (akn_lab_i2c_args_ok(), akn_lab_i2c_allowed()). Pokes:
 *   emu_lab_i2c_devs   a bitmask over the five lab devices (0x1F at boot: all of them)
 *   emu_lab_i2c_fault  0 none, 1 NACK_ALL, 2 TIMEOUT at 0x48 (the sweep goes on without it), 3
 * STUCK (every call times out, which ends the sweep after three), 4 DROP_DEVICE at 0x68 (it answers
 * once and vanishes); until it changes again
 * The UART group (AKN-0705) is the model's UART peer behind the production header's guard
 * (akn_lab_uart_args_ok(), akn_lab_uart_pins_ok()); reads and writes wait in emulated time like
 * a wire (a write for its characters' wire time, a read up to its timeout). Pokes: emu_lab_uart 0
 * silent, 1 TX looped to RX, 2 an echo peer, 3 a peer that talks (the text scene of 1 300 bytes,
 * once from the moment the driver opens, and the same scene again and again on the RX pad for
 * auto-baud), 4 the binary scene emu_lab_uart_baud  the peer's baud (a mismatch of more than 3 %
 * garbles and counts errors) emu_lab_uart_fmt   the peer's format index (0 8N1, 1 8E1, 2 8O1, 3
 * 8N2, 4 7E1)
 * The SPI group (AKN-0706) is the model's SPI device behind the production header's guard
 * (akn_lab_spi_args_ok(), akn_lab_spi_slot_ok()) and the lease's own checks (a stale lease, a
 * slot with no chip select), the way akn_module_spi attaches. Pokes: emu_lab_spi 0 none (MISO
 * idles low), 1 a JEDEC flash (9f returns ef 40 18), 2 an echo; emu_lab_fault 4 fails the transfer
 * and 5 makes MISO read all 0xFF. Integration evidence only: nothing here shows a level on a pad
 * (docs/VALIDATION.md §2).
 */
#include "esp_timer.h"
#include "fake_lab.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "akn_lab_transport.h"
#include "akn_log.h"
#include "akn_module_transport.h"
#include "akn_nfc_transport.h"

volatile uint8_t emu_lab_ext_pin = 38;
volatile uint8_t emu_lab_ext_mode;
volatile uint32_t emu_lab_ext_hz = 1000;
volatile uint8_t emu_lab_ext_duty = 50;
volatile uint16_t emu_lab_wire;
volatile uint8_t emu_lab_fault;
volatile uint8_t emu_lab_i2c_devs = FAKE_LAB_I2C_ALL;
volatile uint8_t emu_lab_i2c_fault;
volatile uint8_t emu_lab_uart;
volatile uint32_t emu_lab_uart_baud = 115200;
volatile uint8_t emu_lab_uart_fmt;
volatile uint8_t emu_lab_spi;

#define LAB_PROBE_MS 5u /* what the other fakes are asked with; they do not wait */

static bool s_open;
static volatile bool s_cancel;
static volatile bool s_edges_cancel;
static uint16_t s_ext_key = 0xFFFF; /* the ext pokes as last applied: pin, mode, hz, duty packed */
static uint32_t s_ext_hz_applied = 0xFFFFFFFFu;
static uint8_t s_ext_duty_applied = 0xFF;
static uint16_t s_wire_applied;
static uint8_t s_fault_applied;
static uint8_t s_i2c_devs_applied = FAKE_LAB_I2C_ALL;
static uint8_t s_i2c_fault_applied;
static uint8_t s_uart_applied = 0xFF;
static uint32_t s_uart_baud_applied;
static uint8_t s_uart_fmt_applied = 0xFF;
static bool s_uart_installed;
static bool s_uart_tx;
static uint8_t s_spi_applied;

static void follow_pokes(void)
{
    fake_lab_time_us((uint64_t)esp_timer_get_time());
    uint16_t key = (uint16_t)(((uint16_t)emu_lab_ext_pin << 8) | emu_lab_ext_mode);
    uint32_t hz = emu_lab_ext_hz;
    uint8_t duty = emu_lab_ext_duty;
    if (key != s_ext_key || hz != s_ext_hz_applied || duty != s_ext_duty_applied) {
        if ((s_ext_key >> 8) != (key >> 8) && s_ext_key != 0xFFFF) {
            fake_lab_ext((int)(s_ext_key >> 8), FAKE_LAB_EXT_NONE, 0, 0); /* it moved pads */
        }
        fake_lab_ext((int)(key >> 8), (fake_lab_ext_t)(key & 0xFFu), hz, duty);
        s_ext_key = key;
        s_ext_hz_applied = hz;
        s_ext_duty_applied = duty;
    }
    uint16_t wire = emu_lab_wire;
    if (wire != s_wire_applied) {
        fake_lab_wire(-1, 0);
        if (wire != 0) {
            fake_lab_wire(wire / 64, wire % 64);
        }
        s_wire_applied = wire;
    }
    uint8_t fault = emu_lab_fault;
    if (fault != s_fault_applied && fault < FAKE_LAB_FAULT_COUNT) {
        fake_lab_fault((fake_lab_fault_t)fault, -1, fault == 0 ? 0 : -1);
        s_fault_applied = fault;
    }
}

/* The I2C pokes, applied before each bus call after they change. */
static void follow_i2c_pokes(void)
{
    uint8_t devs = emu_lab_i2c_devs;
    if (devs != s_i2c_devs_applied) {
        fake_lab_i2c_devices(devs);
        s_i2c_devs_applied = devs;
    }
    uint8_t fault = emu_lab_i2c_fault;
    if (fault != s_i2c_fault_applied && fault < FAKE_LAB_I2C_FAULT_COUNT) {
        switch ((fake_lab_i2c_fault_t)fault) {
            case FAKE_LAB_I2C_TIMEOUT:
                fake_lab_i2c_fault(FAKE_LAB_I2C_TIMEOUT, 0x48, -1);
                break;
            case FAKE_LAB_I2C_DROP_DEVICE:
                fake_lab_i2c_fault(FAKE_LAB_I2C_DROP_DEVICE, 0x68, -1);
                break;
            case FAKE_LAB_I2C_FAULT_NONE:
                fake_lab_i2c_fault(FAKE_LAB_I2C_FAULT_NONE, -1, 0);
                break;
            case FAKE_LAB_I2C_NACK_ALL:
            case FAKE_LAB_I2C_STUCK:
            case FAKE_LAB_I2C_FAULT_COUNT:
            default:
                fake_lab_i2c_fault((fake_lab_i2c_fault_t)fault, -1, -1);
                break;
        }
        s_i2c_fault_applied = fault;
    }
}

/* The UART pokes, applied before each UART call after they change; the model's clock is the
 * emulated one. */
static void follow_uart_pokes(void)
{
    fake_lab_time_us((uint64_t)esp_timer_get_time());
    uint8_t mode = emu_lab_uart;
    uint32_t baud = emu_lab_uart_baud;
    uint8_t fmt = emu_lab_uart_fmt;
    if (mode != s_uart_applied || baud != s_uart_baud_applied || fmt != s_uart_fmt_applied) {
        fake_lab_uart_peer((fake_lab_uart_mode_t)mode, baud, fmt);
        s_uart_applied = mode;
        s_uart_baud_applied = baud;
        s_uart_fmt_applied = fmt;
    }
}

/* The module ID EEPROMs and the PN532 are the other fakes' (their transports), asked here. */
static akn_err_t i2c_ext_probe(uint8_t addr)
{
    if (addr == AKN_LAB_I2C_PN532) {
        akn_err_t err = akn_nfc_transport_present(LAB_PROBE_MS);
        return err == AKN_ERR_STATE ? AKN_ERR_NOT_FOUND : err; /* not open: nobody there */
    }
    if (addr >= 0x50u && addr <= 0x57u) {
        return akn_module_transport_probe(addr, LAB_PROBE_MS);
    }
    return AKN_ERR_NOT_FOUND;
}

static akn_err_t i2c_ext_xfer(uint8_t addr, const uint8_t *w, size_t wn, uint8_t *r, size_t rn)
{
    if (addr == AKN_LAB_I2C_PN532) {
        akn_err_t err = wn > 0u ? akn_nfc_transport_write(w, wn, LAB_PROBE_MS) : AKN_OK;
        if (err == AKN_OK && rn > 0u) {
            err = akn_nfc_transport_read(r, rn, LAB_PROBE_MS);
        }
        return err == AKN_ERR_STATE ? AKN_ERR_NOT_FOUND : err;
    }
    if (addr >= 0x50u && addr <= 0x57u) {
        /* The EEPROM transport reads only (ADR-0021 §2); a write never gets here (the guard). */
        if (wn == 1u && rn > 0u) {
            return akn_module_transport_read(addr, w[0], r, rn, LAB_PROBE_MS);
        }
        return AKN_ERR_NOT_SUPPORTED;
    }
    return AKN_ERR_NOT_FOUND;
}

/* The model's own check of a wire: the destination pad over four periods of the PWM output. */
static void check_wire(int from, uint32_t hz)
{
    int to = s_wire_applied % 64;
    if (s_wire_applied == 0 || (int)(s_wire_applied / 64) != from) {
        return;
    }
    uint64_t span = 4000000u / hz; /* four periods, in µs */
    unsigned edges = 0;
    unsigned high = 0;
    bool prev = false;
    for (unsigned i = 0; i < 1000; i++) {
        bool level = false;
        fake_lab_time_us(span * i / 1000u);
        (void)fake_lab_pad_read(to, &level);
        edges += (level && !prev) ? 1u : 0u;
        high += level ? 1u : 0u;
        prev = level;
    }
    AKN_LOGI("lab", "wire %d -> %d edges=%u high=%u%%", from, to, edges, high / 10u);
}

akn_err_t akn_lab_transport_open(void)
{
    if (!s_open) {
        fake_lab_reset();
        fake_lab_i2c_ext(i2c_ext_probe, i2c_ext_xfer);
        fake_lab_uart_pins(akn_board_pins()->lab_uart_tx, akn_board_pins()->lab_uart_rx);
        s_uart_applied = 0xFF; /* the reset forgot the peer: follow the pokes again */
        s_spi_applied = 0;
        s_open = true;
    }
    return AKN_OK;
}

void akn_lab_transport_close(void)
{
    s_open = false;
}

akn_err_t akn_lab_transport_pad_in(int pin, uint8_t pull)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (!akn_lab_pad_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    follow_pokes();
    return fake_lab_pad_in(pin, pull);
}

akn_err_t akn_lab_transport_pad_out(int pin, bool level)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (!akn_lab_pad_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    follow_pokes();
    return fake_lab_pad_out(pin, level);
}

akn_err_t akn_lab_transport_pad_read(int pin, bool *level)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (!akn_lab_pad_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    follow_pokes();
    return fake_lab_pad_read(pin, level);
}

akn_err_t akn_lab_transport_pad_hiz(int pin)
{
    if (!akn_lab_pad_hiz_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    return fake_lab_pad_hiz(pin);
}

akn_err_t akn_lab_transport_pwm_start(int pin, uint32_t hz, uint8_t duty_pct)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (!akn_lab_pad_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (hz < AKN_LAB_PWM_HZ_MIN || hz > AKN_LAB_PWM_HZ_MAX || duty_pct > 100u) {
        return AKN_ERR_INVALID_ARG;
    }
    follow_pokes();
    akn_err_t err = fake_lab_pwm_start(pin, hz, duty_pct);
    if (err == AKN_OK) {
        check_wire(pin, hz);
    }
    return err;
}

akn_err_t akn_lab_transport_pwm_stop(int pin)
{
    if (!akn_lab_pad_hiz_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    return fake_lab_pad_hiz(pin);
}

/* The width is waited out like the hardware's, in slices that the cancel can cut short. */
akn_err_t akn_lab_transport_pulse(int pin, bool level, uint32_t us)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (!akn_lab_pad_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (us < AKN_LAB_PULSE_US_MIN || us > AKN_LAB_PULSE_US_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    follow_pokes();
    s_cancel = false;
    for (uint32_t left = us / 1000u; left > 0u && !s_cancel;) {
        uint32_t slice = left < 10u ? left : 10u;
        vTaskDelay(pdMS_TO_TICKS(slice));
        left -= slice;
    }
    return fake_lab_pulse(pin, level, us);
}

void akn_lab_transport_pulse_cancel(void)
{
    s_cancel = true;
}

akn_err_t akn_lab_transport_pad_edges(int pin, uint32_t window_us, uint32_t *ts, size_t cap,
                                          size_t *n, uint32_t *seen, bool *first_level)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (!akn_lab_pad_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (window_us < AKN_LAB_EDGES_WINDOW_US_MIN || window_us > AKN_LAB_EDGES_WINDOW_US_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    follow_pokes();
    follow_uart_pokes(); /* auto-baud listens to the UART peer's stream on the RX pad */
    s_edges_cancel = false;
    akn_err_t err = fake_lab_pad_edges(pin, window_us, ts, cap, n, seen, first_level);
    if (err != AKN_OK) {
        return err;
    }
    /* The stamps cover the window; the wait is what makes the measurement take its time. A fast
     * source ends the capture early on the hardware (the ring is full), so does it here. */
    uint32_t limit = cap > 0u ? (uint32_t)cap + 1u : AKN_LAB_EDGES_GATE_MAX;
    for (uint32_t left = window_us / 1000u; left > 0u && *seen < limit && !s_edges_cancel;) {
        uint32_t slice = left < 10u ? left : 10u;
        vTaskDelay(pdMS_TO_TICKS(slice));
        left -= slice;
    }
    return s_edges_cancel ? AKN_ERR_STATE : AKN_OK;
}

void akn_lab_transport_edges_cancel(void)
{
    s_edges_cancel = true;
}

uint32_t akn_lab_transport_tick_hz(void)
{
    return FAKE_LAB_TICK_HZ;
}

akn_err_t akn_lab_transport_i2c_probe(uint8_t addr, uint32_t timeout_ms)
{
    if (!akn_lab_i2c_args_ok(addr, 0u, 0u, 0u, timeout_ms)) {
        return AKN_ERR_INVALID_ARG;
    }
    follow_i2c_pokes();
    return fake_lab_i2c_probe(addr);
}

akn_err_t akn_lab_transport_i2c_xfer(uint8_t addr, uint32_t hz, const uint8_t *w, size_t wn,
                                         uint8_t *r, size_t rn, uint32_t timeout_ms)
{
    if (!akn_lab_i2c_args_ok(addr, wn, rn, hz, timeout_ms) || (wn > 0u && w == NULL) ||
        (rn > 0u && r == NULL)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!akn_lab_i2c_allowed(akn_board_pins(), (akn_module_caps() & AKN_CAP_NFC) != 0u,
                               addr, wn, rn)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    follow_i2c_pokes();
    return fake_lab_i2c_xfer(addr, w, wn, r, rn);
}

/* ---- the lab UART (AKN-0705) -----------------------------------------------------------------
 */

akn_err_t akn_lab_transport_uart_open(uint32_t baud, uint8_t fmt, size_t rx_buf, bool tx)
{
    if (!akn_lab_uart_args_ok(baud, fmt, rx_buf)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (!akn_lab_uart_pins_ok(akn_board_pins())) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (s_uart_installed) {
        return AKN_ERR_STATE;
    }
    follow_uart_pokes();
    akn_err_t err = fake_lab_uart_open(baud, fmt, rx_buf, tx);
    if (err == AKN_OK) {
        s_uart_installed = true;
        s_uart_tx = tx;
    }
    return err;
}

/* Waits up to the timeout for a character, a tick at a time, like the driver's blocking read. */
int akn_lab_transport_uart_read(uint8_t *buf, size_t max, uint32_t timeout_ms,
                                  akn_lab_uart_err_t *errs)
{
    if (errs != NULL) {
        *errs = (akn_lab_uart_err_t){0};
    }
    if (buf == NULL || max == 0u || max > AKN_LAB_UART_READ_MAX ||
        timeout_ms > AKN_LAB_UART_TIMEOUT_MS_MAX) {
        return -(int)AKN_ERR_INVALID_ARG;
    }
    if (!s_uart_installed) {
        return -(int)AKN_ERR_STATE;
    }
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    uint32_t fe = 0;
    uint32_t pe = 0;
    uint32_t ov = 0;
    size_t n;
    for (;;) {
        follow_uart_pokes();
        n = fake_lab_uart_read(buf, max, &fe, &pe, &ov);
        if (n > 0u || esp_timer_get_time() >= deadline) {
            break;
        }
        vTaskDelay(1);
    }
    if (errs != NULL) {
        *errs = (akn_lab_uart_err_t){.framing = fe, .parity = pe, .overrun = ov};
    }
    return (int)n;
}

/* The call returns when the last character has left: the wire time, in slices. */
int akn_lab_transport_uart_write(const uint8_t *buf, size_t n, uint32_t timeout_ms)
{
    if (buf == NULL || n == 0u || n > AKN_LAB_UART_WRITE_MAX ||
        timeout_ms > AKN_LAB_UART_TIMEOUT_MS_MAX) {
        return -(int)AKN_ERR_INVALID_ARG;
    }
    if (!s_uart_installed || !s_uart_tx) {
        return -(int)AKN_ERR_STATE;
    }
    follow_uart_pokes();
    size_t sent = fake_lab_uart_write(buf, n);
    uint32_t wire_us = fake_lab_uart_wire_us(sent);
    if (wire_us / 1000u > timeout_ms) {
        return -(int)AKN_ERR_TIMEOUT;
    }
    int64_t until = esp_timer_get_time() + (int64_t)wire_us;
    while (esp_timer_get_time() < until) {
        vTaskDelay(1);
    }
    return (int)sent;
}

akn_err_t akn_lab_transport_uart_set_baud(uint32_t baud)
{
    if (baud < AKN_LAB_UART_BAUD_MIN || baud > AKN_LAB_UART_BAUD_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_uart_installed) {
        return AKN_ERR_STATE;
    }
    return fake_lab_uart_set_baud(baud);
}

void akn_lab_transport_uart_close(void)
{
    if (s_uart_installed) {
        fake_lab_uart_close();
        s_uart_installed = false;
        s_uart_tx = false;
    }
}

/* ---- SPI on a leased module slot (AKN-0706) ---------------------------------------------------
 */

akn_err_t akn_lab_transport_spi_xfer(const akn_module_lease_t *l, uint32_t hz, uint8_t mode,
                                         const uint8_t *tx, uint8_t *rx, size_t n)
{
    if (l == NULL || tx == NULL || rx == NULL || !akn_lab_spi_args_ok(hz, mode, n)) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_module_entry_t list[AKN_MODULE_ENTRIES];
    size_t count = akn_module_list(list, AKN_MODULE_ENTRIES);
    if (count > AKN_MODULE_ENTRIES) {
        count = AKN_MODULE_ENTRIES;
    }
    if (!akn_lab_spi_slot_ok(list, count, (int)l->slot)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    int cs = -1;
    int irq0 = -1;
    int irq1 = -1;
    akn_err_t err = akn_module_lease_pins(l, &cs, &irq0, &irq1);
    if (err != AKN_OK) {
        return err;
    }
    if (cs < 0) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    follow_pokes(); /* the fault poke */
    uint8_t dev = emu_lab_spi;
    if (dev != s_spi_applied && dev < FAKE_LAB_SPI_MODES) {
        fake_lab_spi_device((fake_lab_spi_mode_t)dev);
        s_spi_applied = dev;
    }
    return fake_lab_spi_xfer(l->slot, hz, mode, tx, rx, n);
}
