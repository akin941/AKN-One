/*
 * node_link_port_fake.c — test substitute for the ESP-NOW Node Link port in
 * components/akn_node_link (TASKS.md AKN-0030, ADR-0077). The same API
 * without esp_now/esp_wifi/FreeRTOS: one canned node (id 1) replies to PING
 * with PONG, STATUS_REQ with STATUS, SCAN_REQ with two SCAN_RESULT chunks,
 * DEAUTH_REQ with DEAUTH_DONE, BEACON_START/STOP with ACK, BLE_SCAN_REQ with
 * two BLE_SCAN_RESULT chunks, BLE_ADV_START/STOP with ACK and PMKID_START/STOP
 * with ACK + two findings in PMKID_RESULT chunks / PMKID_DONE, NFC_REQ with one
 * NFC_RESULT tag (NTAG215, type 2), IR_CAPTURE_REQ with one NEC IR_CAPTURE_RESULT
 * and IR_SEND_REQ with ACK on the first send and ERROR(BUSY) afterwards (the
 * busy rule). Prints numeric emulator evidence lines only (no SSID/MAC/BLE name
 * or address, no UID/IR address/command). Integration evidence only: no
 * frame is on the air and no RF/channel behavior is modelled; real ESP-NOW is
 * HIL-39. Radio test image only.
 */
#include "akn_node_link_port.h"

#include <stdio.h>
#include <string.h>

#include "node_proto.h"

#define RXQ_LEN 16u

static bool s_open;
static uint8_t s_channel;
static unsigned s_opens;
static unsigned s_closes;
static unsigned s_tx_count;
static unsigned s_tx_errors;
static unsigned s_ir_send_count;
static uint8_t s_peer_count;

static akn_node_link_rx_t s_rxq[RXQ_LEN];
static unsigned s_rx_head;
static unsigned s_rx_queued;

static const uint8_t k_node1[6] = {0x02, 0x41, 0x4B, 0x4E, 0x00, 0x01};

static void rx_push_frame(const uint8_t *frame, size_t len)
{
    if (len == 0u || len > AKN_NODE_LINK_MAX_FRAME || s_rx_queued >= RXQ_LEN) {
        return;
    }
    unsigned idx = (s_rx_head + s_rx_queued) % RXQ_LEN;
    akn_node_link_rx_t *it = &s_rxq[idx];
    memset(it, 0, sizeof(*it));
    it->len = (uint16_t)len;
    it->has_src = true;
    memcpy(it->src_mac, k_node1, 6u);
    it->has_rssi = true;
    it->rssi = -40;
    memcpy(it->data, frame, len);
    s_rx_queued++;
}

static void ble_dev(node_ble_device_t *d, uint8_t last, uint8_t addr_type, int8_t rssi,
                    const uint8_t *adv, uint8_t adv_len)
{
    memset(d, 0, sizeof(*d));
    d->addr[0] = 0x02u;
    d->addr[1] = 0xAAu;
    d->addr[2] = 0xBBu;
    d->addr[3] = 0xCCu;
    d->addr[4] = 0xDDu;
    d->addr[5] = last;
    d->addr_type = addr_type;
    d->rssi = rssi;
    d->adv_len = adv_len;
    memcpy(d->adv, adv, adv_len);
}

static void push_pmkid_chunks(uint16_t seq, uint8_t kind, const uint8_t *line, uint16_t line_len)
{
    static const uint8_t k_ssid[6] = {'L', 'a', 'b', 'N', 'e', 't'};
    static const uint8_t k_bssid[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    size_t max_data = NODE_PROTO_MAX_PAYLOAD - NODE_PROTO_PMKID_HDR_LEN - sizeof k_ssid;
    uint8_t total = (uint8_t)((line_len + max_data - 1u) / max_data);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    for (uint8_t idx = 0u; idx < total; idx++) {
        node_pmkid_result_t r;
        memset(&r, 0, sizeof r);
        r.chunk_idx = idx;
        r.chunk_total = total;
        r.total_len = line_len;
        r.kind = kind;
        r.ssid_len = sizeof k_ssid;
        memcpy(r.ssid, k_ssid, sizeof k_ssid);
        memcpy(r.bssid, k_bssid, 6u);
        size_t off = (size_t)idx * max_data;
        size_t n = (size_t)line_len - off;
        if (n > max_data) {
            n = max_data;
        }
        r.data_len = (uint8_t)n;
        memcpy(r.data, line + off, n);
        size_t flen = node_encode_pmkid_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, seq,
                                               &r);
        rx_push_frame(frame, flen);
    }
}

static void push_pmkid_findings(uint16_t seq)
{
    char line1[128];
    char line2[400];
    memset(line1, 'a', sizeof line1);
    memcpy(line1, "WPA*01*", 7u);
    memset(line2, 'b', sizeof line2);
    memcpy(line2, "WPA*02*", 7u);
    push_pmkid_chunks(seq, (uint8_t)NODE_PMKID_KIND_PMKID, (const uint8_t *)line1, 81u);
    push_pmkid_chunks(seq, (uint8_t)NODE_PMKID_KIND_HS, (const uint8_t *)line2,
                      (uint16_t)sizeof line2);
}

static void push_pmkid_done(uint16_t seq, uint8_t reason)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_pmkid_done_t d = {.rx_frames = 1234u,
                           .eapol_frames = 45u,
                           .pmkid_count = 1u,
                           .hs_count = 1u,
                           .tx_err = 2u,
                           .rx_err = 3u,
                           .stop_reason = reason};
    size_t n = node_encode_pmkid_done(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, seq, &d);
    rx_push_frame(frame, n);
}

static void auto_reply(const node_frame_t *req)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = 0u;
    switch (req->type) {
        case NODE_MSG_PING: {
            node_pong_t p = {.uptime_ms = 12000u};
            n = node_encode_pong(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq, &p);
            break;
        }
        case NODE_MSG_STATUS_REQ: {
            node_status_t st = {
                .uptime_ms = 345000u,
                .channel = 1u,
                .last_error = NODE_ERR_NONE,
                .tx_ok = 42u,
                .tx_err = 3u,
            };
            n = node_encode_status(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq, &st);
            break;
        }
        case NODE_MSG_SCAN_REQ: {
            node_scan_result_t c0;
            memset(&c0, 0, sizeof c0);
            c0.chunk_idx = 0u;
            c0.chunk_total = 2u;
            c0.count = 2u;
            c0.aps[0].bssid[0] = 0x00u;
            c0.aps[0].bssid[1] = 0x11u;
            c0.aps[0].bssid[2] = 0x22u;
            c0.aps[0].bssid[3] = 0x33u;
            c0.aps[0].bssid[4] = 0x44u;
            c0.aps[0].bssid[5] = 0x55u;
            c0.aps[0].channel = 6u;
            c0.aps[0].rssi = -48;
            c0.aps[0].ssid_len = 6u;
            memcpy(c0.aps[0].ssid, "LabNet", 6u);
            c0.aps[1].bssid[0] = 0x00u;
            c0.aps[1].bssid[1] = 0x11u;
            c0.aps[1].bssid[2] = 0x22u;
            c0.aps[1].bssid[3] = 0x33u;
            c0.aps[1].bssid[4] = 0x44u;
            c0.aps[1].bssid[5] = 0x66u;
            c0.aps[1].channel = 11u;
            c0.aps[1].rssi = -70;
            c0.aps[1].ssid_len = 7u;
            memcpy(c0.aps[1].ssid, "OpenLab", 7u);
            size_t n0 = node_encode_scan_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u,
                                                req->seq, &c0);
            rx_push_frame(frame, n0);
            node_scan_result_t c1;
            memset(&c1, 0, sizeof c1);
            c1.chunk_idx = 1u;
            c1.chunk_total = 2u;
            c1.count = 1u;
            c1.aps[0].bssid[0] = 0x02u;
            c1.aps[0].bssid[1] = 0x41u;
            c1.aps[0].bssid[2] = 0x4Bu;
            c1.aps[0].bssid[3] = 0x4Eu;
            c1.aps[0].bssid[4] = 0x00u;
            c1.aps[0].bssid[5] = 0x09u;
            c1.aps[0].channel = 1u;
            c1.aps[0].rssi = -55;
            c1.aps[0].ssid_len = 8u;
            memcpy(c1.aps[0].ssid, "AKN-Test", 8u);
            n = node_encode_scan_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq,
                                        &c1);
            break;
        }
        case NODE_MSG_DEAUTH_REQ: {
            node_deauth_done_t d = {
                .sent = 5u,
                .tx_ok = 5u,
                .tx_err = 0u,
                .reason = (uint8_t)NODE_DEAUTH_DONE_COMPLETED,
            };
            n = node_encode_deauth_done(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq,
                                        &d);
            break;
        }
        case NODE_MSG_BEACON_START: {
            node_ack_t a = {.acked_type = (uint8_t)NODE_MSG_BEACON_START,
                            .status = (uint8_t)NODE_ERR_NONE};
            n = node_encode_ack(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq, &a);
            break;
        }
        case NODE_MSG_BEACON_STOP: {
            node_ack_t a = {.acked_type = (uint8_t)NODE_MSG_BEACON_STOP,
                            .status = (uint8_t)NODE_ERR_NONE};
            n = node_encode_ack(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq, &a);
            break;
        }
        case NODE_MSG_BLE_SCAN_REQ: {
            static const uint8_t ad0[] = {0x02u, 0x01u, 0x06u,
                                          0x0Bu, 0x09u, 'L', 'a', 'b', ' ', 'B',
                                          'e',   'a',   'c', 'o', 'n',
                                          0x05u, 0xFFu, 0x4Cu, 0x00u, 0x01u, 0x02u};
            static const uint8_t ad1[] = {0x02u, 0x01u, 0x06u};
            static const uint8_t ad2[] = {0x02u, 0x01u, 0x06u,
                                          0x08u, 0x09u, 'A', 'K', 'N', ' ', 'T', 'a', 'g',
                                          0x06u, 0x16u, 0xAAu, 0xFEu, 0x10u, 0x00u, 0x61u};
            node_ble_scan_result_t c0;
            memset(&c0, 0, sizeof c0);
            c0.chunk_idx = 0u;
            c0.chunk_total = 2u;
            c0.count = 2u;
            ble_dev(&c0.devices[0], 0x01u, 1u, -45, ad0, (uint8_t)sizeof ad0);
            ble_dev(&c0.devices[1], 0x02u, 0u, -70, ad1, (uint8_t)sizeof ad1);
            size_t n0 = node_encode_ble_scan_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u,
                                                    req->seq, &c0);
            rx_push_frame(frame, n0);
            node_ble_scan_result_t c1;
            memset(&c1, 0, sizeof c1);
            c1.chunk_idx = 1u;
            c1.chunk_total = 2u;
            c1.count = 1u;
            ble_dev(&c1.devices[0], 0x03u, 1u, -61, ad2, (uint8_t)sizeof ad2);
            n = node_encode_ble_scan_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq,
                                            &c1);
            break;
        }
        case NODE_MSG_BLE_ADV_START: {
            node_ack_t a = {.acked_type = (uint8_t)NODE_MSG_BLE_ADV_START,
                            .status = (uint8_t)NODE_ERR_NONE};
            n = node_encode_ack(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq, &a);
            break;
        }
        case NODE_MSG_BLE_ADV_STOP: {
            node_ack_t a = {.acked_type = (uint8_t)NODE_MSG_BLE_ADV_STOP,
                            .status = (uint8_t)NODE_ERR_NONE};
            n = node_encode_ack(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq, &a);
            break;
        }
        case NODE_MSG_PMKID_START: {
            node_ack_t a = {.acked_type = (uint8_t)NODE_MSG_PMKID_START,
                            .status = (uint8_t)NODE_ERR_NONE};
            n = node_encode_ack(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq, &a);
            if (n > 0u) {
                rx_push_frame(frame, n);
                n = 0u;
            }
            push_pmkid_findings(req->seq);
            printf("emu-node: pmkid result findings=2\n");
            break;
        }
        case NODE_MSG_PMKID_STOP: {
            push_pmkid_done(req->seq, (uint8_t)NODE_PMKID_DONE_STOPPED);
            printf("emu-node: pmkid done reason=stopped\n");
            break;
        }
        case NODE_MSG_NFC_REQ: {
            node_nfc_tag_t tag;
            memset(&tag, 0, sizeof tag);
            tag.found = 1u;
            tag.uid_len = 7u;
            static const uint8_t uid[7] = {0x04u, 0x11u, 0x22u, 0x33u, 0x44u,
                                           0x55u, 0x66u};
            memcpy(tag.uid, uid, 7u);
            tag.atqa = 0x0044u;
            tag.sak = 0x00u;
            tag.type = (uint8_t)NODE_NFC_TYPE_NTAG215;
            uint8_t rec[NODE_PROTO_NFC_RECORD_MAX];
            size_t rec_len = node_nfc_record_encode(&tag, rec);
            node_nfc_result_t r;
            memset(&r, 0, sizeof r);
            r.chunk_idx = 0u;
            r.chunk_total = 1u;
            r.total_len = (uint16_t)rec_len;
            r.data_len = (uint8_t)rec_len;
            memcpy(r.data, rec, rec_len);
            n = node_encode_nfc_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq,
                                       &r);
            printf("emu-node: nfc result found=%u type=%u\n", (unsigned)tag.found,
                   (unsigned)tag.type);
            break;
        }
        case NODE_MSG_IR_CAPTURE_REQ: {
            node_ir_capture_result_t r;
            memset(&r, 0, sizeof r);
            r.protocol = NODE_PROTO_IR_PROTO_NEC;
            r.addr_bits = 8u;
            r.cmd_bits = 8u;
            r.address = 0x10u;
            r.command = 0x12u;
            r.raw_count = 68u;
            static const char line[] = "NEC addr=0x0010 cmd=0x012";
            r.line_len = (uint8_t)(sizeof line - 1u);
            memcpy(r.line, line, r.line_len);
            n = node_encode_ir_capture_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u,
                                              req->seq, &r);
            printf("emu-node: ir result proto=%u raw=%u\n", (unsigned)r.protocol,
                   (unsigned)r.raw_count);
            break;
        }
        case NODE_MSG_IR_SEND_REQ: {
            if (s_ir_send_count == 0u) {
                node_ack_t a = {.acked_type = (uint8_t)NODE_MSG_IR_SEND_REQ,
                                .status = (uint8_t)NODE_ERR_NONE};
                n = node_encode_ack(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq, &a);
                printf("emu-node: ir send ack=ok\n");
            } else {
                node_error_t e = {.code = (uint16_t)NODE_ERR_BUSY};
                n = node_encode_error(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, req->seq,
                                      &e);
                printf("emu-node: ir send ack=busy\n");
            }
            s_ir_send_count++;
            break;
        }
        default:
            break;
    }
    if (n > 0u) {
        rx_push_frame(frame, n);
    }
}

akn_err_t akn_node_link_open(uint8_t channel)
{
    if (channel < AKN_NODE_LINK_CHANNEL_MIN || channel > AKN_NODE_LINK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        s_open = true;
        s_opens++;
        s_channel = channel;
        s_peer_count = 1u;
        s_tx_count = 0u;
        s_tx_errors = 0u;
        s_ir_send_count = 0u;
        s_rx_head = 0u;
        s_rx_queued = 0u;
        printf("emu-node: open ch=%u\n", (unsigned)channel);
        return AKN_OK;
    }
    s_channel = channel;
    return AKN_OK;
}

void akn_node_link_close(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
    s_channel = 0u;
    s_peer_count = 0u;
    s_rx_head = 0u;
    s_rx_queued = 0u;
    printf("emu-node: close opens=%u closes=%u tx=%u err=%u\n", s_opens, s_closes, s_tx_count,
           s_tx_errors);
}

akn_err_t akn_node_link_set_channel(uint8_t channel)
{
    if (channel < AKN_NODE_LINK_CHANNEL_MIN || channel > AKN_NODE_LINK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    s_channel = channel;
    return AKN_OK;
}

akn_err_t akn_node_link_peer_add(const uint8_t mac[6])
{
    if (mac == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (s_peer_count >= AKN_NODE_LINK_MAX_PEERS) {
        return AKN_ERR_NO_SPACE;
    }
    s_peer_count++;
    return AKN_OK;
}

akn_err_t akn_node_link_peer_remove(const uint8_t mac[6])
{
    if (mac == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (s_peer_count > 1u) {
        s_peer_count--;
    }
    return AKN_OK;
}

akn_err_t akn_node_link_send(const uint8_t *dst_mac, const uint8_t *frame, size_t len)
{
    (void)dst_mac;
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (frame == NULL || len == 0u || len > AKN_NODE_LINK_MAX_FRAME) {
        return AKN_ERR_INVALID_ARG;
    }
    node_frame_t f;
    if (node_frame_decode(frame, len, &f) != AKN_OK) {
        s_tx_errors++;
        printf("emu-node: tx bad frame\n");
        return AKN_ERR_INVALID_ARG;
    }
    s_tx_count++;
    printf("emu-node: tx type=%u seq=%u len=%u\n", (unsigned)f.type, (unsigned)f.seq,
           (unsigned)len);
    auto_reply(&f);
    return AKN_OK;
}

bool akn_node_link_rx_poll(akn_node_link_rx_t *out)
{
    if (out == NULL || !s_open || s_rx_queued == 0u) {
        return false;
    }
    *out = s_rxq[s_rx_head];
    s_rx_head = (s_rx_head + 1u) % RXQ_LEN;
    s_rx_queued--;
    return true;
}

void akn_node_link_port_stats(akn_node_link_port_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->open = s_open;
    out->channel = s_channel;
    out->tx_ok = s_tx_count;
    out->tx_err = s_tx_errors;
    out->rx_count = 0u;
    out->peers = s_peer_count;
}
