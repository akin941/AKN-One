/*
 * ui_port_misc.c — host UI test port: akn_buzzer.h recorder, key-event
 * helpers and the record reset.
 */
#include "akn_buzzer.h"
#include "akn_event.h"
#include "akn_hal.h"
#include "ui_port.h"

void ui_port_display_reset(void);
void ui_port_log_clear(void);

static int s_clicks;
static int s_rejects;
static int s_plays;
static int s_stops;

akn_err_t akn_buzzer_init(void)
{
    return AKN_OK;
}

akn_err_t akn_buzzer_tone(uint16_t hz, uint16_t ms)
{
    (void)hz;
    (void)ms;
    return AKN_OK;
}

akn_err_t akn_buzzer_play(const akn_buzzer_note_t *notes, size_t count)
{
    (void)notes;
    (void)count;
    s_plays++;
    return AKN_OK;
}

void akn_buzzer_stop(void)
{
    s_stops++;
}

void akn_buzzer_click(void)
{
    s_clicks++;
}

void akn_buzzer_reject(void)
{
    s_rejects++;
}

int ui_port_buzzer_clicks(void)
{
    return s_clicks;
}

int ui_port_buzzer_rejects(void)
{
    return s_rejects;
}

int ui_port_buzzer_plays(void)
{
    return s_plays;
}

int ui_port_buzzer_stops(void)
{
    return s_stops;
}

void ui_port_reset_records(void)
{
    ui_port_display_reset();
    ui_port_log_clear();
    s_clicks = 0;
    s_rejects = 0;
    s_plays = 0;
    s_stops = 0;
}

void ui_port_key(akn_key_t key, akn_key_action_t action)
{
    akn_event_t e = {.type = AKN_EVT_KEY, .ts_us = akn_hal_now_us()};
    e.key.key = (uint8_t)key;
    e.key.action = (uint8_t)action;
    (void)akn_event_publish(&e);
}

void ui_port_short(akn_key_t key)
{
    ui_port_key(key, AKN_KEY_PRESS);
    ui_port_key(key, AKN_KEY_RELEASE);
    ui_port_key(key, AKN_KEY_SHORT);
}
