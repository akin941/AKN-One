/*
 * survey.h — Wi-Fi channel/RSSI survey and capture record (TASKS.md
 * AKN-1003, ADR-0027): aggregate dissected 802.11 frames into a per-channel
 * survey, and keep a bounded ring of capture summaries with a documented,
 * round-trippable log-line format. Pure; the transport feeds it later.
 *
 * Fixed storage, no allocation after init. A capture summary holds only
 * channel/type/RSSI/BSSID/sequence — never a frame body or any key/EAPOL
 * material (SECURITY_SCOPE §2). The log line goes to the user's own card.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "dot11_frame.h"
#include "sec_audit.h"
#include "akn_err.h"

#define WIFI_SURVEY_CHANNELS   14u /* 2.4 GHz channels 1..14 */
#define WIFI_SURVEY_MAX_BSSIDS 32u /* distinct BSSIDs tracked (bounded) */
#define WIFI_SURVEY_MAX_AP     32u /* AP table entries tracked (bounded) */
#define WIFI_AP_SSID_MAX       32u /* SSID copy bound (802.11 maximum) */
#define WIFI_AP_CLIENTS_MAX    4u  /* client MACs remembered per AP (AKN-0006) */
#define WIFI_CAPTURE_RING      64u /* capture summaries kept, oldest overwritten */
#define WIFI_CAPTURE_LINE      72u /* bytes a formatted log line needs incl. NUL */

/* Per-channel aggregate. rssi_* are valid only when frames > 0. */
typedef struct {
    uint32_t frames;
    int8_t rssi_min;
    int8_t rssi_max;
    int8_t rssi_last;
} wifi_chan_stat_t;

/* The only band this 2.4 GHz receive-only survey can observe. */
typedef enum {
    WIFI_BAND_24GHZ = 0,
} wifi_band_t;

/* The PHY advertised by a beacon's rates / HT capability element. */
typedef enum {
    WIFI_PHY_UNKNOWN = 0,
    WIFI_PHY_11B,
    WIFI_PHY_11G,
    WIFI_PHY_11N,
} wifi_phy_t;

/*
 * One access point as observed in the survey (AKN-0005, ADR-0056). The SSID
 * bytes are copied out of the frame (the dissector's view does not outlive the
 * receive buffer); the security audit is the latest beacon / probe response's
 * advertised configuration. Kept on screen and on the user's own storage, never
 * logged to the console (SECURITY_SCOPE §2).
 */
typedef struct {
    uint8_t bssid[6];
    uint8_t ssid[WIFI_AP_SSID_MAX];
    uint8_t ssid_len;   /* 0..32; 0 with hidden true for a hidden/empty SSID */
    bool hidden;        /* beacon/probe response advertised an empty SSID */
    uint8_t channel;    /* 1..14 */
    uint8_t band;       /* wifi_band_t */
    uint8_t phy;        /* wifi_phy_t */
    uint32_t frames;    /* frames folded into this AP */
    int8_t rssi_min;
    int8_t rssi_max;
    int8_t rssi_last;
    uint64_t first_seen_us;
    uint64_t last_seen_us;
    bool has_aps_fields; /* a beacon / probe response has filled SSID/PHY/sec */
    bool sec_valid;      /* sec holds a parsed beacon / probe-response audit */
    sec_audit_t sec;
    uint8_t clients[WIFI_AP_CLIENTS_MAX][6]; /* observed client MACs, bounded (AKN-0006) */
    uint8_t client_count;                    /* 0..WIFI_AP_CLIENTS_MAX */
} wifi_ap_t;

typedef struct {
    wifi_chan_stat_t chan[WIFI_SURVEY_CHANNELS]; /* index 0 == channel 1 */
    uint8_t cur_channel;                         /* radio's channel 1..14, 0 = unset */
    uint8_t bssids[WIFI_SURVEY_MAX_BSSIDS][6];   /* distinct BSSIDs, bounded */
    uint16_t bssid_count;                        /* distinct BSSIDs stored (<= max) */
    wifi_ap_t aps[WIFI_SURVEY_MAX_AP];           /* AP detail table, first seen first */
    uint16_t ap_count;                           /* AP entries stored (<= max) */
} wifi_survey_t;

/* A capture summary — the only thing the ring stores. No frame body. */
typedef struct {
    uint8_t channel;
    uint8_t type;    /* dot11 type (0..3) */
    uint8_t subtype; /* dot11 subtype (0..15) */
    int8_t rssi;
    uint8_t bssid[6]; /* addr3 if present, else zeros */
    uint16_t seq;
} wifi_capture_rec_t;

typedef struct {
    wifi_capture_rec_t rec[WIFI_CAPTURE_RING];
    uint32_t head;  /* next write slot */
    uint32_t count; /* total pushed (saturating view is head/count) */
} wifi_capture_t;

/* Zero a survey. cur_channel becomes 0 (unset). */
void survey_init(wifi_survey_t *s);

/* The radio hopped to `channel` (1..14); frames without a DS channel bucket here. */
void survey_set_channel(wifi_survey_t *s, uint8_t channel);

/*
 * Fold one dissected frame at `rssi` into the survey. The channel is the
 * frame's DS channel when it carries one, else the current channel. Updates the
 * channel's frame count and RSSI min/max/last, and records a distinct BSSID
 * (the frame's addr3) while the bounded table has room. For an AP already in
 * the table, a unicast client MAC observed in a management frame (addr1/addr2
 * paired with the BSSID in addr3) or in a ToDS/FromDS data frame is remembered
 * in the AP's bounded client list (AKN-0006). AKN_ERR_INVALID_ARG,
 * writing nothing, when the resolved channel is out of 1..14 (e.g. a frame with
 * no DS channel while cur_channel is unset). s and f must be non-NULL.
 */
akn_err_t survey_add(wifi_survey_t *s, const dot11_frame_t *f, int8_t rssi);

/*
 * As survey_add(), also recording the capture timestamp as the AP's first /
 * last seen (the service feeds the frame's monotonic microseconds here).
 * survey_add() is survey_add_at(..., 0).
 */
akn_err_t survey_add_at(wifi_survey_t *s, const dot11_frame_t *f, int8_t rssi,
                        uint64_t timestamp_us);

/* Number of AP table entries held (0..WIFI_SURVEY_MAX_AP). */
size_t survey_ap_count(const wifi_survey_t *s);

/* AP entry at oldest-first index, or NULL out of range / for NULL s. */
const wifi_ap_t *survey_ap_at(const wifi_survey_t *s, size_t index);

/* AP entry by BSSID, or NULL when not tracked. */
const wifi_ap_t *survey_find_ap(const wifi_survey_t *s, const uint8_t bssid[6]);

/* "11b", "11g", "11n" or "unknown" for the observed PHY. */
const char *wifi_phy_str(wifi_phy_t phy);

/* Zero a capture ring. */
void capture_init(wifi_capture_t *c);

/* Push one summary, overwriting the oldest when the ring is full. */
void capture_push(wifi_capture_t *c, const wifi_capture_rec_t *r);

/* How many summaries the ring currently holds (<= WIFI_CAPTURE_RING). */
uint32_t capture_len(const wifi_capture_t *c);

/* The newest held summary whose BSSID is `bssid` (AKN-1008's detail view), or
 * NULL when the ring holds none. c and bssid must be non-NULL. */
const wifi_capture_rec_t *capture_latest(const wifi_capture_t *c, const uint8_t bssid[6]);

/*
 * Format a summary as the documented log line
 *   "ch=<n> t=<type>/<subtype> rssi=<dbm> bssid=<aa:bb:cc:dd:ee:ff> seq=<n>"
 * into out[0..n), NUL-terminated. AKN_OK, or AKN_ERR_INVALID_ARG for a NULL
 * argument or a buffer smaller than WIFI_CAPTURE_LINE. The line never contains a
 * frame body.
 */
akn_err_t capture_format(const wifi_capture_rec_t *r, char *out, size_t n);
