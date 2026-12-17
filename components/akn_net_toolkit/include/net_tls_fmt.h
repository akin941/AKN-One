/*
 * net_tls_fmt.h — pure TLS certificate metadata formatting core for the
 * Network Toolkit (TASKS.md AKN-0017, ADR-0066): subject (CN/O/OU), issuer,
 * validity dates and expiry state, SAN DNS names, public key type/size,
 * header summary and chain summary (leaf + issuer list). No ESP-IDF, lwIP
 * or mbedTLS headers; the port fills the plain fields from mbedTLS and this
 * core only formats/validates them. It never touches a trust store.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define NET_TLS_STR_MAX      128u
#define NET_TLS_SAN_MAX      8u
#define NET_TLS_CHAIN_MAX    8u /* issuer certificates after the leaf */

typedef struct {
    bool present;
    int year;
    int mon;
    int day;
    int hour;
    int min;
    int sec;
} net_tls_time_t;

typedef enum {
    NET_TLS_KEY_UNKNOWN = 0,
    NET_TLS_KEY_RSA,
    NET_TLS_KEY_EC,
} net_tls_key_type_t;

typedef enum {
    NET_TLS_VALIDITY_UNKNOWN = 0,
    NET_TLS_VALIDITY_CLOCK_UNKNOWN,
    NET_TLS_VALIDITY_VALID,
    NET_TLS_VALIDITY_NOT_YET_VALID,
    NET_TLS_VALIDITY_EXPIRED,
} net_tls_validity_t;

typedef struct {
    char subject_cn[NET_TLS_STR_MAX];
    char subject_o[NET_TLS_STR_MAX];
    char subject_ou[NET_TLS_STR_MAX];
    char issuer_cn[NET_TLS_STR_MAX];
    char issuer_o[NET_TLS_STR_MAX];
    char issuer_ou[NET_TLS_STR_MAX];
    net_tls_time_t not_before;
    net_tls_time_t not_after;
    char san_dns[NET_TLS_SAN_MAX][NET_TLS_STR_MAX];
    uint8_t san_count;
    bool san_truncated;
    net_tls_key_type_t key_type;
    uint16_t key_bits;
} net_tls_cert_t;

typedef struct {
    char subject_cn[NET_TLS_STR_MAX];
    char issuer_cn[NET_TLS_STR_MAX];
    bool self_issued;
} net_tls_chain_entry_t;

typedef struct {
    net_tls_cert_t leaf;
    net_tls_chain_entry_t chain[NET_TLS_CHAIN_MAX]; /* issuers after the leaf */
    uint8_t chain_count;
    bool chain_truncated;
    bool verify_skipped; /* inspection mode: the handshake did not verify */
} net_tls_info_t;

void net_tls_info_init(net_tls_info_t *info);

/* "YYYY-MM-DD HH:MM:SS UTC"; INVALID_ARG for absent/impossible fields. */
akn_err_t net_tls_format_time(const net_tls_time_t *t, char *out, size_t n);

/* Validity against an epoch timestamp (UTC). now < 2000-01-01 is treated as
 * an unknown device clock, never as "expired". */
net_tls_validity_t net_tls_check_validity(const net_tls_cert_t *c, uint64_t now_unix);
const char *net_tls_validity_str(net_tls_validity_t v);

const char *net_tls_key_type_str(net_tls_key_type_t t);

/* "CN=<cn>, O=<o>, OU=<ou>" with only the non-empty fields; "(empty)"
 * when none are present. */
akn_err_t net_tls_format_subject(const net_tls_cert_t *c, char *out, size_t n);
akn_err_t net_tls_format_issuer(const net_tls_cert_t *c, char *out, size_t n);

/* "DNS:a.example, b.example" or "none"; truncated SANs end with "..." when
 * san_truncated is set and the buffer allows. */
akn_err_t net_tls_format_san(const net_tls_cert_t *c, char *out, size_t n);

/* "RSA 2048-bit", "EC 256-bit", "unknown key". */
akn_err_t net_tls_format_key(const net_tls_cert_t *c, char *out, size_t n);

/* "verify: verified" or "verify: not verified (inspection)". */
akn_err_t net_tls_format_verify(bool verified, char *out, size_t n);

/* One-line header summary: "CN=<cn> | <key> | <validity>". */
akn_err_t net_tls_format_summary(const net_tls_info_t *info, uint64_t now_unix, char *out,
                                 size_t n);

/* Leaf + issuer list: number of lines (leaf at 0, issuers after it). */
size_t net_tls_chain_lines(const net_tls_info_t *info);
/* "0 leaf CN=..." or "1 issuer CN=..." */
akn_err_t net_tls_format_chain_line(const net_tls_info_t *info, size_t index, char *out,
                                    size_t n);
/* "leaf CN=leaf <- issuer CN=intermediate <- issuer CN=root" */
akn_err_t net_tls_format_chain_summary(const net_tls_info_t *info, char *out, size_t n);
