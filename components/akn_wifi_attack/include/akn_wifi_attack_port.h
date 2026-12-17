/*
 * akn_wifi_attack_port.h — radio-side API for akn_wifi_attack (AKN-0001;
 * AKN-0006, ADR-0057). Target-only: declares the esp_wifi-backed transmit,
 * channel, monitor-mode and lifecycle control that port/wifi_attack_port.c
 * implements. The pure byte builder (dot11_mgmt_build) and the pure
 * deauth/disassoc controller (deauth_ctrl) live in akn_wifi_attack.h and
 * deauth_ctrl.h; this header exposes how to put a built frame on the radio.
 * Not host-tested — it only ever runs where esp_wifi exists.
 *
 * All radio calls stay in port/wifi_attack_port.c (ADR-0049, checked by
 * scripts/check_radio_policy.py): the app opens the radio lazily for one
 * confirmed attack on one channel, sends frames, and always closes it on
 * stop or app exit, returning the radio to a safe (stopped, non-promiscuous,
 * unassociated) state.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define AKN_WIFI_ATTACK_CHANNEL_MIN 1u
#define AKN_WIFI_ATTACK_CHANNEL_MAX 14u

/* Port counters and state since the last successful open(). tx_ok counts
 * frames accepted by esp_wifi_80211_tx; tx_err counts failed calls. */
typedef struct {
    bool open;         /* the radio is initialised, started and tuned */
    bool monitor;      /* promiscuous receive is enabled */
    uint8_t channel;   /* 1..14 while open, 0 otherwise */
    uint32_t tx_ok;    /* frames transmitted since open() */
    uint32_t tx_err;   /* failed transmit calls since open() */
} akn_wifi_attack_port_stats_t;

/*
 * Open the radio lazily on `channel` (1..14): default event loop (tolerating
 * one already created), esp_wifi_init with RAM storage, WIFI_MODE_STA as an
 * unassociated station interface (no connection, never calls esp_wifi_connect,
 * writes no station config; esp_wifi_80211_tx requires STA/AP/APSTA mode,
 * ADR-0069), start, promiscuous off, tune channel.
 * Idempotent when already open: retunes like akn_wifi_attack_set_channel().
 * AKN_ERR_INVALID_ARG for a channel outside 1..14; AKN_ERR_IO when the radio
 * does not come up (the radio is left deinitialised).
 */
akn_err_t akn_wifi_attack_open(uint8_t channel);

/* Leave promiscuous, stop and deinitialise the radio. Safe whether or not
 * open; brings the radio to a safe state and clears the monitor flag. */
void akn_wifi_attack_close(void);

/* Retune an open radio to `channel` (1..14). AKN_ERR_INVALID_ARG for a bad
 * channel, AKN_ERR_STATE while closed, AKN_ERR_IO on a radio failure. */
akn_err_t akn_wifi_attack_set_channel(uint8_t channel);

/* Send one built management frame on the station interface. len is a byte
 * count: esp_wifi_80211_tx transmits exactly these bytes, no length field.
 * AKN_ERR_STATE while closed; AKN_ERR_INVALID_ARG for NULL or a length
 * outside 1..DOT11_FRAME_MAX; AKN_ERR_IO on transmit failure. Counters are
 * updated either way. */
akn_err_t akn_wifi_attack_tx(const uint8_t *frame, size_t len);

/* Enable (!=0) or disable (0) promiscuous receive on the open radio. Entering
 * while closed is AKN_ERR_STATE; disabling while closed is AKN_OK and
 * idempotent, so an enable/disable pair is always symmetric. */
akn_err_t akn_wifi_attack_monitor(int enable);

/* Leave monitor mode and bring the radio down; identical to
 * akn_wifi_attack_close() and safe whether or not open (AKN-0001 API kept). */
void akn_wifi_attack_monitor_exit(void);

/* Full-frame capture from the open promiscuous monitor (AKN-0009, ADR-0060):
 * while monitor mode is enabled the radio callback copies received frames
 * (up to 2346 octets, with timestamp/wire_len/RSSI/channel/truncation) into a
 * bounded queue. akn_wifi_attack_rx_poll() takes the oldest frame without
 * blocking. Returns false when no frame is queued, when not monitoring, or
 * for NULL out. */
#define AKN_WIFI_ATTACK_RX_FRAME_MAX 2346u
#define AKN_WIFI_ATTACK_RX_QUEUE_LEN 4u

typedef struct {
    uint64_t timestamp_us; /* monotonic esp_timer microseconds */
    uint16_t len;          /* captured octets in data (1..MAX) */
    uint16_t wire_len;     /* on-air frame length incl. FCS */
    int8_t rssi;           /* dBm */
    uint8_t channel;       /* 1..14 */
    bool truncated;        /* capture incomplete (wire_len > len) */
    uint8_t data[AKN_WIFI_ATTACK_RX_FRAME_MAX];
} akn_wifi_attack_rx_frame_t;

bool akn_wifi_attack_rx_poll(akn_wifi_attack_rx_frame_t *out);

/* Copy a consistent snapshot of the port state and counters; out must be
 * non-NULL (NULL is ignored). */
void akn_wifi_attack_port_stats(akn_wifi_attack_port_stats_t *out);
