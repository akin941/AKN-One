/*
 * akn_hal.h — L1, thin port layer: time, GPIO, PWM.
 *
 * Deliberately small — it exists so L2 cores and host tests can be built
 * without ESP-IDF, not to abstract all of ESP-IDF (ARCHITECTURE.md §6.2).
 * No SPI wrapper: akn_board initialises SPI2 directly; devices attach
 * via esp_lcd / spi_bus_add_device in their own port files.
 *
 * Host-includable: no ESP-IDF headers here, so this header compiles
 * unchanged for both akn_hal_esp.c (target) and
 * test/host/support/akn_hal_host.c (host tests). ESP-IDF error
 * translation (akn_err_from_esp()) is NOT here — it takes esp_err_t,
 * which would break that host-includability, so it lives in the
 * ESP-IDF-only akn_hal_esp.h instead.
 *
 * GPIO pin numbers are never defined here. Callers get them from
 * akn_board_pins() (AGENTS.md: akn_board is the only pin-number
 * source of truth) and pass them in as plain ints.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "akn_err.h"

/* ---- Time ----------------------------------------------------------- */

/* Microseconds since boot. Target: esp_timer_get_time(). Host: a fake
 * counter that only advances when a test calls hal_host_set_now_us()
 * (test/host/support/akn_hal_host_control.h) — host tests never sleep. */
uint64_t akn_hal_now_us(void);

/* Blocking delay. Target: vTaskDelay(). Host: no-op (tests never sleep). */
void akn_hal_delay_ms(uint32_t ms);

/* Busy-wait delay for short waits (AKN-0702: a pulse under 1 ms). Target: esp_rom_delay_us().
 * Host: records the time and never waits. Not for more than 1 ms: use akn_hal_delay_ms(). */
void akn_hal_delay_us(uint32_t us);

/* ---- GPIO -------------------------------------------------------------
 *
 * A pin outside 0-48 (ESP32-S3's real GPIO range) is rejected with
 * AKN_ERR_INVALID_ARG by config_input()/config_output() on both
 * implementations (verified against ESP-IDF's own gpio_config() range
 * check, which returns the same code — this is not a host-only
 * invention). read()/write() have no error channel (bool/void); both
 * implementations degrade safely for an out-of-range pin instead
 * (read() returns false, write() is a no-op) rather than only being
 * "safe" on one side.
 *
 * akn_hal_gpio_read() after akn_hal_gpio_config_input(pin, pullup):
 * if nothing external drives the pin, the read reflects the pull-up/
 * pull-down setting (true if pullup, false otherwise) — this is standard
 * MCU pull resistor behaviour, not a HAL invention, and the fake models
 * it the same way (it has no concept of an external driver, so it always
 * reflects the pull setting; the real target only matches this when the
 * pin genuinely is undriven — an actively-driven pin always wins on
 * hardware, which the fake cannot represent).
 */

akn_err_t akn_hal_gpio_config_input(int pin, bool pullup);
akn_err_t akn_hal_gpio_config_output(int pin, bool initial);
bool akn_hal_gpio_read(int pin);
void akn_hal_gpio_write(int pin, bool level);

/* ---- Lab pads (AKN-0701, ADR-0023 §3) ---------------------------------------
 *
 * Pad calls for the lab transport (akn_lab_transport). Like the calls above they
 * check range only (AKN_ERR_INVALID_ARG outside 0-48); which pins a lab tool may
 * touch is akn_board's decision (akn_board_pin_class()), made by the callers.
 */
typedef enum { AKN_HAL_PULL_NONE, AKN_HAL_PULL_UP, AKN_HAL_PULL_DOWN } akn_hal_pull_t;

/* Input with the input buffer on, interrupts off and the chosen internal pull (about 45 kOhm). */
akn_err_t akn_hal_gpio_config_in(int pin, akn_hal_pull_t pull);

/*
 * Output at the weakest drive strength (GPIO_DRIVE_CAP_0, about 5 mA), no pull, the input
 * buffer left on so akn_hal_gpio_read() reads the pad back. The level is set before the
 * output is enabled. AKN_ERR_IO, with the pad released, when the drive strength cannot be
 * confirmed.
 */
akn_err_t akn_hal_gpio_config_out_weak(int pin, bool initial);

/* The pad is released: input, no pull, interrupts off. */
akn_err_t akn_hal_gpio_hiz(int pin);

/*
 * The weakest drive strength (GPIO_DRIVE_CAP_0) for a pad that a peripheral drives (the lab's
 * PWM, which routes LEDC to the pad), confirmed by reading it back; AKN_ERR_IO when it cannot
 * be. A pad that was an output through akn_hal_gpio_config_out_weak() or a PWM output is
 * reset by the next akn_hal_gpio_config_in()/hiz(), whatever it was routed to.
 */
akn_err_t akn_hal_gpio_drive_weak(int pin);

/*
 * Edge capture (AKN-0703, ADR-0023 §4): a GPIO any-edge interrupt timestamps every edge on an
 * input pad with the CPU cycle counter, for `window_us`, then removes the interrupt again.
 *
 *   ts, cap   the ring the caller owns: the first `cap` stamps are stored (cap 0: only counted)
 *   *n        stamps stored, at most cap
 *   *seen     edges seen, counted up to cap + 1 (cap > 0) or AKN_HAL_EDGES_GATE_MAX (cap 0):
 *             the capture ends at once when that many have come, so a signal too fast for the
 *             ring cannot hold the CPU in the interrupt; seen > cap means the ring overflowed
 *   *first_level  the pad's level just before the interrupt was enabled
 *
 * The pad is left as it was (an input with its pull). A cancel (akn_hal_gpio_edges_cancel(),
 * any task, no lock) ends the wait within 10 ms and returns AKN_ERR_STATE; the interrupt is
 * removed on every way out. AKN_ERR_INVALID_ARG for a pin outside 0-48, a NULL output, `cap`
 * above 0 with no ring, or a window of 0 or more than 4.1 s. Callers are serialised. The target
 * interrupt handler is in IRAM; the host fake returns what hal_host_edges_set() was given.
 */
#define AKN_HAL_EDGES_GATE_MAX 4096u
akn_err_t akn_hal_gpio_edges(int pin, uint32_t window_us, uint32_t *ts, size_t cap, size_t *n,
                                 uint32_t *seen, bool *first_level);
void akn_hal_gpio_edges_cancel(void);

/* The clock the stamps count at, in hertz (the CPU clock: 240 000 000 on the target). */
uint32_t akn_hal_tick_hz(void);

/* ---- PWM (LEDC) --------------------------------------------------------
 *
 * Channel allocation is caller-specified, not hardcoded here — but V0 has
 * exactly two PWM consumers, and this is their fixed assignment for as
 * long as V0 lasts:
 *
 *   channel 0 — buzzer   (components/akn_buzzer, not yet implemented)
 *   channel 1 — backlight (components/akn_display, not yet implemented)
 *   channel 2 — the lab's PWM output (akn_lab_transport, AKN-0702)
 *   channel 3 — the LF module's 125 kHz carrier, timer 3, 8-bit (akn_lf_transport, AKN-1104;
 *               configured there directly: 10 bits cannot reach 125 kHz)
 *
 * A caller that needs a different channel is free to pass one; nothing
 * here enforces this table. It exists so two future components don't
 * pick the same channel independently.
 */

akn_err_t akn_hal_pwm_init(int pin, uint32_t hz, uint8_t channel);
akn_err_t akn_hal_pwm_set_freq(uint8_t channel, uint32_t hz);

/* pct > 100 is clamped to 100, not rejected — both implementations agree
 * on this; there is no invalid duty value a caller can pass. */
akn_err_t akn_hal_pwm_set_duty_pct(uint8_t channel, uint8_t pct);

/*
 * Stops one LEDC channel with the idle level low (AKN-0702: the lab's channel 2). Only that
 * channel is touched: the buzzer's and the backlight's keep running. The pad it drove is released
 * by akn_hal_gpio_hiz(). Channel 2 is the lab's: nothing else may use it.
 */
akn_err_t akn_hal_pwm_stop(uint8_t channel);

/*
 * A steady 50 % square wave of hz on pin, on LEDC channel/timer `channel`, at the widest duty
 * resolution the clock allows for hz (AKN-1104: the LF module's 125 kHz carrier on channel 3,
 * which 10 bits cannot reach). Stopped with akn_hal_pwm_stop(), the pad then released with
 * akn_hal_gpio_hiz().
 */
akn_err_t akn_hal_pwm_square(int pin, uint32_t hz, uint8_t channel);

/* ---- Open-drain timed slots (AKN-1104, 1-Wire) ------------------------
 *
 * akn_hal_od_config() makes pin an open-drain output with its input enabled, released (high
 * through the pull-up). akn_hal_od_slot() is one bus slot: it pulls the line low for low_us,
 * releases it, samples it sample_us after the slot began (0: no sample), and returns once
 * slot_us have passed since the slot began, all with interrupts off on this core so the edges
 * land where the protocol needs them. Returns the level sampled (true when sample_us is 0).
 * low_us < sample_us <= slot_us <= 1000 unless sample_us is 0.
 */
akn_err_t akn_hal_od_config(int pin);
bool akn_hal_od_slot(int pin, uint32_t low_us, uint32_t sample_us, uint32_t slot_us);
