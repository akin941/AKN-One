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
#include "akn_ble_gatt_port.h"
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

/* Fake GATT client port state. */
static akn_gatt_model_t s_gatt_model;
static akn_gatt_port_state_t s_gatt_state;
static akn_gatt_port_reason_t s_gatt_reason;
static akn_err_t s_gatt_fail_connect;
static akn_err_t s_gatt_fail_read;
static unsigned s_gatt_connects;
static unsigned s_gatt_cancels;
static unsigned s_gatt_reads;
static uint8_t s_gatt_addr[6];
static uint8_t s_gatt_addr_type;
static uint16_t s_gatt_last_read_handle;
static bool s_gatt_read_pending;
static uint32_t s_gatt_read_seq;
static bool s_gatt_read_ok;
static uint16_t s_gatt_read_handle;
static uint8_t s_gatt_read_len;
static uint8_t s_gatt_read_data[AKN_GATT_VALUE_MAX];

/* Fake connection-flood attempt seam (AKN-0024). */
static bool s_ca_active;
static unsigned s_ca_attempts;
static unsigned s_ca_cancels;
static uint8_t s_ca_addr[6];
static uint8_t s_ca_addr_type;
static uint32_t s_ca_timeout_ms;
static uint32_t s_ca_seq;
static akn_gatt_conn_result_t s_ca_result;

void ui_port_ble_reset(void)
{
    memset(&s_ble, 0, sizeof s_ble);
    s_ble_up = true;
    s_ble_running = false;
    s_ble_starts = 0;
    s_ble_stops = 0;
    ui_port_ble_attack_reset();
    ui_port_ble_gatt_reset();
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

void ui_port_ble_gatt_reset(void)
{
    memset(&s_gatt_model, 0, sizeof s_gatt_model);
    s_gatt_state = AKN_GATT_PORT_IDLE;
    s_gatt_reason = AKN_GATT_PORT_REASON_NONE;
    s_gatt_fail_connect = AKN_OK;
    s_gatt_fail_read = AKN_OK;
    s_gatt_connects = 0u;
    s_gatt_cancels = 0u;
    s_gatt_reads = 0u;
    memset(s_gatt_addr, 0, sizeof s_gatt_addr);
    s_gatt_addr_type = 0u;
    s_gatt_last_read_handle = 0u;
    s_gatt_read_pending = false;
    s_gatt_read_seq = 0u;
    s_gatt_read_ok = false;
    s_gatt_read_handle = 0u;
    s_gatt_read_len = 0u;
    memset(s_gatt_read_data, 0, sizeof s_gatt_read_data);
    s_ca_active = false;
    s_ca_attempts = 0u;
    s_ca_cancels = 0u;
    memset(s_ca_addr, 0, sizeof s_ca_addr);
    s_ca_addr_type = 0u;
    s_ca_timeout_ms = 0u;
    s_ca_seq = 0u;
    s_ca_result = AKN_GATT_CONN_RESULT_NONE;
}

void ui_port_ble_gatt_set_model(const akn_gatt_model_t *m)
{
    if (m != NULL) {
        s_gatt_model = *m;
    }
}

void ui_port_ble_gatt_fail_connect(akn_err_t err)
{
    s_gatt_fail_connect = err;
}

void ui_port_ble_gatt_fail_read(akn_err_t err)
{
    s_gatt_fail_read = err;
}

void ui_port_ble_gatt_step_discovering(void)
{
    if (s_gatt_state == AKN_GATT_PORT_CONNECTING) {
        s_gatt_state = AKN_GATT_PORT_DISCOVERING;
        s_gatt_reason = AKN_GATT_PORT_REASON_NONE;
    }
}

void ui_port_ble_gatt_step_ready(void)
{
    if (s_gatt_state == AKN_GATT_PORT_CONNECTING || s_gatt_state == AKN_GATT_PORT_DISCOVERING) {
        s_gatt_state = AKN_GATT_PORT_READY;
        s_gatt_reason = AKN_GATT_PORT_REASON_NONE;
    }
}

void ui_port_ble_gatt_step_disconnect(akn_gatt_port_reason_t reason)
{
    s_gatt_state = AKN_GATT_PORT_DISCONNECTED;
    s_gatt_reason = reason;
    s_gatt_read_pending = false;
}

void ui_port_ble_gatt_step_read(bool ok, uint16_t handle, const uint8_t *data, size_t len)
{
    if (len > AKN_GATT_VALUE_MAX) {
        len = AKN_GATT_VALUE_MAX;
    }
    s_gatt_read_ok = ok;
    s_gatt_read_handle = handle;
    s_gatt_read_len = ok ? (uint8_t)len : 0u;
    memset(s_gatt_read_data, 0, sizeof s_gatt_read_data);
    if (ok && data != NULL && len > 0u) {
        memcpy(s_gatt_read_data, data, len);
    }
    s_gatt_read_pending = false;
    s_gatt_read_seq++;
}

unsigned ui_port_ble_gatt_connects(void)
{
    return s_gatt_connects;
}

unsigned ui_port_ble_gatt_cancels(void)
{
    return s_gatt_cancels;
}

unsigned ui_port_ble_gatt_reads(void)
{
    return s_gatt_reads;
}

uint16_t ui_port_ble_gatt_last_read_handle(void)
{
    return s_gatt_last_read_handle;
}

uint8_t ui_port_ble_gatt_last_addr_type(void)
{
    return s_gatt_addr_type;
}

const uint8_t *ui_port_ble_gatt_last_addr(void)
{
    return s_gatt_addr;
}

akn_gatt_port_state_t ui_port_ble_gatt_state(void)
{
    return s_gatt_state;
}

akn_err_t akn_ble_gatt_port_connect(const uint8_t addr[6], uint8_t addr_type)
{
    if (addr == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    s_gatt_connects++;
    memcpy(s_gatt_addr, addr, 6);
    s_gatt_addr_type = addr_type;
    if (s_gatt_fail_connect != AKN_OK) {
        return s_gatt_fail_connect;
    }
    if (s_gatt_state == AKN_GATT_PORT_CONNECTING ||
        s_gatt_state == AKN_GATT_PORT_DISCOVERING || s_gatt_state == AKN_GATT_PORT_READY) {
        return AKN_ERR_BUSY;
    }
    s_gatt_state = AKN_GATT_PORT_CONNECTING;
    s_gatt_reason = AKN_GATT_PORT_REASON_NONE;
    s_gatt_read_pending = false;
    s_gatt_read_seq = 0u;
    s_gatt_read_ok = false;
    s_gatt_read_len = 0u;
    memset(s_gatt_read_data, 0, sizeof s_gatt_read_data);
    return AKN_OK;
}

void akn_ble_gatt_port_cancel(void)
{
    s_gatt_cancels++;
    if (s_gatt_state == AKN_GATT_PORT_CONNECTING ||
        s_gatt_state == AKN_GATT_PORT_DISCOVERING || s_gatt_state == AKN_GATT_PORT_READY) {
        s_gatt_state = AKN_GATT_PORT_DISCONNECTED;
        s_gatt_reason = AKN_GATT_PORT_REASON_USER;
        s_gatt_read_pending = false;
    }
}

akn_err_t akn_ble_gatt_port_read(uint16_t value_handle)
{
    if (value_handle == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    s_gatt_reads++;
    if (s_gatt_fail_read != AKN_OK) {
        return s_gatt_fail_read;
    }
    if (s_gatt_state != AKN_GATT_PORT_READY || s_gatt_read_pending) {
        return AKN_ERR_STATE;
    }
    s_gatt_read_pending = true;
    s_gatt_last_read_handle = value_handle;
    return AKN_OK;
}

void akn_ble_gatt_port_status_copy(akn_gatt_port_status_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->state = s_gatt_state;
    out->reason = s_gatt_reason;
    out->read_pending = s_gatt_read_pending;
    out->read_seq = s_gatt_read_seq;
    out->read_ok = s_gatt_read_ok;
    out->read_handle = s_gatt_read_handle;
    out->read_len = s_gatt_read_len;
    memcpy(out->read_data, s_gatt_read_data, sizeof out->read_data);
}

bool akn_ble_gatt_port_model_copy(akn_gatt_model_t *out)
{
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (s_gatt_state != AKN_GATT_PORT_READY) {
        return false;
    }
    *out = s_gatt_model;
    return true;
}

akn_err_t akn_ble_gatt_port_conn_attempt(const uint8_t addr[6], uint8_t addr_type,
                                         uint32_t timeout_ms)
{
    if (addr == NULL || timeout_ms < AKN_GATT_CONN_ATTEMPT_MIN_TIMEOUT_MS ||
        timeout_ms > AKN_GATT_CONN_ATTEMPT_MAX_TIMEOUT_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_ca_active) {
        return AKN_ERR_BUSY;
    }
    s_ca_attempts++;
    memcpy(s_ca_addr, addr, sizeof s_ca_addr);
    s_ca_addr_type = addr_type;
    s_ca_timeout_ms = timeout_ms;
    s_ca_active = true;
    s_ca_result = AKN_GATT_CONN_RESULT_NONE;
    return AKN_OK;
}

void akn_ble_gatt_port_conn_cancel(void)
{
    s_ca_cancels++;
    if (s_ca_active) {
        s_ca_active = false;
        s_ca_result = AKN_GATT_CONN_RESULT_NONE;
    }
}

void akn_ble_gatt_port_conn_status_copy(akn_gatt_conn_status_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->active = s_ca_active;
    out->result_seq = s_ca_seq;
    out->result = s_ca_result;
}

void ui_port_ble_conn_step_result(akn_gatt_conn_result_t result)
{
    if (!s_ca_active) {
        return;
    }
    s_ca_active = false;
    s_ca_result = result;
    s_ca_seq++;
}

unsigned ui_port_ble_conn_attempts(void)
{
    return s_ca_attempts;
}

unsigned ui_port_ble_conn_cancels(void)
{
    return s_ca_cancels;
}

bool ui_port_ble_conn_active(void)
{
    return s_ca_active;
}

const uint8_t *ui_port_ble_conn_last_addr(void)
{
    return s_ca_addr;
}

uint8_t ui_port_ble_conn_last_addr_type(void)
{
    return s_ca_addr_type;
}

uint32_t ui_port_ble_conn_last_timeout_ms(void)
{
    return s_ca_timeout_ms;
}
