/*
 * wifiapp.h — the Wi-Fi/BLE app's private interface between its screens (app_wifi.c)
 * and its card I/O (wifi_files.c). TASKS.md STARK-1007/1008.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "stark_err.h"
#include "stark_event.h"

#define WIFIAPP_NOTE_SAVED 300 /* STARK_APP_REQ_NOTIFY arg: the save worker is done */

typedef struct {
    stark_err_t err; /* STARK_OK: written, read back and matching */
    bool mismatch;   /* written, but the read-back differs */
    char name[16];   /* logs/<name> */
    size_t bytes;    /* bytes written */
    uint32_t hash;   /* FNV-1a of what was written */
} wifiapp_saved_t;

/* Whether a save worker is running (UI task only). */
bool wifiapp_save_busy(void);

/* Snapshot the survey, the capture ring and the device list now and start the save
 * worker. STARK_OK when started; STARK_ERR_BUSY while a save runs; the worker's
 * error otherwise. UI task only. */
stark_err_t wifiapp_save_start(void);

/* True when e is the save worker's completion; *out is then its result and the
 * app is no longer busy. UI task only. */
bool wifiapp_save_event(const stark_event_t *e, wifiapp_saved_t *out);

/* Forget any save state (on_start / on_stop). */
void wifiapp_save_reset(void);
