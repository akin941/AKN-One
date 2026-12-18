/*
 * node_pmkid.c — passive PMKID / 4-way handshake capture on the helper node
 * (AKN-0032, ADR-0079). Uses the existing pure eapol_core/wpa22000 cores to
 * turn received 802.11 data frames into hashcat 22000 lines and relays each
 * new finding as PMKID_RESULT fragments over ESP-NOW. Passive: no deauth or
 * other 802.11 TX. Bounded storage (<= 16 findings, <= 16 SSID entries).
 */
#include "node_pmkid.h"

#include <string.h>

#include "eapol_core.h"
#include "node_espnow.h"
#include "node_radio.h"
#include "wpa22000.h"

#define PMKID_HS_SLOTS      4u
#define PMKID_SSID_SLOTS    16u
#define PMKID_MAX_RX_POLLS  64u

typedef struct {
    bool used;
    uint8_t bssid[6];
    uint8_t len;
    uint8_t ssid[NODE_PROTO_SSID_MAX];
} pmkid_ssid_t;

typedef struct {
    uint8_t kind;
    uint8_t bssid[6];
    uint8_t sta[6];
    uint8_t ssid_len;
    uint8_t ssid[NODE_PROTO_SSID_MAX];
    uint8_t tag[16]; /* PMKID or MIC used for dedupe */
    uint16_t line_len;
    char line[NODE_PROTO_PMKID_LINE_MAX];
} pmkid_finding_t;

typedef struct {
    bool used;
    uint8_t ap[6];
    uint8_t sta[6];
    eapol_handshake_t hs;
} pmkid_hs_slot_t;

static bool s_active;
static bool s_capture_started;
static uint8_t s_prev_channel;
static uint8_t s_target_channel;
static uint16_t s_start_seq;
static uint8_t s_node_id;
static uint8_t s_duration_s;
static uint64_t s_deadline_us;

static uint32_t s_rx_frames;
static uint32_t s_eapol_frames;
static uint32_t s_tx_err;
static uint8_t s_pmkid_count;
static uint8_t s_hs_count;
static size_t s_hs_next;

static pmkid_finding_t s_findings[NODE_PROTO_PMKID_MAX_FINDINGS];
static size_t s_finding_count;
static pmkid_ssid_t s_ssids[PMKID_SSID_SLOTS];
static pmkid_hs_slot_t s_hs[PMKID_HS_SLOTS];

static void clear_capture(void)
{
    s_rx_frames = 0u;
    s_eapol_frames = 0u;
    s_tx_err = 0u;
    s_pmkid_count = 0u;
    s_hs_count = 0u;
    s_hs_next = 0u;
    s_finding_count = 0u;
    memset(s_findings, 0, sizeof(s_findings));
    memset(s_ssids, 0, sizeof(s_ssids));
    memset(s_hs, 0, sizeof(s_hs));
}

static bool ssid_lookup(const uint8_t bssid[6], uint8_t *ssid, uint8_t *ssid_len)
{
    *ssid_len = 0u;
    for (size_t i = 0u; i < PMKID_SSID_SLOTS; i++) {
        if (s_ssids[i].used && memcmp(s_ssids[i].bssid, bssid, 6u) == 0) {
            if (s_ssids[i].len > 0u) {
                memcpy(ssid, s_ssids[i].ssid, s_ssids[i].len);
                *ssid_len = s_ssids[i].len;
            }
            return true;
        }
    }
    return false;
}

static void ssid_learn(const uint8_t bssid[6], const uint8_t *ssid, uint8_t ssid_len)
{
    if (ssid_len == 0u || ssid_len > NODE_PROTO_SSID_MAX) {
        return;
    }
    pmkid_ssid_t *slot = NULL;
    for (size_t i = 0u; i < PMKID_SSID_SLOTS; i++) {
        if (s_ssids[i].used && memcmp(s_ssids[i].bssid, bssid, 6u) == 0) {
            slot = &s_ssids[i];
            break;
        }
    }
    if (slot == NULL) {
        for (size_t i = 0u; i < PMKID_SSID_SLOTS; i++) {
            if (!s_ssids[i].used) {
                slot = &s_ssids[i];
                slot->used = true;
                memcpy(slot->bssid, bssid, 6u);
                break;
            }
        }
    }
    if (slot == NULL) {
        return;
    }
    memcpy(slot->ssid, ssid, ssid_len);
    slot->len = ssid_len;
}

/* Beacon / probe-response SSID learning from a management frame. */
static void learn_from_mgmt(const uint8_t *frame, size_t len)
{
    if (len < 36u) {
        return;
    }
    uint16_t fc = (uint16_t)((uint16_t)frame[0] | ((uint16_t)frame[1] << 8));
    uint8_t version = (uint8_t)(fc & 0x3u);
    uint8_t type = (uint8_t)((fc >> 2) & 0x3u);
    uint8_t subtype = (uint8_t)((fc >> 4) & 0xFu);
    if (version != 0u || type != 0u) {
        return;
    }
    if (subtype != 5u && subtype != 8u) { /* probe response, beacon */
        return;
    }
    const uint8_t *bssid = &frame[16]; /* addr3 */
    size_t pos = 36u;                  /* 24 header + 12 fixed params */
    while (pos + 2u <= len) {
        uint8_t tag = frame[pos];
        uint8_t tlen = frame[pos + 1u];
        if (pos + 2u + (size_t)tlen > len) {
            return;
        }
        if (tag == 0u) {
            ssid_learn(bssid, &frame[pos + 2u], tlen);
            return;
        }
        pos += 2u + (size_t)tlen;
    }
}

static void send_finding(const pmkid_finding_t *fd)
{
    size_t hdr = NODE_PROTO_PMKID_HDR_LEN + (size_t)fd->ssid_len;
    if (hdr >= NODE_PROTO_MAX_PAYLOAD || fd->line_len == 0u ||
        fd->line_len > NODE_PROTO_PMKID_LINE_MAX) {
        return;
    }
    size_t max_data = NODE_PROTO_MAX_PAYLOAD - hdr;
    size_t total = ((size_t)fd->line_len + max_data - 1u) / max_data;
    if (total < 1u || total > NODE_PROTO_PMKID_MAX_CHUNKS) {
        return;
    }
    for (size_t idx = 0u; idx < total; idx++) {
        node_pmkid_result_t res;
        memset(&res, 0, sizeof(res));
        res.chunk_idx = (uint8_t)idx;
        res.chunk_total = (uint8_t)total;
        res.total_len = fd->line_len;
        res.kind = fd->kind;
        res.ssid_len = fd->ssid_len;
        if (fd->ssid_len > 0u) {
            memcpy(res.ssid, fd->ssid, fd->ssid_len);
        }
        memcpy(res.bssid, fd->bssid, 6u);
        size_t off = idx * max_data;
        size_t n = (size_t)fd->line_len - off;
        if (n > max_data) {
            n = max_data;
        }
        res.data_len = (uint8_t)n;
        memcpy(res.data, &fd->line[off], n);
        uint8_t frame[NODE_PROTO_MAX_FRAME];
        size_t flen = node_encode_pmkid_result(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY,
                                               s_node_id, s_start_seq, &res);
        if (flen == 0u || node_espnow_send(frame, flen) != AKN_OK) {
            s_tx_err++;
        }
    }
}

static void add_finding(uint8_t kind, const uint8_t ap[6], const uint8_t sta[6],
                        const uint8_t *ssid, uint8_t ssid_len, const uint8_t tag[16],
                        const char *line, size_t line_len)
{
    if (line_len == 0u || line_len > NODE_PROTO_PMKID_LINE_MAX || ssid_len > NODE_PROTO_SSID_MAX) {
        return;
    }
    for (size_t i = 0u; i < s_finding_count; i++) {
        const pmkid_finding_t *f = &s_findings[i];
        if (f->kind == kind && memcmp(f->bssid, ap, 6u) == 0 && memcmp(f->sta, sta, 6u) == 0 &&
            memcmp(f->tag, tag, 16u) == 0) {
            return; /* duplicate finding */
        }
    }
    if (s_finding_count >= NODE_PROTO_PMKID_MAX_FINDINGS) {
        return;
    }
    pmkid_finding_t *f = &s_findings[s_finding_count];
    memset(f, 0, sizeof(*f));
    f->kind = kind;
    memcpy(f->bssid, ap, 6u);
    memcpy(f->sta, sta, 6u);
    f->ssid_len = ssid_len;
    if (ssid_len > 0u) {
        memcpy(f->ssid, ssid, ssid_len);
    }
    memcpy(f->tag, tag, 16u);
    f->line_len = (uint16_t)line_len;
    memcpy(f->line, line, line_len);
    s_finding_count++;
    if (kind == (uint8_t)NODE_PMKID_KIND_HS) {
        s_hs_count++;
    } else {
        s_pmkid_count++;
    }
    send_finding(f);
}

static pmkid_hs_slot_t *hs_slot_for(const uint8_t ap[6], const uint8_t sta[6])
{
    for (size_t i = 0u; i < PMKID_HS_SLOTS; i++) {
        if (s_hs[i].used && memcmp(s_hs[i].ap, ap, 6u) == 0 && memcmp(s_hs[i].sta, sta, 6u) == 0) {
            return &s_hs[i];
        }
    }
    for (size_t i = 0u; i < PMKID_HS_SLOTS; i++) {
        if (!s_hs[i].used) {
            s_hs[i].used = true;
            memcpy(s_hs[i].ap, ap, 6u);
            memcpy(s_hs[i].sta, sta, 6u);
            eapol_handshake_init(&s_hs[i].hs);
            return &s_hs[i];
        }
    }
    size_t idx = s_hs_next % PMKID_HS_SLOTS;
    s_hs_next++;
    s_hs[idx].used = true;
    memcpy(s_hs[idx].ap, ap, 6u);
    memcpy(s_hs[idx].sta, sta, 6u);
    eapol_handshake_init(&s_hs[idx].hs);
    return &s_hs[idx];
}

static void process_eapol(const eapol_key_t *k)
{
    uint8_t ssid[NODE_PROTO_SSID_MAX];
    uint8_t ssid_len = 0u;
    (void)ssid_lookup(k->ap, ssid, &ssid_len);
    char line[WPA22000_LINE_MAX];
    size_t line_len = 0u;

    if (k->has_pmkid) {
        if (wpa22000_format_pmkid(k->pmkid, k->ap, k->sta, ssid_len > 0u ? ssid : NULL, ssid_len,
                                  line, sizeof(line), &line_len) == AKN_OK) {
            add_finding((uint8_t)NODE_PMKID_KIND_PMKID, k->ap, k->sta, ssid, ssid_len, k->pmkid,
                        line, line_len);
        }
    }
    if (k->msg < EAPOL_MSG_M1 || k->msg > EAPOL_MSG_M4) {
        return;
    }
    pmkid_hs_slot_t *slot = hs_slot_for(k->ap, k->sta);
    if (!eapol_handshake_add(&slot->hs, k)) {
        return;
    }
    if (!eapol_handshake_ready(&slot->hs)) {
        return;
    }
    eapol_pair_t pair;
    if (!eapol_handshake_export(&slot->hs, &pair)) {
        return;
    }
    uint8_t pssid[NODE_PROTO_SSID_MAX];
    uint8_t pssid_len = 0u;
    (void)ssid_lookup(pair.ap, pssid, &pssid_len);
    line_len = 0u;
    if (wpa22000_format_eapol(pair.mic, pair.ap, pair.sta, pssid_len > 0u ? pssid : NULL,
                              pssid_len, pair.anonce, pair.eapol, pair.eapol_len,
                              pair.message_pair, line, sizeof(line), &line_len) == AKN_OK) {
        add_finding((uint8_t)NODE_PMKID_KIND_HS, pair.ap, pair.sta, pssid, pssid_len, pair.mic,
                    line, line_len);
    }
}

static void process_frame(const node_radio_rx_frame_t *rx)
{
    if (rx == NULL || rx->len < 24u) {
        return;
    }
    uint16_t fc = (uint16_t)((uint16_t)rx->data[0] | ((uint16_t)rx->data[1] << 8));
    uint8_t version = (uint8_t)(fc & 0x3u);
    uint8_t type = (uint8_t)((fc >> 2) & 0x3u);
    if (version != 0u) {
        return;
    }
    if (type == 0u) {
        learn_from_mgmt(rx->data, (size_t)rx->len);
        return;
    }
    eapol_key_t k;
    if (eapol_parse_frame(rx->data, (size_t)rx->len, &k) != AKN_OK) {
        return;
    }
    s_eapol_frames++;
    process_eapol(&k);
}

static void send_done(uint8_t reason, uint16_t seq)
{
    node_radio_stats_t st;
    node_radio_stats(&st);
    node_pmkid_done_t done;
    memset(&done, 0, sizeof(done));
    done.rx_frames = s_rx_frames;
    done.eapol_frames = s_eapol_frames;
    done.pmkid_count = s_pmkid_count;
    done.hs_count = s_hs_count;
    done.tx_err = s_tx_err;
    done.rx_err = st.rx_dropped;
    done.stop_reason = reason;
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_pmkid_done(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, s_node_id, seq,
                                      &done);
    if (n == 0u || node_espnow_send(frame, n) != AKN_OK) {
        s_tx_err++;
    }
}

static void finish(uint8_t reason, uint16_t seq)
{
    node_radio_promisc_stop();
    send_done(reason, seq);
    if (s_prev_channel >= NODE_RADIO_CHANNEL_MIN && s_prev_channel <= NODE_RADIO_CHANNEL_MAX) {
        (void)node_radio_set_channel(s_prev_channel);
    }
    s_active = false;
    s_capture_started = false;
}

void node_pmkid_init(void)
{
    s_active = false;
    s_capture_started = false;
    s_prev_channel = 0u;
    s_target_channel = 0u;
    s_start_seq = 0u;
    s_node_id = 0u;
    s_duration_s = 0u;
    s_deadline_us = 0u;
    clear_capture();
}

akn_err_t node_pmkid_start(const node_pmkid_start_t *req, uint16_t seq, uint8_t node_id,
                           uint64_t now_us)
{
    (void)now_us;
    if (req == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_active) {
        return AKN_ERR_BUSY;
    }
    if (req->channel < NODE_RADIO_CHANNEL_MIN || req->channel > NODE_RADIO_CHANNEL_MAX ||
        req->duration_s < NODE_PROTO_PMKID_MIN_DURATION_S ||
        req->duration_s > NODE_PROTO_PMKID_MAX_DURATION_S) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t prev = node_radio_channel();
    if (prev == 0u) {
        return AKN_ERR_IO;
    }
    akn_err_t err = node_radio_promisc_start();
    if (err != AKN_OK) {
        return AKN_ERR_IO;
    }
    clear_capture();
    s_prev_channel = prev;
    s_target_channel = req->channel;
    s_start_seq = seq;
    s_node_id = node_id;
    s_duration_s = req->duration_s;
    s_deadline_us = 0u;
    s_capture_started = false;
    s_active = true;
    return AKN_OK;
}

bool node_pmkid_stop(uint64_t now_us, uint16_t seq)
{
    (void)now_us;
    if (!s_active) {
        return false;
    }
    finish((uint8_t)NODE_PMKID_DONE_STOPPED, seq);
    return true;
}

bool node_pmkid_active(void)
{
    return s_active;
}

void node_pmkid_tick(uint64_t now_us)
{
    if (!s_active) {
        return;
    }
    if (!s_capture_started) {
        if (node_radio_set_channel(s_target_channel) != AKN_OK) {
            finish((uint8_t)NODE_PMKID_DONE_ERROR, s_start_seq);
            return;
        }
        s_capture_started = true;
        s_deadline_us = now_us + (uint64_t)s_duration_s * 1000000u;
        return;
    }
    if (now_us >= s_deadline_us) {
        finish((uint8_t)NODE_PMKID_DONE_COMPLETED, s_start_seq);
        return;
    }
    node_radio_rx_frame_t rx;
    for (size_t i = 0u; i < PMKID_MAX_RX_POLLS; i++) {
        if (!node_radio_promisc_poll(&rx)) {
            break;
        }
        s_rx_frames++;
        process_frame(&rx);
    }
}
