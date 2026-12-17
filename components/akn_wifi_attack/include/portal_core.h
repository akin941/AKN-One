/*
 * portal_core.h — pure captive-portal templates, form parsing and capture
 * line formatting (TASKS.md AKN-0008, ADR-0059). No ESP-IDF header and no
 * I/O: the HTTP port hands a POST body here, the app formats the capture and
 * writes it through akn_storage; every limit is fixed and host-tested.
 *
 * Two built-in mobile-friendly HTML templates ("Wi-Fi login" and "router
 * update") carry a POST form with username/password fields. Form bodies are
 * stdlib-incompatible-free application/x-www-form-urlencoded parsing with
 * percent decoding, field/name/value/size bounds and honest raw values.
 * Values are escaped for HTML (portal_html_escape) and for the single-line
 * capture record (portal_capture_format); control bytes are written as
 * \xNN escapes so the line stays one readable record without dropping data.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define PORTAL_TEMPLATE_COUNT     2u
#define PORTAL_HTML_MAX           2048u
#define PORTAL_FORM_MAX_BODY      2048u
#define PORTAL_FORM_MAX_FIELDS    8u
#define PORTAL_FIELD_NAME_MAX     24u
#define PORTAL_FIELD_VALUE_MAX    64u
#define PORTAL_CLIENT_IP_MAX      16u
#define PORTAL_CAPTURE_LINE_MAX   512u

/* Built-in portal templates; the id is stable and travels in the UI. */
typedef enum {
    PORTAL_TEMPLATE_WIFI_LOGIN = 0,
    PORTAL_TEMPLATE_ROUTER_UPDATE = 1,
} portal_template_t;

/* One parsed form field. Name is restricted to [A-Za-z0-9_.-] (1..24);
 * value is the decoded raw text (0..64 bytes, NUL-free). */
typedef struct {
    char name[PORTAL_FIELD_NAME_MAX + 1u];
    char value[PORTAL_FIELD_VALUE_MAX + 1u];
} portal_field_t;

typedef struct {
    portal_field_t fields[PORTAL_FORM_MAX_FIELDS];
    uint8_t count;
} portal_form_t;

/* One captured submission: monotonic milliseconds (port-stamped), the client
 * address text and the parsed raw fields in submission order. */
typedef struct {
    uint64_t timestamp_ms;
    char client_ip[PORTAL_CLIENT_IP_MAX];
    portal_form_t form;
} portal_capture_t;

/* Display name: "Wi-Fi login" / "router update"; "?" for an unknown id. */
const char *portal_template_name(portal_template_t t);

/* Static identifier for logs: "wifi_login" / "router_update" / "unknown". */
const char *portal_template_slug(portal_template_t t);

/*
 * Render a built-in template into out[0..cap) as NUL-terminated HTML.
 * `written` (optional) receives the byte count excluding the NUL.
 * AKN_ERR_INVALID_ARG for an unknown template or NULL out, AKN_ERR_NO_SPACE
 * when cap is too small (nothing is written except out[0]).
 */
akn_err_t portal_template_render(portal_template_t t, char *out, size_t cap, size_t *written);

/*
 * Parse an application/x-www-form-urlencoded body (e.g.
 * "username=alice&password=secret") into out. '+' decodes to space, %XX
 * decodes to its byte; a bad escape, an embedded NUL, a field name outside
 * [A-Za-z0-9_.-] or longer than 24, a value longer than 64, more than 8
 * fields, an empty/oversized body or a segment without '=' fails with
 * AKN_ERR_INVALID_ARG and leaves out zeroed. Field order is preserved and
 * duplicates are kept. An empty value ("k=") is valid.
 */
akn_err_t portal_form_parse(const char *body, size_t len, portal_form_t *out);

/* First field with this exact name, or NULL. */
const portal_field_t *portal_form_get(const portal_form_t *form, const char *name);

/* Escape & < > " ' as HTML entities into out[0..cap). AKN_ERR_NO_SPACE when
 * the escaped text does not fit; the output is always NUL-terminated on
 * success. */
akn_err_t portal_html_escape(const char *in, char *out, size_t cap);

/*
 * Format one capture as a single line (no trailing newline):
 *   timestamp=<ms> client=<ip> fields=<n> <name>="<escaped value>" ...
 * Values are quoted and escaped (\\, \", and \xNN for bytes outside
 * 0x20..0x7E) so the record stays one honest, reversible line. The client
 * address must be 1..15 printable ASCII characters without quotes/backslash.
 * AKN_ERR_INVALID_ARG for bad pointers/fields, AKN_ERR_NO_SPACE when cap is
 * too small.
 */
akn_err_t portal_capture_format(const portal_capture_t *capture, char *out, size_t cap);
