/*
 * settings_apply.h — the composition root applies settings to the services
 * that own them (TASKS.md AKN-0204): L3 services may not call each other,
 * so akn_settings only publishes AKN_SYS_SETTING and main does the rest.
 */
#pragma once

#include "akn_err.h"

/* Applies every setting once (boot) and subscribes to later changes.
 * Call after the display, buzzer and input services have started. */
akn_err_t settings_apply_init(void);
