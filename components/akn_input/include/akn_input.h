/*
 * akn_input.h — key identities and key actions (ARCHITECTURE.md §6.6).
 *
 * Host-includable (no ESP-IDF types). The debounce/repeat state machine that
 * produces these actions is input_core.h (AKN-0011); the service that
 * samples the GPIOs and publishes AKN_EVT_KEY is akn_input_start()
 * below (input_service.c, AKN-0012, target-only).
 */
#pragma once

#include "akn_board.h"

/* Index order matches akn_board_pins_t.key[] (UP DOWN LEFT RIGHT OK BACK)
 * and bit order in the raw bitmap input_core_update() takes. */
typedef enum {
    AKN_KEY_UP,
    AKN_KEY_DOWN,
    AKN_KEY_LEFT,
    AKN_KEY_RIGHT,
    AKN_KEY_OK,
    AKN_KEY_BACK,
} akn_key_t;

/* NOTE: the number of keys is the board's AKN_KEY_COUNT (akn_board.h),
 * not a trailing enum member, so the two can never drift apart. */
_Static_assert(AKN_KEY_COUNT == AKN_KEY_BACK + 1, "akn_key_t must cover every board key");

typedef enum {
    AKN_KEY_PRESS,   /* debounced press */
    AKN_KEY_RELEASE, /* debounced release */
    AKN_KEY_REPEAT,  /* held: after 400 ms, then every 120 ms — UP/DOWN/LEFT/RIGHT only */
    AKN_KEY_LONG,    /* held 500 ms: emitted once per press */
    AKN_KEY_SHORT,   /* released before LONG was emitted */
    AKN_KEY_CHORD,   /* OK and BACK held together (key = OK): reserved, AKN-0106 */
} akn_key_action_t;

/*
 * Starts the input service: a CONFIG_AKN_INPUT_POLL_MS (5 ms) periodic
 * esp_timer, in the esp_timer task, that reads the six key GPIOs through
 * akn_hal (active-low, pull-ups from akn_board_init()), runs the core
 * and publishes one AKN_EVT_KEY per action, logging `key: <NAME>
 * <action>` at DEBUG. A full bus drops its oldest event (stats.dropped);
 * the callback never retries. Needs akn_board_init() and
 * akn_event_init() first. AKN_ERR_STATE if already started; an
 * esp_timer failure is translated with akn_err_from_esp().
 */
akn_err_t akn_input_start(void);

/*
 * Changes the key-repeat delay and interval at run time (AKN-0204), from
 * any task: validated at once (AKN_ERR_INVALID_ARG, as input_core_init()
 * would reject it), applied by the sampler before its next sample — keys
 * keep their state. AKN_ERR_STATE before akn_input_start().
 */
akn_err_t akn_input_set_timing(uint16_t repeat_delay_ms, uint16_t repeat_interval_ms);
