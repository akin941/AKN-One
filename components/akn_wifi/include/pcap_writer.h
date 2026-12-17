/*
 * pcap_writer.h — libpcap classic file writer for captured 802.11 frames
 * (TASKS.md AKN-0004, ADR-0052): the 24-octet global header and the 16-octet
 * packet record header plus the raw frame octets, network LINKTYPE_IEEE802_11
 * (105), little-endian, microsecond timestamps. Pure; no I/O, no allocation —
 * callers pass a sink callback (the storage layer writes the bytes to the
 * user's own card).
 *
 * Truncated captures are truthful: incl_len is the captured length (frame->len)
 * and orig_len the on-air length (frame->wire_len), so a consumer can see the
 * cut. Writing frames from the capture ring uses capture_ring_at/visit directly
 * without copying through the UI task.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "capture_core.h"

#define PCAP_GLOBAL_HEADER_LEN   24u
#define PCAP_PACKET_HEADER_LEN   16u
#define PCAP_LINKTYPE_IEEE802_11 105u
#define PCAP_SNAPLEN             WIFI_CAPTURE_FRAME_MAX
#define PCAP_VERSION_MAJOR       2u
#define PCAP_VERSION_MINOR       4u

/* Byte sink: returns AKN_OK to continue, any error to stop the write. */
typedef akn_err_t (*pcap_sink_fn)(const uint8_t *data, size_t len, void *ctx);

/* Encode the 24-byte global header into out (cap >= PCAP_GLOBAL_HEADER_LEN). */
akn_err_t pcap_encode_global_header(uint8_t *out, size_t cap);

/* Encode the 16-byte packet record header for frame into out (cap >= 16). */
akn_err_t pcap_encode_packet_header(const wifi_capture_frame_t *frame, uint8_t *out, size_t cap);

/*
 * Encode a whole packet record (16-byte header + captured frame octets) into
 * out[0..cap), setting *written (may be NULL) to the record length. Fails with
 * AKN_ERR_INVALID_ARG when cap is smaller than PCAP_PACKET_HEADER_LEN + len or
 * the frame metadata is invalid.
 */
akn_err_t pcap_encode_packet(const wifi_capture_frame_t *frame, uint8_t *out, size_t cap,
                             size_t *written);

/* Write the global header through sink. */
akn_err_t pcap_write_global_header(pcap_sink_fn sink, void *ctx);

/* Write one packet record (header then raw octets) through sink. */
akn_err_t pcap_write_packet(const wifi_capture_frame_t *frame, pcap_sink_fn sink, void *ctx);

/*
 * Write a complete PCAP stream for the ring: global header, then every held
 * frame oldest first, fed straight from the ring records (no copy through the
 * caller). An empty ring still yields a valid header-only file. Returns the
 * first sink error, or AKN_OK.
 */
akn_err_t pcap_write_ring(const wifi_capture_ring_t *ring, pcap_sink_fn sink, void *ctx);
