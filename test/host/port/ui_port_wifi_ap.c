/*
 * ui_port_wifi_ap.c — host UI test port: fake AP/HTTP/DNS port and tick
 * source for the Wi-Fi Evil Twin app (ui_port_wifi_ap.h). The app's clock
 * comes from akn_hal_now_us() and tests publish AKN_EVT_TICK themselves.
 */
#include "ui_port_wifi_ap.h"

#include <stdio.h>
#include <string.h>

#include "akn_wifi_ap_port.h"
#include "portal_tick.h"

static bool s_open;
static bool s_tick_running;
static unsigned s_opens;
static unsigned s_closes;
static akn_err_t s_fail_open;
static uint16_t s_clients;
static uint64_t s_timestamp_ms = 5000u;
static portal_cfg_t s_cfg;
static akn_wifi_ap_capture_cb s_cb;
static void *s_ctx;

void ui_port_wifi_ap_reset(void)
{
    s_open = false;
    s_tick_running = false;
    s_opens = 0u;
    s_closes = 0u;
    s_fail_open = AKN_OK;
    s_clients = 0u;
    s_timestamp_ms = 5000u;
    memset(&s_cfg, 0, sizeof s_cfg);
    s_cb = NULL;
    s_ctx = NULL;
}

void ui_port_wifi_ap_fail_open(akn_err_t err)
{
    s_fail_open = err;
}

void ui_port_wifi_ap_set_clients(uint16_t clients)
{
    s_clients = clients;
}

void ui_port_wifi_ap_set_timestamp(uint64_t ms)
{
    s_timestamp_ms = ms;
}

unsigned ui_port_wifi_ap_opens(void)
{
    return s_opens;
}

unsigned ui_port_wifi_ap_closes(void)
{
    return s_closes;
}

bool ui_port_wifi_ap_is_open(void)
{
    return s_open;
}

bool ui_port_wifi_ap_tick_running(void)
{
    return s_tick_running;
}

const portal_cfg_t *ui_port_wifi_ap_last_cfg(void)
{
    return &s_cfg;
}

akn_err_t ui_port_wifi_ap_post(const char *client_ip, const char *body, size_t len)
{
    if (!s_open || s_cb == NULL) {
        return AKN_ERR_STATE;
    }
    portal_form_t form;
    akn_err_t err = portal_form_parse(body, len, &form);
    if (err != AKN_OK) {
        return err;
    }
    portal_capture_t cap;
    memset(&cap, 0, sizeof cap);
    cap.timestamp_ms = s_timestamp_ms;
    if (client_ip != NULL && strlen(client_ip) > 0u &&
        strlen(client_ip) < PORTAL_CLIENT_IP_MAX) {
        (void)snprintf(cap.client_ip, sizeof cap.client_ip, "%s", client_ip);
    } else {
        (void)snprintf(cap.client_ip, sizeof cap.client_ip, "0.0.0.0");
    }
    cap.form = form;
    s_cb(s_ctx, &cap);
    return AKN_OK;
}

akn_err_t akn_wifi_ap_open(const portal_cfg_t *cfg, akn_wifi_ap_capture_cb cb, void *ctx)
{
    if (portal_cfg_validate(cfg) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_open) {
        return AKN_ERR_STATE;
    }
    if (s_fail_open != AKN_OK) {
        return s_fail_open;
    }
    s_cfg = *cfg;
    s_cb = cb;
    s_ctx = ctx;
    s_clients = 0u;
    s_open = true;
    s_opens++;
    return AKN_OK;
}

void akn_wifi_ap_close(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
    s_cb = NULL;
    s_ctx = NULL;
}

akn_err_t akn_wifi_ap_client_count(uint16_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = 0u;
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    *out = s_clients;
    return AKN_OK;
}

akn_err_t akn_wifi_ap_client_list(uint8_t (*macs)[6], size_t cap, uint16_t *count)
{
    if (count == NULL || (cap > 0u && macs == NULL)) {
        return AKN_ERR_INVALID_ARG;
    }
    *count = 0u;
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    *count = s_clients;
    return AKN_OK;
}

void akn_wifi_ap_stats(akn_wifi_ap_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->open = s_open;
    out->http_running = s_open;
    out->dns_running = s_open;
}

akn_err_t portal_tick_start(void)
{
    s_tick_running = true;
    return AKN_OK;
}

void portal_tick_stop(void)
{
    s_tick_running = false;
}
