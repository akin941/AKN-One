/*
 * lab_transport_hal.c — the lab transport on the hardware (akn_lab_transport.h): a thin
 * wrapper over akn_hal's pad calls. It holds no pin number: akn_board classifies, and
 * every call checks that class again (akn_lab_pad_ok()) before the HAL is touched.
 * Host-compilable (no ESP-IDF header): test_lab_service.c runs it over the fake HAL.
 */
#include "akn_hal.h"
#include "akn_lab_transport.h"

#define PULSE_SLICE_MS 10u /* the longest wait between looks at the cancel flag */

static bool s_open;
static volatile bool s_cancel;

akn_err_t akn_lab_transport_open(void)
{
    s_open = true;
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
    switch (pull) {
        case AKN_LAB_PAD_NONE:
            return akn_hal_gpio_config_in(pin, AKN_HAL_PULL_NONE);
        case AKN_LAB_PAD_UP:
            return akn_hal_gpio_config_in(pin, AKN_HAL_PULL_UP);
        case AKN_LAB_PAD_DOWN:
            return akn_hal_gpio_config_in(pin, AKN_HAL_PULL_DOWN);
        default:
            return AKN_ERR_INVALID_ARG;
    }
}

akn_err_t akn_lab_transport_pad_out(int pin, bool level)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (!akn_lab_pad_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    return akn_hal_gpio_config_out_weak(pin, level);
}

akn_err_t akn_lab_transport_pad_read(int pin, bool *level)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (!akn_lab_pad_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (level == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *level = akn_hal_gpio_read(pin);
    return AKN_OK;
}

akn_err_t akn_lab_transport_pad_hiz(int pin)
{
    if (!akn_lab_pad_hiz_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    return akn_hal_gpio_hiz(pin);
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
    /* NOTE: the duty is set before the pad is driven weakly, and the channel is the lab's own
     * (AKN_LAB_PWM_CHANNEL): the buzzer's and the backlight's are never named here. */
    akn_err_t err = akn_hal_pwm_init(pin, hz, (uint8_t)AKN_LAB_PWM_CHANNEL);
    if (err == AKN_OK) {
        err = akn_hal_pwm_set_duty_pct((uint8_t)AKN_LAB_PWM_CHANNEL, duty_pct);
    }
    if (err == AKN_OK) {
        err = akn_hal_gpio_drive_weak(pin);
    }
    if (err != AKN_OK) {
        (void)akn_hal_pwm_stop((uint8_t)AKN_LAB_PWM_CHANNEL);
        (void)akn_hal_gpio_hiz(pin);
    }
    return err;
}

akn_err_t akn_lab_transport_pwm_stop(int pin)
{
    if (!akn_lab_pad_hiz_ok(pin)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    akn_err_t err = akn_hal_pwm_stop((uint8_t)AKN_LAB_PWM_CHANNEL);
    akn_err_t herr = akn_hal_gpio_hiz(pin);
    return err != AKN_OK ? err : herr;
}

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
    s_cancel = false;
    akn_err_t err = akn_hal_gpio_config_out_weak(pin, level);
    if (err != AKN_OK) {
        return err;
    }
    if (us < 1000u) {
        akn_hal_delay_us(us);
    } else {
        for (uint32_t left = us / 1000u; left > 0u && !s_cancel;) {
            uint32_t slice = left < PULSE_SLICE_MS ? left : PULSE_SLICE_MS;
            akn_hal_delay_ms(slice);
            left -= slice;
        }
    }
    return akn_hal_gpio_config_out_weak(pin, !level);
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
    return akn_hal_gpio_edges(pin, window_us, ts, cap, n, seen, first_level);
}

void akn_lab_transport_edges_cancel(void)
{
    akn_hal_gpio_edges_cancel();
}

uint32_t akn_lab_transport_tick_hz(void)
{
    return akn_hal_tick_hz();
}
