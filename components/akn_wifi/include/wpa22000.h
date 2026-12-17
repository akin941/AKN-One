/*
 * wpa22000.h — hashcat mode 22000 (WPA-PBKDF2-PMKID+EAPOL) line writer and
 * read-back validator (TASKS.md AKN-0009, ADR-0060). Pure; no I/O.
 *
 * Format (hashcat 22000, lowercase hex, fields separated by '*'):
 *   PMKID:  WPA*01*PMKID*MAC_AP*MAC_STA*ESSID***
 *   EAPOL:  WPA*02*MIC*MAC_AP*MAC_STA*ESSID*NONCE_AP*EAPOL*MESSAGEPAIR
 * PMKID/MIC are 16-byte values (32 hex chars), MACs 6 bytes (12 hex chars),
 * ESSID 0..32 raw bytes (hex), NONCE_AP 32 bytes (64 hex chars), EAPOL the
 * complete EAPOL frame including its 4-octet header (hex), and MESSAGEPAIR is
 * one byte as two hex digits: 00=M1+M2, 01=M1+M4, 02=M2+M3, 03=M3+M4.
 * The PMKID line leaves the three EAPOL-only fields empty.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "eapol_core.h"

#define WPA22000_LINE_MAX 1400u /* max line length incl. NUL */

typedef enum {
    WPA22000_KIND_PMKID = 1,
    WPA22000_KIND_EAPOL = 2,
} wpa22000_kind_t;

/* Decoded line for read-back validation. eapol is zero bytes for a PMKID
 * line; PMKID lines' pmkid_or_mic holds the PMKID. */
typedef struct {
    wpa22000_kind_t kind;
    uint8_t pmkid_or_mic[16];
    uint8_t ap[6];
    uint8_t sta[6];
    uint8_t ssid[32];
    uint8_t ssid_len;
    uint8_t anonce[EAPOL_NONCE_LEN];
    uint8_t message_pair;
    uint8_t eapol[EAPOL_MAX_LEN];
    uint16_t eapol_len;
} wpa22000_record_t;

/*
 * Format a PMKID line (no trailing newline) into out[0..cap), NUL-terminated.
 * AKN_ERR_INVALID_ARG for NULL pointers, ssid_len > 32 or ssid NULL with a
 * non-zero length; AKN_ERR_NO_SPACE when cap is too small (out[0] is cleared).
 */
akn_err_t wpa22000_format_pmkid(const uint8_t pmkid[EAPOL_PMKID_LEN], const uint8_t ap[6],
                                const uint8_t sta[6], const uint8_t *ssid, uint8_t ssid_len,
                                char *out, size_t cap, size_t *written);

/*
 * Format an EAPOL line (no trailing newline) into out[0..cap). mic is the
 * MIC from the exported M2/M4, anonce the AP nonce from M1/M3, eapol the full
 * EAPOL frame (4-octet header included, 99..512 octets) and message_pair one
 * of 0..3. AKN_ERR_INVALID_ARG for bad pointers/lengths/pair value;
 * AKN_ERR_NO_SPACE when cap is too small.
 */
akn_err_t wpa22000_format_eapol(const uint8_t mic[EAPOL_MIC_LEN], const uint8_t ap[6],
                                const uint8_t sta[6], const uint8_t *ssid, uint8_t ssid_len,
                                const uint8_t anonce[EAPOL_NONCE_LEN], const uint8_t *eapol,
                                size_t eapol_len, uint8_t message_pair, char *out, size_t cap,
                                size_t *written);

/*
 * Parse and validate one line (trailing '\n' or '\r' is tolerated) into out.
 * Checks the WPA signature, kind, field count, exact hex field sizes and
 * empty EAPOL-only fields on PMKID lines. Returns AKN_OK, or
 * AKN_ERR_INVALID_ARG for a malformed line or NULL argument.
 */
akn_err_t wpa22000_parse_line(const char *line, size_t len, wpa22000_record_t *out);
