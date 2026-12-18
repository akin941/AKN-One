/*
 * ui_port_webui.c — host UI test port for the Web: UI app (ui_port_webui.h).
 * Implements akn_webui_port.h, webui_tick.h and the akn_wifi_stop() stub the
 * app calls before opening (single radio).
 */
#include "ui_port_webui.h"

#include <stdio.h>
#include <string.h>

#include "akn_wifi.h"
#include "akn_webui_port.h"
#include "webui_tick.h"

static bool s_open;
static bool s_tick;
static unsigned s_opens;
static unsigned s_closes;
static unsigned s_wifi_stops;
static akn_err_t s_fail_open;
static uint16_t s_station_count;
static uint16_t s_last_status;
static uint32_t s_last_age_s;
static bool s_has_request;
static char s_ssid[sizeof(AKN_WEBUI_SSID)];
static char s_password[AKN_WEBUI_PASSWORD_LEN + 1u];

void ui_port_webui_reset(void)
{
    s_open = false;
    s_tick = false;
    s_opens = 0u;
    s_closes = 0u;
    s_wifi_stops = 0u;
    s_fail_open = AKN_OK;
    s_station_count = 0u;
    s_last_status = 0u;
    s_last_age_s = 0u;
    s_has_request = false;
    (void)snprintf(s_ssid, sizeof s_ssid, "%s", AKN_WEBUI_SSID);
    (void)snprintf(s_password, sizeof s_password, "LAB23456");
}

void ui_port_webui_fail_open(akn_err_t err)
{
    s_fail_open = err;
}

void ui_port_webui_set_station_count(uint16_t count)
{
    s_station_count = count;
}

void ui_port_webui_set_request(uint16_t status, uint32_t age_s)
{
    s_has_request = true;
    s_last_status = status;
    s_last_age_s = age_s;
}

void ui_port_webui_set_credentials(const char *ssid, const char *password)
{
    if (ssid != NULL) {
        (void)snprintf(s_ssid, sizeof s_ssid, "%s", ssid);
    }
    if (password != NULL) {
        (void)snprintf(s_password, sizeof s_password, "%s", password);
    }
}

unsigned ui_port_webui_opens(void)
{
    return s_opens;
}

unsigned ui_port_webui_closes(void)
{
    return s_closes;
}

bool ui_port_webui_is_open(void)
{
    return s_open;
}

bool ui_port_webui_tick_running(void)
{
    return s_tick;
}

unsigned ui_port_webui_wifi_stops(void)
{
    return s_wifi_stops;
}

akn_err_t akn_webui_open(void)
{
    if (s_open) {
        return AKN_ERR_STATE;
    }
    if (s_fail_open != AKN_OK) {
        return s_fail_open;
    }
    s_open = true;
    s_opens++;
    return AKN_OK;
}

void akn_webui_close(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
}

void akn_webui_stats(akn_webui_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->open = s_open;
    out->http_running = s_open;
    out->has_request = s_has_request;
    out->station_count = s_station_count;
    out->requests = s_has_request ? 1u : 0u;
    out->rejects = 0u;
    out->last_status = s_last_status;
    out->last_request_age_s = s_has_request ? s_last_age_s : 0u;
    (void)snprintf(out->ssid, sizeof out->ssid, "%s", s_ssid);
    (void)snprintf(out->password, sizeof out->password, "%s", s_password);
}

akn_err_t webui_tick_start(void)
{
    s_tick = true;
    return AKN_OK;
}

void webui_tick_stop(void)
{
    s_tick = false;
}

void akn_wifi_stop(void)
{
    s_wifi_stops++;
}
