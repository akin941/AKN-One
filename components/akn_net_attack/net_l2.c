/*
 * net_l2.c — pure 802.11 data-frame builder/parser (net_l2.h, AKN-0022,
 * ADR-0071). Builds bytes and reads received frames with bounds checks; no
 * ESP-IDF header, no clock, no radio call.
 */
#include "net_l2.h"

#include <string.h>

static void put_u16le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static uint16_t rd_u16le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint16_t rd_u16be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

size_t net_l2_build_data(bool to_ds, bool from_ds, const uint8_t addr1[NET_L2_MAC_LEN],
                         const uint8_t addr2[NET_L2_MAC_LEN], const uint8_t addr3[NET_L2_MAC_LEN],
                         uint16_t seq_ctrl, uint16_t ethertype, const uint8_t *payload,
                         size_t payload_len, uint8_t *out, size_t cap)
{
    if (out == NULL || addr1 == NULL || addr2 == NULL || addr3 == NULL) {
        return 0u;
    }
    if (payload == NULL && payload_len > 0u) {
        return 0u;
    }
    if ((to_ds && from_ds) || payload_len > NET_L2_MAX_PAYLOAD) {
        return 0u;
    }
    size_t total = NET_L2_HDR_LEN + NET_L2_LLC_LEN + payload_len;
    if (cap < total) {
        return 0u;
    }

    uint8_t fc1 = 0u;
    if (to_ds) {
        fc1 |= NET_L2_FC_TO_DS;
    }
    if (from_ds) {
        fc1 |= NET_L2_FC_FROM_DS;
    }
    out[0] = NET_L2_FC_DATA;
    out[1] = fc1;
    out[2] = 0u;
    out[3] = 0u;
    memcpy(&out[4], addr1, NET_L2_MAC_LEN);
    memcpy(&out[10], addr2, NET_L2_MAC_LEN);
    memcpy(&out[16], addr3, NET_L2_MAC_LEN);
    put_u16le(&out[22], seq_ctrl);

    size_t p = NET_L2_HDR_LEN;
    out[p++] = 0xAAu;
    out[p++] = 0xAAu;
    out[p++] = 0x03u;
    out[p++] = 0x00u;
    out[p++] = 0x00u;
    out[p++] = 0x00u;
    out[p++] = (uint8_t)((ethertype >> 8) & 0xFFu);
    out[p++] = (uint8_t)(ethertype & 0xFFu);
    if (payload_len > 0u) {
        memcpy(&out[p], payload, payload_len);
        p += payload_len;
    }
    return p;
}

bool net_l2_parse_data(const uint8_t *frame, size_t len, net_l2_data_t *out)
{
    if (frame == NULL || out == NULL || len < NET_L2_HDR_LEN) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->fc0 = frame[0];
    out->fc1 = frame[1];
    if ((frame[0] & 0x0Cu) != 0x08u) {
        return false; /* type bits 2-3 must be data (2) */
    }
    out->subtype = (uint8_t)((frame[0] >> 4) & 0x0Fu);
    out->to_ds = (frame[1] & NET_L2_FC_TO_DS) != 0u;
    out->from_ds = (frame[1] & NET_L2_FC_FROM_DS) != 0u;
    out->protected_frame = (frame[1] & NET_L2_FC_PROTECTED) != 0u;
    if (out->protected_frame) {
        return false; /* encrypted payload cannot be parsed */
    }
    out->qos = (out->subtype & 0x08u) != 0u;
    out->htc = out->qos && (frame[1] & NET_L2_FC_ORDER) != 0u;

    size_t hdr = NET_L2_HDR_LEN;
    if (out->to_ds && out->from_ds) {
        hdr += NET_L2_MAC_LEN;
    }
    if (out->qos) {
        hdr += NET_L2_QOS_LEN;
    }
    if (out->htc) {
        hdr += NET_L2_HT_LEN;
    }
    if (len < hdr) {
        return false; /* truncated header */
    }
    out->header_len = hdr;

    out->addr1 = &frame[4];
    out->addr2 = &frame[10];
    out->addr3 = &frame[16];
    out->addr4 = (out->to_ds && out->from_ds) ? &frame[24] : NULL;
    out->seq_ctrl = rd_u16le(&frame[22]);

    if (len < hdr + NET_L2_LLC_LEN) {
        return true; /* plain data/null frame with no SNAP payload */
    }
    const uint8_t *llc = &frame[hdr];
    if (llc[0] == 0xAAu && llc[1] == 0xAAu && llc[2] == 0x03u && llc[3] == 0x00u &&
        llc[4] == 0x00u && llc[5] == 0x00u) {
        out->has_snap = true;
        out->ethertype = rd_u16be(&llc[6]);
        out->payload = &frame[hdr + NET_L2_LLC_LEN];
        out->payload_len = len - hdr - NET_L2_LLC_LEN;
    }
    return true;
}
