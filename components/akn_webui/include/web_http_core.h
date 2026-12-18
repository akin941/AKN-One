/*
 * web_http_core.h — pure, ESP-IDF-free HTTP/1.1 core for the AKN ONE Web UI
 * (TASKS.md AKN-0037, ADR-0085). No socket, no clock, no logging: the port
 * feeds raw request bytes and a monotonic millisecond timestamp and sends the
 * response bytes it returns.
 *
 * Bounds: a request is at most 8192 bytes (header block + body), at most 16
 * headers, body at most 1024 bytes. Malformed requests map to 400, an
 * oversized header to 431, too many headers to 431 and an oversized body to
 * 413. Routes are fixed: GET / (dashboard), GET /login (form), POST /login
 * (single shared password, same as the AP WPA2-PSK passphrase).
 *
 * Auth: a session cookie `aknweb` (HttpOnly, SameSite=Strict) issued on a
 * successful login; 5 consecutive wrong passwords lock login for 60 s
 * (429 + Retry-After). Every POST requires a CSRF token bound to the
 * `akncsrf` cookie (anonymous, for /login) or to the session; missing or
 * mismatched tokens get 403. Password, cookie and token values are never
 * logged or placed in URLs.
 *
 * Responses always carry Cache-Control: no-store, X-Content-Type-Options:
 * nosniff, X-Frame-Options: DENY and Content-Security-Policy: default-src
 * 'none'; style-src 'unsafe-inline'. Pages are English and state
 * "authorised lab only — local network".
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define WEB_HTTP_MAX_REQUEST      8192u
#define WEB_HTTP_MAX_HEADERS      16u
#define WEB_HTTP_MAX_BODY         1024u
#define WEB_HTTP_TARGET_MAX       512u
#define WEB_HTTP_PATH_MAX         128u
#define WEB_HTTP_QUERY_MAX        256u
#define WEB_HTTP_COOKIE_MAX       256u
#define WEB_HTTP_PASSWORD_MAX     64u
#define WEB_HTTP_TOKEN_LEN        33u /* 32 lowercase hex + NUL */
#define WEB_AUTH_MAX_FAILS        5u
#define WEB_AUTH_LOCKOUT_MS       60000u
#define WEB_HTTP_RESPONSE_MAX     4096u
#define WEB_HTTP_FILE_MAX         262144u /* 256 KB download cap (no streaming) */
#define WEB_HTTP_FILES_MAX        64u     /* files listed per /files page */
#define WEB_FILE_NAME_MAX         32u     /* storage name limit */
#define WEB_HTTP_MAX_RESPONSE     (WEB_HTTP_FILE_MAX + 1024u)
#define WEB_HTTP_HEADER_RESERVE   768u    /* header space before the response body */
#define WEB_HTTP_CSP              "default-src 'none'; style-src 'unsafe-inline'; " \
                                  "script-src 'self'; connect-src 'self'"
#define WEB_SECRET_LEN            8u
#define WEB_SECRET_ALPHABET       "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"
#define WEB_SECRET_ALPHABET_LEN   32u
#define WEB_HTTP_WARNING_TEXT     "authorised lab only — local network"

typedef enum {
    WEB_METHOD_GET = 0,
    WEB_METHOD_POST,
    WEB_METHOD_OTHER,
} web_method_t;

typedef enum {
    WEB_PARSE_OK = 0,
    WEB_PARSE_INCOMPLETE,
    WEB_PARSE_BAD,
    WEB_PARSE_HEADER_TOO_LARGE,
    WEB_PARSE_TOO_MANY_HEADERS,
    WEB_PARSE_BODY_TOO_LARGE,
} web_parse_status_t;

typedef enum {
    WEB_ROUTE_NONE = 0, /* path not found */
    WEB_ROUTE_OK,
    WEB_ROUTE_METHOD,   /* path exists, method is not allowed */
} web_route_status_t;

typedef enum {
    WEB_HANDLER_HOME = 0,
    WEB_HANDLER_LOGIN_GET,
    WEB_HANDLER_LOGIN_POST,
    WEB_HANDLER_LOGOUT_POST,
    WEB_HANDLER_FILES_GET,
    WEB_HANDLER_FILE_GET,
    WEB_HANDLER_STATUS_GET,
    WEB_HANDLER_APP_JS,
    WEB_HANDLER_COUNT,
} web_handler_t;

/* Storage directory a download/listing entry comes from (fixed, no paths). */
typedef enum {
    WEB_FILE_DIR_CAPTURES = 0,
    WEB_FILE_DIR_LOGS,
} web_file_dir_t;

typedef enum {
    WEB_STORE_OK = 0,
    WEB_STORE_NOT_FOUND,
    WEB_STORE_TOO_LARGE,
    WEB_STORE_UNAVAILABLE,
    WEB_STORE_IO,
} web_store_status_t;

#define WEB_SURVEY_MAX_APS   32u
#define WEB_SURVEY_SSID_MAX  32u
#define WEB_SURVEY_TEXT_MAX  32u

/* One observed AP from the last saved survey (logs/wifi_NNNN.txt). */
typedef struct {
    char ssid[WEB_SURVEY_SSID_MAX + 1u];
    bool hidden;
    char bssid[18];
    uint8_t channel;
    int8_t rssi;
    char security[WEB_SURVEY_TEXT_MAX]; /* "WPA2-PSK", "WPA2/3-Personal", ... */
    char wps[12];                        /* "absent", "enabled", "locked", "n/a" */
    char pmf[12];                        /* "n/a", "absent", "capable", "required" */
} web_survey_ap_t;

typedef struct {
    bool available;
    char source[40]; /* e.g. "logs/wifi_0041.txt" */
    uint16_t count;
    web_survey_ap_t aps[WEB_SURVEY_MAX_APS];
} web_survey_t;

typedef struct {
    web_file_dir_t dir;
    char name[WEB_FILE_NAME_MAX + 1u];
    uint32_t size;
} web_file_entry_t;

typedef struct {
    web_method_t method;
    char path[WEB_HTTP_PATH_MAX + 1u];   /* percent-decoded, no query */
    char query[WEB_HTTP_QUERY_MAX + 1u]; /* raw query string after '?' */
    char cookie[WEB_HTTP_COOKIE_MAX + 1u];
    bool has_cookie;
    uint32_t content_length;
    const char *body; /* points into the raw request (length-based) */
    size_t body_len;
} web_request_t;

/* Dashboard snapshot; empty strings render as "—", node_status is empty when
 * no helper-node status is available (AKN-0037 shows "—"). */
typedef struct {
    char fw_version[32];
    char fw_commit[32];
    char board[32];
    char node_status[32];
    uint32_t uptime_s;
    uint32_t heap_free;
    uint32_t clients; /* stations associated with the softAP */
    /* Optional diagnostics summary (diag_valid false: the section is omitted). */
    bool diag_valid;
    uint32_t cpu_load_pct;
    uint32_t heap_min;
    uint32_t task_count;
    uint32_t fps_x10;
    /* Storage summary (empty storage_state: the card is omitted). */
    char storage_state[24];
    bool storage_mounted;
    uint32_t storage_total_kb;
    uint32_t storage_free_kb;
} web_status_t;

typedef struct {
    const char *content_type; /* NULL: text/html; charset=utf-8 */
    const char *set_cookie;   /* optional Set-Cookie value */
    const char *location;     /* optional Location value (3xx) */
    const char *retry_after;  /* optional Retry-After value */
    const char *allow;        /* optional Allow value (405) */
    const char *content_disposition; /* optional Content-Disposition value */
} web_response_opts_t;

typedef uint32_t (*web_rng_fn)(void *ctx);

/* Optional data hooks installed by the port: diagnostics/storage summary,
 * the last saved survey and read-only storage file listing/download. The pure
 * core never calls the filesystem itself. */
typedef bool (*web_file_visit_fn)(web_file_dir_t dir, const char *name, uint32_t size,
                                  void *ctx);

typedef struct {
    void *ctx;
    void (*status_extra)(void *ctx, web_status_t *st); /* optional */
    void (*survey)(void *ctx, web_survey_t *out);      /* optional; fills ctx->survey */
    web_store_status_t (*list)(void *ctx, web_file_dir_t dir, web_file_visit_fn visit,
                               void *vctx); /* optional */
    web_store_status_t (*read)(void *ctx, web_file_dir_t dir, const char *name, char *buf,
                               size_t cap, size_t *out_len); /* optional */
} web_http_services_t;

typedef struct {
    char password[WEB_HTTP_PASSWORD_MAX + 1u];
    web_rng_fn rng;
    void *rng_ctx;
    char session_token[WEB_HTTP_TOKEN_LEN];
    char session_csrf[WEB_HTTP_TOKEN_LEN];
    char anon_csrf[WEB_HTTP_TOKEN_LEN];
    uint32_t fails;
    uint64_t lock_until_ms;
    bool locked;
    uint32_t requests;
    uint32_t rejects;
    uint16_t last_status;
    uint64_t last_request_ms;
    const web_http_services_t *services;
    web_survey_t survey;                  /* last read by web_http_handle() */
    web_file_entry_t files[WEB_HTTP_FILES_MAX];
    uint16_t file_count;
} web_http_ctx_t;

/*
 * Parse raw request bytes into out (zeroed first). Returns WEB_PARSE_OK when
 * the full request (header block + declared body) is present, INCOMPLETE
 * while more bytes are needed, or an error status mapped to HTTP 400/413/431
 * by web_http_handle(). Non-mutating; body points into raw.
 */
web_parse_status_t web_http_parse(const char *raw, size_t len, web_request_t *out);

/* Route table lookup for (method, decoded path). */
web_route_status_t web_route_lookup(web_method_t method, const char *path,
                                    web_handler_t *out);

/*
 * Initialise the auth state with the single shared password and an RNG
 * callback (the port passes esp_fill_random; tests pass a deterministic
 * stub). AKN_ERR_INVALID_ARG for NULL/empty/too-long password or NULL rng.
 * Generates the initial anonymous CSRF token.
 */
akn_err_t web_http_init(web_http_ctx_t *ctx, const char *password, web_rng_fn rng,
                        void *rng_ctx);

/* Install optional data hooks (NULL clears them). Not owned by ctx. */
void web_http_set_services(web_http_ctx_t *ctx, const web_http_services_t *services);

/* True when name is a whitelisted, path-free capture/log record name; *dir_out
 * (optional) receives its storage directory. Rejects slashes, "..", NUL,
 * absolute paths, leading dots, ".tmp", >32 chars and characters outside
 * [A-Za-z0-9._-]. */
bool web_file_name_valid(const char *name, web_file_dir_t *dir_out);
const char *web_file_dir_name(web_file_dir_t dir);

/*
 * Handle one complete request (raw/raw_len) at now_ms and build the complete
 * HTTP/1.1 response into out (NUL-terminated, at most cap-1 bytes) with the
 * security headers. Returns the response byte length (excluding NUL), or 0
 * for NULL arguments or when cap is too small. Updates ctx counters
 * (requests, rejects, last_status, last_request_ms). status may be NULL
 * (empty cards). Never logs or echoes password/cookie/token.
 */
size_t web_http_handle(web_http_ctx_t *ctx, uint64_t now_ms, const char *raw, size_t raw_len,
                       const web_status_t *status, char *out, size_t out_cap);

/*
 * Build a complete HTTP/1.1 response with the fixed security headers
 * (Cache-Control: no-store, X-Content-Type-Options: nosniff, X-Frame-Options:
 * DENY, CSP default-src 'none'; style-src 'unsafe-inline'), Content-Type,
 * Content-Length and the optional extra headers. Returns the byte length
 * (excluding NUL) or 0 when cap is too small or arguments are invalid.
 */
size_t web_response_build(char *out, size_t cap, int status, const char *body, size_t body_len,
                          const web_response_opts_t *opts);

/* HTML-escape & < > " ' ; JSON-escape quotes, backslash and control chars.
 * Both NUL-terminate and return the written length (truncated safely). */
size_t web_html_escape(const char *in, char *out, size_t cap);
size_t web_json_escape(const char *in, char *out, size_t cap);

/* Cookie lookup in a Cookie header value (name=value; ...). */
bool web_cookie_get(const char *header, const char *name, char *out, size_t cap);

/* Decode one query parameter (from req->query) or one application/
 * x-www-form-urlencoded field (from a POST body); '+' becomes a space and
 * %XX is decoded. Returns false when missing, malformed or too long. */
bool web_query_get(const web_request_t *req, const char *key, char *out, size_t cap);
bool web_form_get(const char *body, size_t len, const char *key, char *out, size_t cap);

/* Fill out[0..31] with lowercase hex from rng and NUL-terminate (out has
 * WEB_HTTP_TOKEN_LEN bytes). */
void web_token_generate(char out[WEB_HTTP_TOKEN_LEN], web_rng_fn rng, void *ctx);

/* Generate a 8-character passphrase from WEB_SECRET_ALPHABET (no I/O/0/1)
 * into out (cap >= WEB_SECRET_LEN + 1); web_secret_valid() checks one. */
akn_err_t web_secret_generate(char *out, size_t cap, web_rng_fn rng, void *ctx);
bool web_secret_valid(const char *secret);
