/*
 * portal_ctrl.h — pure evil-twin / captive-portal controller state machine
 * (TASKS.md AKN-0008, ADR-0059). No ESP-IDF header, no clock and no radio:
 * timestamps come from the caller (the app reads akn_hal_now_us(); host tests
 * feed a fake clock) and the AP/HTTP/DNS port is driven by the app.
 *
 * State machine:
 *   IDLE --confirm(cfg)--> IDLE(configured) --start(now)--> AP_STARTING
 *   AP_STARTING --ap_up(now)--> AP_UP
 *   AP_STARTING/AP_UP --stop(now, reason)--> STOPPED (USER or ERROR)
 *   IDLE/STOPPED --confirm(cfg)--> IDLE(configured, counters reset)
 *
 * The configuration is validated once by portal_cfg_validate():
 *  - SSID 1..32 arbitrary octets (no NUL requirement);
 *  - channel 1..14;
 *  - open security ignores the password, WPA2-PSK needs a NUL-terminated
 *    printable ASCII passphrase of 8..63 characters;
 *  - template id is a known built-in template.
 * Client and capture counters only advance while AP_UP; elapsed_ms is derived
 * from the external clock and saturates at UINT32_MAX.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "portal_core.h"

#define PORTAL_AP_SSID_MAX     32u
#define PORTAL_AP_PASS_MIN     8u
#define PORTAL_AP_PASS_MAX     63u
#define PORTAL_AP_PASSWORD_MAX 64u /* storage incl. NUL */
#define PORTAL_CHANNEL_MIN     1u
#define PORTAL_CHANNEL_MAX     14u

typedef enum {
    PORTAL_SEC_OPEN = 0,
    PORTAL_SEC_WPA2_PSK = 1,
} portal_security_t;

typedef struct {
    uint8_t ssid[PORTAL_AP_SSID_MAX];
    uint8_t ssid_len; /* 1..32 */
    uint8_t channel;  /* 1..14 */
    portal_security_t security;
    char password[PORTAL_AP_PASSWORD_MAX]; /* used only for WPA2-PSK */
    uint8_t template_id; /* portal_template_t */
} portal_cfg_t;

typedef enum {
    PORTAL_STATE_IDLE = 0,
    PORTAL_STATE_AP_STARTING,
    PORTAL_STATE_AP_UP,
    PORTAL_STATE_STOPPED,
} portal_state_t;

typedef enum {
    PORTAL_STOP_NONE = 0,
    PORTAL_STOP_USER,
    PORTAL_STOP_ERROR,
} portal_stop_reason_t;

typedef struct {
    portal_state_t state;
    portal_stop_reason_t stop_reason;
    portal_cfg_t cfg;
    bool configured;
    uint64_t started_us;
    uint64_t last_tick_us;
    uint32_t elapsed_ms;
    uint16_t client_count;
    uint32_t captures;
} portal_ctrl_t;

/* AKN_OK when cfg is valid, AKN_ERR_INVALID_ARG otherwise. */
akn_err_t portal_cfg_validate(const portal_cfg_t *cfg);

/* Zero into IDLE with no configuration. */
void portal_ctrl_init(portal_ctrl_t *c);

/*
 * Validate cfg and arm a session: IDLE or STOPPED -> IDLE(configured) with
 * counters and stop reason reset. AKN_ERR_INVALID_ARG on bad cfg/NULL,
 * AKN_ERR_STATE while AP_STARTING or AP_UP.
 */
akn_err_t portal_ctrl_confirm(portal_ctrl_t *c, const portal_cfg_t *cfg);

/* IDLE(configured) -> AP_STARTING at now_us; counters zeroed, run start
 * recorded. AKN_ERR_STATE unless armed in IDLE with a valid configuration. */
akn_err_t portal_ctrl_start(portal_ctrl_t *c, uint64_t now_us);

/* AP_STARTING -> AP_UP at now_us (AP, HTTP and DNS are all up).
 * AKN_ERR_STATE unless AP_STARTING; AKN_ERR_INVALID_ARG for NULL or a
 * timestamp before started_us. */
akn_err_t portal_ctrl_ap_up(portal_ctrl_t *c, uint64_t now_us);

/* While AP_UP: refresh elapsed_ms and client_count at now_us. In any other
 * state client_count is reported as 0 and elapsed_ms is left unchanged;
 * returns AKN_OK (AKN_ERR_INVALID_ARG for NULL or now before started_us). */
akn_err_t portal_ctrl_update(portal_ctrl_t *c, uint64_t now_us, uint16_t clients);

/* Record one captured portal submission; only while AP_UP and until the
 * counter saturates at UINT32_MAX. Returns true when counted. */
bool portal_ctrl_add_capture(portal_ctrl_t *c);

/*
 * Stop at now_us: AP_STARTING or AP_UP -> STOPPED with elapsed_ms updated and
 * client_count cleared; PORTAL_STOP_NONE is treated as PORTAL_STOP_USER.
 * Returns true when the state changed, false otherwise (IDLE/STOPPED).
 */
bool portal_ctrl_stop(portal_ctrl_t *c, uint64_t now_us, portal_stop_reason_t reason);

/* portal_ctrl_stop(..., PORTAL_STOP_USER). */
bool portal_ctrl_stop_user(portal_ctrl_t *c, uint64_t now_us);

/* Back to IDLE with configuration and counters cleared. */
void portal_ctrl_reset(portal_ctrl_t *c);

/* Static labels, never NULL: "idle"/"starting"/"up"/"stopped",
 * "none"/"user"/"error", "open"/"wpa2". */
const char *portal_state_str(portal_state_t state);
const char *portal_stop_reason_str(portal_stop_reason_t reason);
const char *portal_security_str(portal_security_t security);
