/*
 * pmkid_store.h — storage export for the Wi-Fi PMKID / 4-way handshake
 * capture app (TASKS.md AKN-0009, ADR-0060). One capture job is written as
 * two files in captures/:
 *   <ssid>_<bssid4>_pmkid_NNNN.22000   (or _hs_ for a handshake)
 *   <ssid>_<bssid4>_pmkid_NNNN.pcap    (or _hs_)
 * The .22000 line comes from the pure wpa22000 writer, the .pcap from the
 * existing pcap_writer core (LINKTYPE_IEEE802_11, truthful lengths). Both
 * files are read back and validated before the job counts as saved. Console
 * logs carry only the capture type and error label, never the SSID, MACs or
 * key material.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "capture_core.h"
#include "eapol_core.h"

#define PMKID_STORE_NAME_MAX   32u /* storage file name limit (akn_storage.h) */
#define PMKID_STORE_FILE_MAX   32u
#define PMKID_STORE_PCAP_FRAMES 4u

/* One export job: the capture fields plus the raw 802.11 frames for the PCAP. */
typedef struct {
    bool handshake;
    uint8_t ssid[32];
    uint8_t ssid_len;
    uint8_t bssid[6];
    uint8_t sta[6];
    uint8_t pmkid_or_mic[16]; /* PMKID for a PMKID capture, MIC for a handshake */
    uint8_t anonce[EAPOL_NONCE_LEN];
    uint8_t message_pair;
    uint8_t eapol[EAPOL_MAX_LEN];
    uint16_t eapol_len;
    wifi_capture_frame_t frames[PMKID_STORE_PCAP_FRAMES];
    uint8_t frame_count;
} pmkid_export_job_t;

typedef struct {
    uint32_t submitted;
    uint32_t saved;
    uint32_t failed;
    akn_err_t last_err;
    bool last_handshake;
    char last_name[PMKID_STORE_FILE_MAX + 1u]; /* the .22000 name of the last save */
    char last_pcap[PMKID_STORE_FILE_MAX + 1u];
} pmkid_store_stats_t;

/* Scan a captures/ file name for the highest ..._pmkid_NNNN or ..._hs_NNNN
 * index (.22000 or .pcap suffix). Other names are ignored. */
void pmkid_store_name_scan(const char *name, uint32_t *highest);

/* Build "<ssid up to 8 safe chars>_<4 hex bssid>_<pmkid|hs>_NNNN.<22000|pcap>".
 * index is 1..9999; AKN_ERR_NO_SPACE beyond 9999, AKN_ERR_INVALID_ARG for bad
 * arguments or a short buffer. */
akn_err_t pmkid_store_build_name(const uint8_t *ssid, uint8_t ssid_len, const uint8_t bssid[6],
                                 bool handshake, uint32_t index, bool pcap, char *out,
                                 size_t cap);

/* Clear counters, last name and last error (call when no worker runs). */
void pmkid_store_reset(void);

/* Copy one job into the single pending slot and count it as submitted.
 * AKN_ERR_BUSY while a worker is active, AKN_ERR_INVALID_ARG for NULL. */
akn_err_t pmkid_store_submit(const pmkid_export_job_t *job);

bool pmkid_store_worker_active(void);

void pmkid_store_stats(pmkid_store_stats_t *out);

/* Worker entry point (akn_app_worker_start): writes, reads back and validates
 * captures/<name>.22000 and captures/<name>.pcap. */
void pmkid_store_worker(void *ctx);
