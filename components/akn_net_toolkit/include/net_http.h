/*
 * net_http.h — pure bounded HTTP/1.1 client core for the Network Toolkit
 * (TASKS.md AKN-0017, ADR-0066): URL/host:port parsing, GET/HEAD request
 * building, response status/header parsing with a bounded body preview,
 * simple Content-Length and chunked decoding and error classification.
 * No ESP-IDF, lwIP or mbedTLS headers; host-testable.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define NET_HTTP_HOST_MAX         128u
#define NET_HTTP_PATH_MAX         192u
#define NET_HTTP_REQ_MAX          512u
#define NET_HTTP_MAX_HEADERS      12u
#define NET_HTTP_HEADER_LINE_MAX  128u
#define NET_HTTP_PREVIEW_MAX      512u
#define NET_HTTP_STATUS_REASON_MAX 48u
#define NET_HTTP_MAX_CHUNKS       256u
/* Raw receive bound: header scan area + preview + chunk-size overhead. */
#define NET_HTTP_RECV_MAX         (3072u + NET_HTTP_PREVIEW_MAX + 256u)

typedef enum {
    NET_HTTP_METHOD_GET = 0,
    NET_HTTP_METHOD_HEAD,
} net_http_method_t;

typedef enum {
    NET_HTTP_ERR_NONE = 0,
    NET_HTTP_ERR_DNS,
    NET_HTTP_ERR_CONNECT,
    NET_HTTP_ERR_TIMEOUT,
    NET_HTTP_ERR_TLS,
    NET_HTTP_ERR_MALFORMED,
    NET_HTTP_ERR_STOPPED,
    NET_HTTP_ERR_NO_CONN,
    NET_HTTP_ERR_IO,
} net_http_error_t;

typedef struct {
    bool tls;
    net_http_method_t method;
    char host[NET_HTTP_HOST_MAX]; /* hostname or dotted IPv4 */
    uint16_t port;
    char path[NET_HTTP_PATH_MAX]; /* always starts with '/' */
} net_http_request_t;

typedef struct {
    uint16_t status; /* 0 when malformed / absent */
    char reason[NET_HTTP_STATUS_REASON_MAX];
    bool http10;
    char headers[NET_HTTP_MAX_HEADERS][NET_HTTP_HEADER_LINE_MAX];
    uint8_t header_count;
    bool headers_truncated;
    bool has_content_length;
    uint32_t content_length;
    bool chunked;
    bool body_binary;
    bool body_complete;         /* framing complete (content-length met / chunk 0 / EOF) */
    bool body_preview_only;     /* body longer than the stored preview */
    bool chunked_preview_only;  /* chunked body not fully decoded (honest limit) */
    uint32_t body_bytes;        /* decoded body bytes seen (or expected Content-Length when incomplete) */
    uint32_t body_len;          /* bytes stored in body[] (<= NET_HTTP_PREVIEW_MAX) */
    uint8_t body[NET_HTTP_PREVIEW_MAX];
} net_http_response_t;

/*
 * Parse an operator URL or bare host:
 *   [http://|https://]host[:port][/path]
 * Default scheme is http, default port 80/443 by scheme, default path "/".
 * Rejects whitespace/control bytes, unsupported schemes (any other "://"),
 * IPv6 literals, empty/overlong hosts, bad labels, port 0/outside 1..65535.
 */
akn_err_t net_http_parse_url(const char *input, net_http_request_t *out);

/*
 * Parse "host" or "host:port" (no scheme, no path). default_port is used
 * when no ':' is present (must be 1..65535). Writes the host to host[cap]
 * and the port to *port.
 */
akn_err_t net_http_parse_host_port(const char *input, char *host, size_t host_cap,
                                   uint16_t default_port, uint16_t *port);

/*
 * Build a bounded GET/HEAD request:
 *   <METHOD> <path> HTTP/1.1
 *   Host: <host>[:<port> when non-default]
 *   User-Agent: AKN-ONE/1
 *   Accept: any
 *   Connection: close
 * Writes at most cap-1 bytes plus NUL and sets *len (may be NULL).
 * AKN_ERR_INVALID_ARG for bad fields/CR/LF injection; AKN_ERR_NO_SPACE when
 * cap is too small.
 */
akn_err_t net_http_build_request(const net_http_request_t *req, char *out, size_t cap,
                                 size_t *len);

/*
 * Parse a bounded HTTP response buffer. `head_request` suppresses body
 * parsing (HEAD). `eof` says the connection closed at the end of the buffer
 * (needed to call an unframed body complete). Malformed status line/headers
 * or a bad chunk line return AKN_ERR_INVALID_ARG; a truncated-but-valid
 * response returns AKN_OK with body_complete/body_preview_only flags set.
 * At most NET_HTTP_PREVIEW_MAX body bytes are stored in out->body; binary
 * bytes (control bytes other than TAB/CR/LF) set body_binary.
 */
akn_err_t net_http_parse_response(const uint8_t *data, size_t len, bool head_request, bool eof,
                                  net_http_response_t *out);

/* "HTTP 200 OK" / "HTTP 204" (AKN_ERR_INVALID_ARG when status == 0). */
akn_err_t net_http_format_status(const net_http_response_t *r, char *out, size_t n);
/* One stored header line (already bounded); NO_SPACE when n is too small. */
akn_err_t net_http_format_header(const net_http_response_t *r, size_t index, char *out,
                                 size_t n);
/*
 * Honest summary line for the body: "body 12 B", "body 12 B (preview 4 B)",
 * "binary body 40 B", "chunked (preview only) 12 B", "body 4/12 B
 * (incomplete)", "body 0 B (HEAD)".
 */
akn_err_t net_http_format_body_summary(const net_http_response_t *r, bool head_request,
                                       char *out, size_t n);

/* "none", "dns", "connect", "timeout", "tls", "http malformed", "stopped",
 * "not connected", "i/o error". */
const char *net_http_error_str(net_http_error_t err);
