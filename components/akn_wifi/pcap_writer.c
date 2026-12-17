/*
 * pcap_writer.c — classic PCAP serialization of captured 802.11 frames
 * (TASKS.md AKN-0004, ADR-0052). Pure: little-endian byte encoding only.
 */
#include "pcap_writer.h"

#include <string.h>

#define PCAP_MAGIC 0xA1B2C3D4u

static void wr_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void wr_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static bool frame_valid(const wifi_capture_frame_t *frame)
{
    return frame != NULL && frame->len > 0u && frame->len <= WIFI_CAPTURE_FRAME_MAX &&
           frame->wire_len >= frame->len;
}

akn_err_t pcap_encode_global_header(uint8_t *out, size_t cap)
{
    if (out == NULL || cap < PCAP_GLOBAL_HEADER_LEN) {
        return AKN_ERR_INVALID_ARG;
    }
    wr_le32(out + 0u, PCAP_MAGIC);
    wr_le16(out + 4u, (uint16_t)PCAP_VERSION_MAJOR);
    wr_le16(out + 6u, (uint16_t)PCAP_VERSION_MINOR);
    wr_le32(out + 8u, 0u);  /* thiszone */
    wr_le32(out + 12u, 0u); /* sigfigs */
    wr_le32(out + 16u, (uint32_t)PCAP_SNAPLEN);
    wr_le32(out + 20u, (uint32_t)PCAP_LINKTYPE_IEEE802_11);
    return AKN_OK;
}

akn_err_t pcap_encode_packet_header(const wifi_capture_frame_t *frame, uint8_t *out, size_t cap)
{
    if (out == NULL || cap < PCAP_PACKET_HEADER_LEN || !frame_valid(frame)) {
        return AKN_ERR_INVALID_ARG;
    }
    uint64_t ts = frame->timestamp_us;
    uint32_t ts_sec = (uint32_t)(ts / 1000000u);
    uint32_t ts_usec = (uint32_t)(ts % 1000000u);
    wr_le32(out + 0u, ts_sec);
    wr_le32(out + 4u, ts_usec);
    wr_le32(out + 8u, (uint32_t)frame->len);
    wr_le32(out + 12u, (uint32_t)frame->wire_len);
    return AKN_OK;
}

akn_err_t pcap_encode_packet(const wifi_capture_frame_t *frame, uint8_t *out, size_t cap,
                             size_t *written)
{
    if (written != NULL) {
        *written = 0u;
    }
    if (!frame_valid(frame) || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t total = PCAP_PACKET_HEADER_LEN + (size_t)frame->len;
    if (cap < total) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = pcap_encode_packet_header(frame, out, PCAP_PACKET_HEADER_LEN);
    if (err != AKN_OK) {
        return err;
    }
    memcpy(out + PCAP_PACKET_HEADER_LEN, frame->data, frame->len);
    if (written != NULL) {
        *written = total;
    }
    return AKN_OK;
}

akn_err_t pcap_write_global_header(pcap_sink_fn sink, void *ctx)
{
    if (sink == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t hdr[PCAP_GLOBAL_HEADER_LEN];
    akn_err_t err = pcap_encode_global_header(hdr, sizeof(hdr));
    if (err != AKN_OK) {
        return err;
    }
    return sink(hdr, sizeof(hdr), ctx);
}

akn_err_t pcap_write_packet(const wifi_capture_frame_t *frame, pcap_sink_fn sink, void *ctx)
{
    if (sink == NULL || !frame_valid(frame)) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t hdr[PCAP_PACKET_HEADER_LEN];
    akn_err_t err = pcap_encode_packet_header(frame, hdr, sizeof(hdr));
    if (err != AKN_OK) {
        return err;
    }
    err = sink(hdr, sizeof(hdr), ctx);
    if (err != AKN_OK) {
        return err;
    }
    return sink(frame->data, frame->len, ctx);
}

typedef struct {
    pcap_sink_fn sink;
    void *ctx;
    akn_err_t err;
} pcap_ring_sink_t;

static bool write_ring_frame(const wifi_capture_frame_t *frame, void *ctx)
{
    pcap_ring_sink_t *s = ctx;
    s->err = pcap_write_packet(frame, s->sink, s->ctx);
    return s->err == AKN_OK;
}

akn_err_t pcap_write_ring(const wifi_capture_ring_t *ring, pcap_sink_fn sink, void *ctx)
{
    if (ring == NULL || sink == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = pcap_write_global_header(sink, ctx);
    if (err != AKN_OK) {
        return err;
    }
    pcap_ring_sink_t s = {.sink = sink, .ctx = ctx, .err = AKN_OK};
    (void)capture_ring_visit(ring, write_ring_frame, &s);
    return s.err;
}
