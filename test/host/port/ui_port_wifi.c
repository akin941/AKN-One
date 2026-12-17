/*
 * ui_port_wifi.c — host UI test port: fake akn_wifi / akn_ble services, the
 * diag memory no-op and the two BLE formatting helpers the app calls
 * (ui_port_wifi.h). Keeps no radio state beyond what the test sets.
 */
#include "ui_port_wifi.h"

#include <string.h>

static wifi_survey_t s_survey;
static wifi_capture_t s_capture;
static wifi_history_t s_history;
static bool s_wifi_up = true;
static bool s_wifi_running;
static int s_wifi_starts;
static int s_wifi_stops;

static ble_svc_t s_ble;
static bool s_ble_up = true;
static bool s_ble_running;
static int s_ble_starts;
static int s_ble_stops;

void ui_port_wifi_reset(void)
{
    memset(&s_survey, 0, sizeof s_survey);
    memset(&s_capture, 0, sizeof s_capture);
    memset(&s_history, 0, sizeof s_history);
    s_wifi_up = true;
    s_wifi_running = false;
    s_wifi_starts = 0;
    s_wifi_stops = 0;
}

void ui_port_wifi_set_up(bool up)
{
    s_wifi_up = up;
}

void ui_port_wifi_set_survey(const wifi_survey_t *s)
{
    if (s != NULL) {
        s_survey = *s;
    }
}

void ui_port_wifi_set_capture(const wifi_capture_t *c)
{
    if (c != NULL) {
        s_capture = *c;
    }
}

void ui_port_wifi_set_history(const wifi_history_t *h)
{
    if (h != NULL) {
        s_history = *h;
    }
}

int ui_port_wifi_starts(void)
{
    return s_wifi_starts;
}

int ui_port_wifi_stops(void)
{
    return s_wifi_stops;
}

akn_err_t akn_wifi_init(void)
{
    return AKN_OK;
}

akn_err_t akn_wifi_start(void)
{
    s_wifi_starts++;
    if (!s_wifi_up) {
        return AKN_ERR_IO;
    }
    s_wifi_running = true;
    return AKN_OK;
}

void akn_wifi_stop(void)
{
    s_wifi_stops++;
    s_wifi_running = false;
}

bool akn_wifi_ready(void)
{
    return s_wifi_running;
}

void akn_wifi_survey_copy(wifi_survey_t *out)
{
    if (out != NULL) {
        *out = s_survey;
    }
}

void akn_wifi_capture_copy(wifi_capture_t *out)
{
    if (out != NULL) {
        *out = s_capture;
    }
}

void akn_wifi_history_copy(wifi_history_t *out)
{
    if (out != NULL) {
        *out = s_history;
    }
}

uint32_t akn_wifi_capture_visit(wifi_capture_visit_fn fn, void *ctx)
{
    (void)fn;
    (void)ctx;
    return 0u;
}

void ui_port_ble_reset(void)
{
    memset(&s_ble, 0, sizeof s_ble);
    s_ble_up = true;
    s_ble_running = false;
    s_ble_starts = 0;
    s_ble_stops = 0;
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

void akn_diag_log_memory(const char *when)
{
    (void)when;
}
