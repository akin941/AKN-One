/*
 * app_webui.c — Web: UI (TASKS.md AKN-0037, ADR-0085). Launcher warning
 * ("authorised lab only"; Web UI owns the Wi-Fi radio while open), then the
 * running screen shows the AP SSID, the 8-character WPA2-PSK/web password in
 * large text (never masked on screen and never logged), the address
 * http://192.168.4.1, connected clients and the last HTTP request status/age
 * with "BACK stops". The port opens the WPA2-PSK softAP + HTTP server lazily
 * on OK (stopping the survey listener first, single radio) and closes
 * everything on BACK or app exit. When the radio cannot start (emulator/no
 * radio), a safe "Web UI unavailable" screen explains and BACK exits.
 */
#include <stdio.h>
#include <string.h>

#include "akn_app.h"
#include "akn_buzzer.h"
#include "akn_event.h"
#include "akn_hal.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "akn_wifi.h"
#include "akn_webui_port.h"
#include "gfx_font.h"
#include "webui_tick.h"

typedef enum {
    MODE_WARNING = 0,
    MODE_RUNNING,
    MODE_UNAVAILABLE,
} app_mode_t;

static akn_screen_t s_screen;
static app_mode_t s_mode;
static bool s_running;
static akn_webui_stats_t s_stats;

static void invalidate_all(void)
{
    akn_ui_invalidate(&s_screen, akn_ui_content_rect());
}

static void refresh_stats(void)
{
    akn_webui_stats(&s_stats);
}

static void stop_server(const char *reason)
{
    if (!s_running) {
        return;
    }
    webui_tick_stop();
    akn_webui_close();
    s_running = false;
    s_mode = MODE_WARNING;
    refresh_stats();
    AKN_LOGI("webui", "stopped reason=%s", reason);
    invalidate_all();
}

static void start_server(void)
{
    akn_wifi_stop(); /* single radio: any survey listener yields to the AP */
    akn_err_t err = akn_webui_open();
    if (err != AKN_OK) {
        AKN_LOGW("webui", "open failed: %s", akn_err_str(err));
        s_mode = MODE_UNAVAILABLE;
        invalidate_all();
        return;
    }
    err = webui_tick_start();
    if (err != AKN_OK) {
        akn_webui_close();
        AKN_LOGW("webui", "tick failed: %s", akn_err_str(err));
        s_mode = MODE_UNAVAILABLE;
        invalidate_all();
        return;
    }
    s_running = true;
    s_mode = MODE_RUNNING;
    refresh_stats();
    AKN_LOGI("webui", "started ssid=%s", AKN_WEBUI_SSID);
    invalidate_all();
}

/* ---- rendering --------------------------------------------------------------------------- */

static void draw_line(gfx_surface_t *s, int16_t y, const char *text, uint16_t fg)
{
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y, text, fg, AKN_THEME_BG, true);
}

static void warning_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    draw_line(s, 20, "WEB UI", AKN_THEME_ACCENT);
    draw_line(s, 32, "authorised lab only", AKN_THEME_FG);
    draw_line(s, 44, "Web UI owns the Wi-Fi radio", AKN_THEME_FG);
    draw_line(s, 56, "while open; other Wi-Fi off", AKN_THEME_FG);
    draw_line(s, 68, "local network only", AKN_THEME_FG);
    draw_line(s, 88, "OK: start", AKN_THEME_ACCENT);
    draw_line(s, 100, "BACK: exit", AKN_THEME_FG);
}

static void running_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    char line[64];
    draw_line(s, 20, "AP up: " AKN_WEBUI_SSID, AKN_THEME_ACCENT);
    draw_line(s, 32, "password", AKN_THEME_ACCENT);
    (void)gfx_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X, 44,
                   s_stats.password[0] != '\0' ? s_stats.password : "--------", AKN_THEME_FG,
                   AKN_THEME_BG, true);
    draw_line(s, 66, "http://" AKN_WEBUI_IP, AKN_THEME_FG);
    (void)snprintf(line, sizeof line, "clients %u", (unsigned)s_stats.station_count);
    draw_line(s, 80, line, AKN_THEME_FG);
    if (s_stats.has_request) {
        (void)snprintf(line, sizeof line, "last %u %lus", (unsigned)s_stats.last_status,
                       (unsigned long)s_stats.last_request_age_s);
    } else {
        (void)snprintf(line, sizeof line, "last none");
    }
    draw_line(s, 94, line, AKN_THEME_FG);
    draw_line(s, 108, "BACK stops", AKN_THEME_FG);
    draw_line(s, 216, "single radio: AP only", AKN_THEME_FG);
    draw_line(s, 228, "local network only", AKN_THEME_FG);
}

static void unavailable_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    draw_line(s, 20, "Web UI unavailable", AKN_THEME_ACCENT);
    draw_line(s, 32, "Wi-Fi radio not available", AKN_THEME_FG);
    draw_line(s, 44, "emulator/no radio: safe", AKN_THEME_FG);
    draw_line(s, 56, "BACK exits", AKN_THEME_FG);
}

static void app_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    switch (s_mode) {
        case MODE_WARNING:
            warning_render(s);
            break;
        case MODE_RUNNING:
            running_render(s);
            break;
        case MODE_UNAVAILABLE:
            unavailable_render(s);
            break;
    }
}

/* ---- events / lifecycle ------------------------------------------------------------------ */

static bool app_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type == AKN_EVT_TICK) {
        if (s_mode == MODE_RUNNING) {
            refresh_stats();
            invalidate_all();
            return true;
        }
        return false;
    }
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    const akn_key_t key = (akn_key_t)e->key.key;
    if (s_mode == MODE_RUNNING) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            stop_server("user");
        }
        return true; /* every key belongs to the running server */
    }
    if (s_mode == MODE_UNAVAILABLE) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            return false; /* exit the app (on_stop closes everything) */
        }
        return true;
    }
    /* MODE_WARNING */
    if (e->key.action != AKN_KEY_SHORT) {
        return true;
    }
    if (key == AKN_KEY_OK) {
        start_server();
        return true;
    }
    if (key == AKN_KEY_BACK) {
        return false; /* exit the app */
    }
    return true;
}

static akn_err_t app_on_start(void **state)
{
    (void)state;
    memset(&s_stats, 0, sizeof s_stats);
    s_screen = (akn_screen_t){
        .name = "Web: UI",
        .on_event = app_event,
        .on_render = app_render,
        .state = NULL,
    };
    s_mode = MODE_WARNING;
    s_running = false;
    AKN_LOGI("webui", "open");
    return AKN_OK;
}

static void app_on_stop(void *state)
{
    (void)state;
    webui_tick_stop();
    akn_webui_close();
    s_running = false;
    AKN_LOGI("webui", "closed");
}

static akn_screen_t *app_screen(void *state)
{
    (void)state;
    return &s_screen;
}

const akn_app_t app_webui = {
    .id = "webui",
    .title = "Web: UI",
    .category = "Network",
    .on_start = app_on_start,
    .on_stop = app_on_stop,
    .screen = app_screen,
    .caps_required = 0, /* the S3's own softAP; needs no module */
};
