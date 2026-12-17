/*
 * ui_port_ble.c — host UI test port for the BLE Scanner/Spam app
 * (ui_port_ble.h, TASKS.md AKN-0011). Fakes the passive-scan service
 * (akn_ble), the NimBLE advertising port (akn_ble_attack) and the app's tick
 * source; the app's clock comes from akn_hal_now_us() and tests publish
 * AKN_EVT_TICK themselves.
 */
#include "ui_port_ble.h"

#include <string.h>

#include "akn_ble.h"
#include "akn_ble_attack_port.h"
#include "ble_tick.h"

static ble_svc_t s_ble;
static bool s_ble_up;
static bool s_ble_running;
static int s_ble_starts;
static int s_ble_stops;

static bool s_adv_active;
static akn_err_t s_fail_start;
static unsigned s_adv_starts;
static unsigned s_adv_stops;
static size_t s_adv_len;
static uint8_t s_adv[AKN_BLE_ADV_MAX];
static uint16_t s_adv_itvl;
static uint32_t s_adv_duration;

static bool s_tick_running;

void ui_port_ble_reset(void)
{
    memset(&s_ble, 0, sizeof s_ble);
    s_ble_up = true;
    s_ble_running = false;
    s_ble_starts = 0;
    s_ble_stops = 0;
    ui_port_ble_attack_reset();
}

void ui_port_ble_set_up(bool up)
{
    s_ble_up = up;
}

void ui_port_ble_set_devices(const ble_svc_t *s)
{
    if (s != NULL) {
        s_ble = *s;
    }
}

int ui_port_ble_starts(void)
{
    return s_ble_starts;
}

int ui_port_ble_stops(void)
{
    return s_ble_stops;
}

bool ui_port_ble_running(void)
{
    return s_ble_running;
}

akn_err_t akn_ble_init(void)
{
    return AKN_OK;
}

akn_err_t akn_ble_start(void)
{
    s_ble_starts++;
    if (!s_ble_up) {
        return AKN_ERR_IO;
    }
    s_ble_running = true;
    return AKN_OK;
}

void akn_ble_stop(void)
{
    s_ble_stops++;
    s_ble_running = false;
}

bool akn_ble_ready(void)
{
    return s_ble_running;
}

void akn_ble_devices_copy(ble_svc_t *out)
{
    if (out != NULL) {
        *out = s_ble;
    }
}

void ui_port_ble_attack_reset(void)
{
    s_adv_active = false;
    s_fail_start = AKN_OK;
    s_adv_starts = 0u;
    s_adv_stops = 0u;
    s_adv_len = 0u;
    memset(s_adv, 0, sizeof s_adv);
    s_adv_itvl = 0u;
    s_adv_duration = 0u;
    s_tick_running = false;
}

void ui_port_ble_attack_fail_start(akn_err_t err)
{
    s_fail_start = err;
}

unsigned ui_port_ble_attack_starts(void)
{
    return s_adv_starts;
}

unsigned ui_port_ble_attack_stops(void)
{
    return s_adv_stops;
}

bool ui_port_ble_attack_active(void)
{
    return s_adv_active;
}

size_t ui_port_ble_adv_last_len(void)
{
    return s_adv_len;
}

const uint8_t *ui_port_ble_adv_last(void)
{
    return s_adv;
}

uint16_t ui_port_ble_adv_last_itvl_units(void)
{
    return s_adv_itvl;
}

uint32_t ui_port_ble_adv_last_duration_ms(void)
{
    return s_adv_duration;
}

bool ui_port_ble_tick_running(void)
{
    return s_tick_running;
}

akn_err_t akn_ble_attack_adv_start(const ble_adv_effective_t *eff, const uint8_t *ad,
                                   size_t ad_len)
{
    if (eff == NULL || ad == NULL || ad_len == 0u || ad_len > AKN_BLE_ADV_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_fail_start != AKN_OK) {
        return s_fail_start;
    }
    if (s_adv_active) {
        return AKN_ERR_BUSY;
    }
    s_adv_active = true;
    s_adv_starts++;
    s_adv_len = ad_len;
    memcpy(s_adv, ad, ad_len);
    s_adv_itvl = eff->itvl_units;
    s_adv_duration = eff->duration_ms;
    return AKN_OK;
}

void akn_ble_attack_adv_stop(void)
{
    if (s_adv_active) {
        s_adv_active = false;
        s_adv_stops++;
    }
}

bool akn_ble_attack_adv_active(void)
{
    return s_adv_active;
}

akn_err_t ble_tick_start(void)
{
    s_tick_running = true;
    return AKN_OK;
}

void ble_tick_stop(void)
{
    s_tick_running = false;
}

void akn_diag_log_memory(const char *when)
{
    (void)when;
}
