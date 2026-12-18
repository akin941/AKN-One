/*
 * node_cmd.h — command handler for the ESP-NOW helper node (AKN-0029,
 * ADR-0076). Decodes protocol frames (node_proto) and executes PING/STATUS/
 * SCAN/DEAUTH/BEACON requests through the radio/ESP-NOW ports; bounded
 * durations and intervals, channel restored after each operation, no
 * transmission before a command.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* node_id 0 in a request targets any node; replies carry our node_id. */
void node_cmd_init(uint8_t node_id);

/* Handle one received ESP-NOW frame at now_us (from esp_timer_get_time()). */
void node_cmd_handle_frame(const uint8_t *data, size_t len, uint64_t now_us);

/* Advance the bounded deauth/beacon timers; call from the main loop. */
void node_cmd_tick(uint64_t now_us);

/* True while a deauth or beacon run is active. */
bool node_cmd_busy(void);
