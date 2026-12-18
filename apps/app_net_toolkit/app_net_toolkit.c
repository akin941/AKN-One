/*
 * app_net_toolkit.c — Net: Toolkit (TASKS.md AKN-0016/AKN-0017, ADR-0065,
 * ADR-0066, SECURITY_SCOPE §3.2/§8). Station-only network discovery on local
 * authorised networks: operator SSID/password entry, an explicit
 * confirmation naming the SSID and stating the single-radio limit, visible
 * connect state/errors/IP and a clean radio-idle disconnect; then ping sweep
 * (bounded /24, 45 s), ARP table view, bounded TCP port scan (<= 1024 ports,
 * 300 ms connect timeout, 60 s cap), DNS A/AAAA/PTR lookup (UDP/53, 3 s
 * timeout), bounded HTTP GET/HEAD (status/headers/preview, 5 s connect and
 * read timeouts, stop), TLS certificate inspection (subject/issuer/validity/
 * SAN/key/chain, verification off and honestly labelled "verify: not
 * verified (inspection)", no trust changes), a pure subnet calculator and
 * result saving to captures/net_NNNN.txt (docs/net-format.md).
 *
 * Every scan runs on the app worker with counters and a stop path; leaving
 * the app closes the station (radio idle). Identifiers, SSID, password and
 * results are drawn on screen and saved only to the user's storage: console
 * logs carry counts, types and state labels, never an SSID, password, IP,
 * MAC or name.
 */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_attr.h"
#include "akn_app.h"
#include "akn_buzzer.h"
#include "akn_event.h"
#include "akn_hal.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_storage.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "akn_net_toolkit_port.h"
#include "gfx_font.h"
#include "net_conn.h"
#include "net_dns_codec.h"
#include "net_fmt.h"
#include "net_http.h"
#include "net_portscan.h"
#include "net_report.h"
#include "net_subnet.h"
#include "net_tls_fmt.h"
#include "ui_dialog.h"
#include "nettool_tick.h"

#define NOTE_DONE 500 /* AKN_APP_REQ_NOTIFY arg: a scan/lookup worker finished */

#define NET_PING_TIMEOUT_MS    200u
#define NET_PING_DURATION_US   (45ULL * 1000000ULL)
#define NET_PORT_TIMEOUT_MS    300u
#define NET_PORT_DURATION_US   (60ULL * 1000000ULL)
#define NET_DNS_TIMEOUT_MS     3000u
#define NET_HTTP_CONNECT_TIMEOUT_MS 5000u
#define NET_HTTP_READ_TIMEOUT_MS    5000u
#define NET_REPORT_CAP         4096u
#define NET_DIALOG_MSG_MAX     160u
#define NET_UI_LINE_MAX        48u
#define NET_HTTP_LINES_MAX     64u
#define NET_TLS_LINES_MAX      24u
#define NET_EDIT_CAP           128u

#define LIST_MAX_ROWS 14u

#define ALPHA_SSID "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_."
#define ALPHA_PASS "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.@!#$%*+"
#define ALPHA_IP   "0123456789./"
#define ALPHA_PORT "0123456789-"
#define ALPHA_DNS  "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._"
#define ALPHA_URL  "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~:/?=&%+,;@"

typedef enum {
    MODE_CONNECT = 0,
    MODE_EDIT,
    MODE_CONNECTING,
    MODE_TOOLS,
    MODE_PING_SETUP,
    MODE_PING_RUN,
    MODE_PING_RESULT,
    MODE_ARP,
    MODE_PORT_SETUP,
    MODE_PORT_RUN,
    MODE_PORT_RESULT,
    MODE_DNS_SETUP,
    MODE_DNS_RUN,
    MODE_DNS_RESULT,
    MODE_HTTP_SETUP,
    MODE_HTTP_RUN,
    MODE_HTTP_RESULT,
    MODE_TLS_SETUP,
    MODE_TLS_RUN,
    MODE_TLS_RESULT,
    MODE_SUBNET,
} app_mode_t;

typedef enum {
    EDIT_NONE = 0,
    EDIT_SSID,
    EDIT_PASS,
    EDIT_CIDR,
    EDIT_IP,
    EDIT_PORTS,
    EDIT_DNS,
    EDIT_CALC_IP,
    EDIT_CALC_MASK,
    EDIT_HTTP_URL,
    EDIT_TLS_HOST,
} edit_field_t;

enum {
    CONN_ROW_SSID = 0,
    CONN_ROW_PASS,
    CONN_ROW_CONNECT,
    CONN_ROWS
};

enum {
    TOOL_ROW_STATUS = 0,
    TOOL_ROW_PING,
    TOOL_ROW_ARP,
    TOOL_ROW_PORT,
    TOOL_ROW_DNS,
    TOOL_ROW_HTTP,
    TOOL_ROW_TLS,
    TOOL_ROW_SUBNET,
    TOOL_ROW_SAVE,
    TOOL_ROW_DISCONNECT,
    TOOL_ROWS
};

enum { PING_ROW_SUBNET = 0, PING_ROW_START, PING_ROWS };
enum { PORT_ROW_TARGET = 0, PORT_ROW_PORTS, PORT_ROW_START, PORT_ROWS };
enum { DNS_ROW_NAME = 0, DNS_ROW_TYPE, DNS_ROW_LOOKUP, DNS_ROWS };
enum { HTTP_ROW_URL = 0, HTTP_ROW_METHOD, HTTP_ROW_SEND, HTTP_ROWS };
enum { TLS_ROW_HOST = 0, TLS_ROW_START, TLS_ROWS };

static akn_screen_t s_screen;
static app_mode_t s_mode;
static app_mode_t s_edit_origin;
static edit_field_t s_edit_field;

/* Operator fields (sample defaults; edited on screen only). */
static char s_ssid[NET_CONN_SSID_MAX + 1u] = "LabNet";
static char s_password[NET_CONN_PASSWORD_MAX + 1u];
static char s_cidr[24] = "192.168.1.0/24";
static char s_target_ip[16] = "192.168.1.1";
static char s_port_range[16] = "1-1024";
static char s_dns_name[64] = "example.com";
static char s_calc_ip[16] = "192.168.1.10";
static char s_calc_mask[20] = "255.255.255.0";
static net_dns_type_t s_dns_type = NET_DNS_A;
static char s_http_url[NET_HTTP_HOST_MAX + NET_HTTP_PATH_MAX + 16u] = "http://192.168.1.1/";
static net_http_method_t s_http_method = NET_HTTP_METHOD_GET;
static char s_tls_target[NET_HTTP_HOST_MAX + 8u] = "192.168.1.1:443";

/* Editor state. */
static EXT_RAM_BSS_ATTR char s_edit_buf[NET_EDIT_CAP];
static uint8_t s_edit_len;
static uint8_t s_edit_cursor;
static uint8_t s_edit_max;

/* Selection and error/status text. */
static size_t s_conn_row;
static size_t s_tools_row;
static size_t s_setup_row;
static size_t s_scroll;
static char s_err[44];
static char s_ip_str[16];
static bool s_connected;
static akn_net_ip_info_t s_ip_info;

/* Calculator state. */
static size_t s_calc_row;
static bool s_calc_valid;
static net_subnet_t s_calc;

/* Bounded scan state (worker writes counters, UI reads after NOTE_DONE). */
static EXT_RAM_BSS_ATTR uint32_t s_targets[NET_TOOLKIT_MAX_SWEEP_HOSTS];
static uint32_t s_target_count;
static EXT_RAM_BSS_ATTR uint16_t s_ports[NET_TOOLKIT_PORT_RANGE_MAX];
static uint32_t s_port_count;
static uint32_t s_port_host;
static net_subnet_t s_ping_subnet;
static EXT_RAM_BSS_ATTR net_sweep_result_t s_sweep_result;
static EXT_RAM_BSS_ATTR net_portscan_result_t s_port_result;
static EXT_RAM_BSS_ATTR net_dns_response_t s_dns_resp;
static akn_err_t s_dns_err;
static net_dns_type_t s_dns_query_type;
static EXT_RAM_BSS_ATTR char s_dns_query_name[NET_DNS_MAX_NAME];
static bool s_job_stopped;
static atomic_bool s_cancel;
static atomic_uint s_prog_done;
static atomic_uint s_prog_total;
static atomic_uint s_prog_ok;
static atomic_uint s_prog_timeout;
static atomic_uint s_prog_scanned;
static atomic_uint s_prog_open;

/* ARP snapshot and saved report. */
static EXT_RAM_BSS_ATTR akn_net_arp_entry_t s_arp[AKN_NET_ARP_MAX];
static uint32_t s_arp_count;
static akn_err_t s_arp_err;
static EXT_RAM_BSS_ATTR net_report_t s_report;
static EXT_RAM_BSS_ATTR char s_report_text[NET_REPORT_CAP];

/* HTTP and TLS results (worker writes, UI reads after NOTE_DONE). */
static EXT_RAM_BSS_ATTR net_http_request_t s_http_request;
static EXT_RAM_BSS_ATTR akn_net_http_result_t s_http_result;
static bool s_http_stopped;
static EXT_RAM_BSS_ATTR char s_http_lines[NET_HTTP_LINES_MAX][NET_UI_LINE_MAX];
static size_t s_http_line_count;
static EXT_RAM_BSS_ATTR char s_tls_host[NET_HTTP_HOST_MAX];
static uint16_t s_tls_port = 443u;
static EXT_RAM_BSS_ATTR akn_net_tls_result_t s_tls_result;
static bool s_tls_stopped;
static EXT_RAM_BSS_ATTR char s_tls_lines[NET_TLS_LINES_MAX][NET_UI_LINE_MAX];
static size_t s_tls_line_count;
static EXT_RAM_BSS_ATTR char s_fmt_tmp[512];

static void build_http_lines(void);
static void build_tls_lines(void);
static void preview(char *out, size_t n, const char *src, size_t max_chars);

/* ---- small helpers ----------------------------------------------------------------------- */

static bool calc_update(void);

static void invalidate_all(void)
{
    akn_ui_invalidate(&s_screen, akn_ui_content_rect());
}

static void set_err(const char *text)
{
    (void)snprintf(s_err, sizeof s_err, "%s", text != NULL ? text : "");
}

static const char *net_err_text(akn_net_error_t err)
{
    switch (err) {
        case AKN_NET_ERR_NONE:
            return "none";
        case AKN_NET_ERR_WRONG_PASSWORD:
            return "wrong password";
        case AKN_NET_ERR_NO_AP:
            return "no AP";
        case AKN_NET_ERR_TIMEOUT:
            return "timeout";
        case AKN_NET_ERR_FAILED:
            return "failed";
        case AKN_NET_ERR_BAD_CONFIG:
            return "bad config";
    }
    return "failed";
}

static void fit_cols(char *text, size_t cols)
{
    size_t n = strlen(text);
    if (n > cols) {
        text[cols] = '\0';
    }
}

static void publish_done(void)
{
    akn_event_t e = {.type = AKN_EVT_APP_REQUEST};
    e.app.id = AKN_APP_REQ_NOTIFY;
    e.app.arg = NOTE_DONE;
    (void)akn_event_publish(&e);
}

static void draw_row(gfx_surface_t *s, size_t row, const char *label, const char *value,
                     bool selected)
{
    gfx_rect_t c = akn_ui_content_rect();
    int16_t y = (int16_t)(AKN_THEME_STATUSBAR_H + (int16_t)row * AKN_THEME_ROW_H);
    uint16_t bg = selected ? AKN_THEME_SEL_BG : AKN_THEME_BG;
    uint16_t fg = selected ? AKN_THEME_SEL_FG : AKN_THEME_FG;
    if (selected) {
        gfx_fill(s, (gfx_rect_t){0, y, c.w, AKN_THEME_ROW_H}, bg);
    }
    int16_t ty = (int16_t)(y + AKN_THEME_ROW_TEXT_Y);
    (void)gfx_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X, ty, label, fg, bg, true);
    if (value != NULL) {
        int16_t vx = (int16_t)(c.w - AKN_THEME_TEXT_X - gfx_text_width(&gfx_font_mono16, value));
        if (vx < AKN_THEME_TEXT_X) {
            vx = AKN_THEME_TEXT_X;
        }
        (void)gfx_text(s, &gfx_font_mono16, vx, ty, value, fg, bg, true);
    }
}

static void draw_footer(gfx_surface_t *s, const char *line1, const char *line2)
{
    gfx_rect_t c = akn_ui_content_rect();
    int16_t y2 = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    int16_t y1 = (int16_t)(y2 - 12);
    if (line1 != NULL) {
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y1, line1, AKN_THEME_FG,
                       AKN_THEME_BG, true);
    }
    if (line2 != NULL) {
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y2, line2, AKN_THEME_FG,
                       AKN_THEME_BG, true);
    }
}

static void draw_list_header(gfx_surface_t *s, const char *title, const char *status)
{
    gfx_rect_t c = akn_ui_content_rect();
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, (int16_t)(c.y + 4), title,
                   AKN_THEME_ACCENT, AKN_THEME_BG, true);
    char line[44];
    (void)snprintf(line, sizeof line, "%s", status != NULL ? status : "");
    fit_cols(line, 36u);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, (int16_t)(c.y + 16), line, AKN_THEME_FG,
                   AKN_THEME_BG, true);
}

static void draw_list_line(gfx_surface_t *s, size_t row, const char *text)
{
    gfx_rect_t c = akn_ui_content_rect();
    int16_t y = (int16_t)(c.y + 32 + (int16_t)row * 12);
    char line[48];
    (void)snprintf(line, sizeof line, "%s", text);
    fit_cols(line, 36u);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y, line, AKN_THEME_FG, AKN_THEME_BG,
                   true);
}

static size_t max_scroll(size_t count)
{
    return count > LIST_MAX_ROWS ? count - LIST_MAX_ROWS : 0u;
}

static void scroll_move(int dir, size_t count)
{
    size_t max = max_scroll(count);
    if (dir > 0) {
        if (s_scroll < max) {
            s_scroll++;
        }
    } else if (s_scroll > 0u) {
        s_scroll--;
    }
}

/* The tools list can exceed the 8 rows a 240 px panel shows above the footer. */
static size_t tools_visible_rows(void)
{
    gfx_rect_t c = akn_ui_content_rect();
    int32_t avail = (int32_t)c.h - 24;
    if (avail < AKN_THEME_ROW_H) {
        return 1u;
    }
    size_t n = (size_t)(avail / AKN_THEME_ROW_H);
    return n > TOOL_ROWS ? TOOL_ROWS : n;
}

static void tools_ensure_visible(void)
{
    size_t vis = tools_visible_rows();
    if (s_tools_row < s_scroll) {
        s_scroll = s_tools_row;
    } else if (s_tools_row >= s_scroll + vis) {
        s_scroll = s_tools_row - vis + 1u;
    }
    size_t max = TOOL_ROWS > vis ? TOOL_ROWS - vis : 0u;
    if (s_scroll > max) {
        s_scroll = max;
    }
}

/* ---- text editors ------------------------------------------------------------------------ */

static const char *field_alphabet(edit_field_t f)
{
    switch (f) {
        case EDIT_SSID:
            return ALPHA_SSID;
        case EDIT_PASS:
            return ALPHA_PASS;
        case EDIT_CIDR:
        case EDIT_IP:
        case EDIT_CALC_IP:
        case EDIT_CALC_MASK:
            return ALPHA_IP;
        case EDIT_PORTS:
            return ALPHA_PORT;
        case EDIT_DNS:
            return ALPHA_DNS;
        case EDIT_HTTP_URL:
        case EDIT_TLS_HOST:
            return ALPHA_URL;
        case EDIT_NONE:
            break;
    }
    return ALPHA_SSID;
}

static char *field_buf(edit_field_t f, size_t *cap)
{
    switch (f) {
        case EDIT_SSID:
            *cap = NET_CONN_SSID_MAX;
            return s_ssid;
        case EDIT_PASS:
            *cap = NET_CONN_PASSWORD_MAX;
            return s_password;
        case EDIT_CIDR:
            *cap = sizeof s_cidr - 1u;
            return s_cidr;
        case EDIT_IP:
            *cap = sizeof s_target_ip - 1u;
            return s_target_ip;
        case EDIT_PORTS:
            *cap = sizeof s_port_range - 1u;
            return s_port_range;
        case EDIT_DNS:
            *cap = sizeof s_dns_name - 1u;
            return s_dns_name;
        case EDIT_CALC_IP:
            *cap = sizeof s_calc_ip - 1u;
            return s_calc_ip;
        case EDIT_CALC_MASK:
            *cap = sizeof s_calc_mask - 1u;
            return s_calc_mask;
        case EDIT_HTTP_URL:
            *cap = sizeof s_http_url - 1u;
            return s_http_url;
        case EDIT_TLS_HOST:
            *cap = sizeof s_tls_target - 1u;
            return s_tls_target;
        case EDIT_NONE:
            break;
    }
    *cap = 0u;
    return s_ssid;
}

static const char *field_title(edit_field_t f)
{
    switch (f) {
        case EDIT_SSID:
            return "SSID (1-32)";
        case EDIT_PASS:
            return "Password (0=open)";
        case EDIT_CIDR:
            return "Subnet CIDR";
        case EDIT_IP:
            return "Target IP";
        case EDIT_PORTS:
            return "Ports (a-b)";
        case EDIT_DNS:
            return "DNS name / IPv4";
        case EDIT_CALC_IP:
            return "Subnet address";
        case EDIT_CALC_MASK:
            return "Mask or prefix";
        case EDIT_HTTP_URL:
            return "URL / host";
        case EDIT_TLS_HOST:
            return "Host or host:port";
        case EDIT_NONE:
            break;
    }
    return "";
}

static const char *field_token(edit_field_t f)
{
    switch (f) {
        case EDIT_SSID:
            return "ssid";
        case EDIT_PASS:
            return "password";
        case EDIT_CIDR:
            return "cidr";
        case EDIT_IP:
            return "target";
        case EDIT_PORTS:
            return "ports";
        case EDIT_DNS:
            return "dns";
        case EDIT_CALC_IP:
            return "calc ip";
        case EDIT_CALC_MASK:
            return "calc mask";
        case EDIT_HTTP_URL:
            return "http url";
        case EDIT_TLS_HOST:
            return "tls host";
        case EDIT_NONE:
            break;
    }
    return "field";
}

static void editor_open(edit_field_t field, app_mode_t origin)
{
    size_t cap = 0u;
    char *buf = field_buf(field, &cap);
    size_t len = strlen(buf);
    if (len > cap) {
        len = cap;
    }
    if (len >= sizeof s_edit_buf) {
        len = sizeof s_edit_buf - 1u;
    }
    memcpy(s_edit_buf, buf, len);
    s_edit_buf[len] = '\0';
    s_edit_len = (uint8_t)len;
    s_edit_cursor = (uint8_t)len;
    s_edit_max = (uint8_t)(cap < sizeof s_edit_buf - 1u ? cap : sizeof s_edit_buf - 1u);
    s_edit_field = field;
    s_edit_origin = origin;
    s_mode = MODE_EDIT;
    AKN_LOGI("nettool", "edit %s", field_token(field));
    invalidate_all();
}

static int alphabet_index(const char *alpha, char c)
{
    size_t n = strlen(alpha);
    for (size_t i = 0u; i < n; i++) {
        if (alpha[i] == c) {
            return (int)i;
        }
    }
    return -1;
}

static bool editor_adjust(int dir)
{
    const char *alpha = field_alphabet(s_edit_field);
    size_t alen = strlen(alpha);
    if (s_edit_cursor < s_edit_len) {
        int idx = alphabet_index(alpha, s_edit_buf[s_edit_cursor]);
        size_t base = idx < 0 ? 0u : (size_t)idx;
        size_t next = dir > 0 ? (base + 1u) % alen : (base + alen - 1u) % alen;
        s_edit_buf[s_edit_cursor] = alpha[next];
        return true;
    }
    if (s_edit_len >= s_edit_max) {
        return false;
    }
    s_edit_buf[s_edit_len++] = alpha[0];
    s_edit_buf[s_edit_len] = '\0';
    s_edit_cursor = (uint8_t)(s_edit_len - 1u);
    return true;
}

static bool editor_ok(void)
{
    if (s_edit_cursor < s_edit_len) {
        memmove(&s_edit_buf[s_edit_cursor], &s_edit_buf[s_edit_cursor + 1u],
                (size_t)(s_edit_len - s_edit_cursor - 1u));
        s_edit_len--;
        s_edit_buf[s_edit_len] = '\0';
        if (s_edit_cursor > s_edit_len) {
            s_edit_cursor = s_edit_len;
        }
        return true;
    }
    if (s_edit_len >= s_edit_max) {
        return false;
    }
    const char *alpha = field_alphabet(s_edit_field);
    s_edit_buf[s_edit_len++] = alpha[0];
    s_edit_buf[s_edit_len] = '\0';
    s_edit_cursor = (uint8_t)(s_edit_len - 1u);
    return true;
}

static void editor_display(char *out, size_t n)
{
    size_t start = s_edit_cursor > 10u ? (size_t)s_edit_cursor - 10u : 0u;
    size_t stop = start + 16u;
    if (stop > s_edit_len) {
        stop = s_edit_len;
    }
    size_t o = 0u;
    for (size_t i = start; i < stop && o + 4u < n; i++) {
        char c = s_edit_buf[i];
        if (c < 0x20u || c > 0x7Eu) {
            c = '.';
        }
        if (i == s_edit_cursor) {
            out[o++] = '[';
            out[o++] = c;
            out[o++] = ']';
        } else {
            out[o++] = c;
        }
    }
    if (s_edit_cursor == s_edit_len && o + 4u < n) {
        out[o++] = '[';
        out[o++] = '_';
        out[o++] = ']';
    }
    out[o] = '\0';
}

static void editor_finish(void)
{
    s_edit_buf[s_edit_len] = '\0';
    size_t cap = 0u;
    char *buf = field_buf(s_edit_field, &cap);
    size_t len = s_edit_len;
    if (len > cap) {
        len = cap;
    }
    memcpy(buf, s_edit_buf, len);
    buf[len] = '\0';
    AKN_LOGI("nettool", "%s len=%u", field_token(s_edit_field), (unsigned)s_edit_len);
    s_mode = s_edit_origin;
    s_edit_field = EDIT_NONE;
    invalidate_all();
    akn_buzzer_click();
}

static void editor_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    char line[64];
    char disp[64];
    (void)snprintf(line, sizeof line, "%s", field_title(s_edit_field));
    fit_cols(line, 26u);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_ACCENT, AKN_THEME_BG, true);
    y = (int16_t)(y + 14);
    editor_display(disp, sizeof disp);
    (void)gfx_text(s, &gfx_font_mono10, x, y, disp, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 16);
    (void)snprintf(line, sizeof line, "len %u/%u", (unsigned)s_edit_len, (unsigned)s_edit_max);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 16);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "L/R move U/D char", AKN_THEME_FG, AKN_THEME_BG,
                   true);
    y = (int16_t)(y + 12);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "OK add/del", AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "BACK save", AKN_THEME_FG, AKN_THEME_BG, true);
}

/* ---- connection flow --------------------------------------------------------------------- */

static void connect_confirm_done(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("nettool", "connect cancelled");
        invalidate_all();
        return;
    }
    akn_err_t e = akn_net_open(s_ssid, s_password);
    if (e != AKN_OK) {
        set_err("connect refused");
        AKN_LOGW("nettool", "connect refused: %s", akn_err_str(e));
        invalidate_all();
        return;
    }
    s_err[0] = '\0';
    s_mode = MODE_CONNECTING;
    AKN_LOGI("nettool", "connecting");
    invalidate_all();
}

static void connect_request(void)
{
    if (net_conn_validate_ssid(s_ssid, strlen(s_ssid)) != AKN_OK) {
        set_err("bad SSID");
        AKN_LOGW("nettool", "connect refused: bad SSID");
        return;
    }
    if (net_conn_validate_password(s_password) != AKN_OK) {
        set_err("password 8-63 or open");
        AKN_LOGW("nettool", "connect refused: password 8-63 or open");
        return;
    }
    char msg[NET_DIALOG_MSG_MAX];
    (void)snprintf(msg, sizeof msg,
                   "connect to %s\nsingle radio: STA only - Wi-Fi attack apps cannot run at the "
                   "same time",
                   s_ssid);
    if (akn_ui_dialog_confirm("Connect Wi-Fi", msg, connect_confirm_done, NULL) != AKN_OK) {
        set_err("dialog busy");
        AKN_LOGW("nettool", "connect refused: dialog busy");
    }
}

static void enter_subnet(void)
{
    if (s_connected) {
        (void)snprintf(s_calc_ip, sizeof s_calc_ip, "%s", s_ip_str);
        uint32_t mask = s_ip_info.prefix == 0u ? 0u
                                               : (0xFFFFFFFFu << (32u - s_ip_info.prefix));
        uint8_t a = (uint8_t)((mask >> 24) & 0xFFu);
        uint8_t b = (uint8_t)((mask >> 16) & 0xFFu);
        uint8_t c = (uint8_t)((mask >> 8) & 0xFFu);
        uint8_t d = (uint8_t)(mask & 0xFFu);
        (void)snprintf(s_calc_mask, sizeof s_calc_mask, "%u.%u.%u.%u", (unsigned)a,
                       (unsigned)b, (unsigned)c, (unsigned)d);
    }
    s_calc_row = 0u;
    s_err[0] = '\0';
    s_mode = MODE_SUBNET;
    (void)calc_update();
    invalidate_all();
}

static void poll_connect(void)
{
    akn_net_state_t st = akn_net_state();
    if (st == AKN_NET_STATE_CONNECTED) {
        akn_net_ip_info_t info;
        if (akn_net_ip_info(&info) == AKN_OK) {
            s_ip_info = info;
            (void)net_ipv4_format(info.ip, s_ip_str, sizeof s_ip_str);
            s_report.has_local = true;
            s_report.local_ip = info.ip;
            net_subnet_t sub;
            uint8_t prefix = info.prefix <= 32u ? info.prefix : 24u;
            if (net_subnet_from_ip_prefix(info.ip, prefix, &sub) == AKN_OK) {
                char net[16];
                if (net_ipv4_format(sub.network, net, sizeof net) == AKN_OK &&
                    prefix >= 24u) {
                    (void)snprintf(s_cidr, sizeof s_cidr, "%s/%u", net, (unsigned)prefix);
                }
            }
            if (info.gateway != 0u) {
                (void)net_ipv4_format(info.gateway, s_target_ip, sizeof s_target_ip);
            } else {
                (void)snprintf(s_target_ip, sizeof s_target_ip, "%s", s_ip_str);
            }
        }
        s_connected = true;
        s_err[0] = '\0';
        AKN_LOGI("nettool", "connected");
        s_mode = MODE_TOOLS;
        s_tools_row = 0u;
        s_scroll = 0u;
        invalidate_all();
        return;
    }
    if (st == AKN_NET_STATE_FAILED || st == AKN_NET_STATE_DISCONNECTED) {
        akn_net_error_t err = akn_net_error();
        const char *why = net_err_text(err);
        char text[32];
        (void)snprintf(text, sizeof text, "error: %s", why);
        set_err(text);
        AKN_LOGW("nettool", "connect failed: %s", why);
        akn_net_close();
        s_mode = MODE_CONNECT;
        invalidate_all();
    }
}

static void poll_connected(void)
{
    if (!s_connected) {
        return;
    }
    akn_net_state_t st = akn_net_state();
    if (st == AKN_NET_STATE_CONNECTED) {
        return;
    }
    akn_net_error_t err = akn_net_error();
    const char *why = net_err_text(err);
    if (st == AKN_NET_STATE_DISCONNECTED) {
        set_err("disconnected");
        AKN_LOGI("nettool", "disconnected");
    } else {
        set_err(why);
        AKN_LOGW("nettool", "connection lost: %s", why);
    }
    akn_net_close();
    s_connected = false;
    s_ip_str[0] = '\0';
    s_mode = MODE_CONNECT;
    invalidate_all();
}

static void disconnect_now(void)
{
    akn_net_close();
    s_connected = false;
    s_ip_str[0] = '\0';
    s_err[0] = '\0';
    AKN_LOGI("nettool", "disconnected");
    s_mode = MODE_CONNECT;
    s_conn_row = 0u;
    invalidate_all();
}

/* ---- jobs and workers -------------------------------------------------------------------- */

static bool worker_cancelled(void)
{
    return atomic_load(&s_cancel) || akn_app_worker_should_stop();
}

static void ping_worker(void *ctx)
{
    (void)ctx;
    uint64_t start = akn_hal_now_us();
    bool stopped = false;
    net_sweep_result_init(&s_sweep_result);
    atomic_store(&s_prog_done, 0u);
    atomic_store(&s_prog_ok, 0u);
    atomic_store(&s_prog_timeout, 0u);
    for (uint32_t i = 0u; i < s_target_count; i++) {
        if (worker_cancelled() ||
            (akn_hal_now_us() - start) >= (uint64_t)NET_PING_DURATION_US) {
            stopped = true;
            break;
        }
        uint32_t rtt = 0u;
        akn_err_t e = akn_net_ping(s_targets[i], NET_PING_TIMEOUT_MS, &rtt);
        s_sweep_result.probes++;
        if (e == AKN_OK) {
            (void)net_sweep_result_add(&s_sweep_result, s_targets[i], rtt);
            atomic_fetch_add(&s_prog_ok, 1u);
        } else if (e == AKN_ERR_TIMEOUT) {
            s_sweep_result.timeouts++;
            atomic_fetch_add(&s_prog_timeout, 1u);
        } else {
            s_sweep_result.errors++;
        }
        atomic_store(&s_prog_done, s_sweep_result.probes);
    }
    s_job_stopped = stopped;
    publish_done();
}

static void port_worker(void *ctx)
{
    (void)ctx;
    uint64_t start = akn_hal_now_us();
    bool stopped = false;
    net_portscan_result_init(&s_port_result);
    atomic_store(&s_prog_scanned, 0u);
    atomic_store(&s_prog_open, 0u);
    for (uint32_t i = 0u; i < s_port_count; i++) {
        if (worker_cancelled() ||
            (akn_hal_now_us() - start) >= (uint64_t)NET_PORT_DURATION_US) {
            stopped = true;
            break;
        }
        bool open = false;
        akn_err_t e = akn_net_tcp_connect(s_port_host, s_ports[i], NET_PORT_TIMEOUT_MS, &open);
        net_port_outcome_t outcome;
        if (e == AKN_OK) {
            outcome = open ? NET_PORT_OPEN : NET_PORT_CLOSED;
        } else if (e == AKN_ERR_TIMEOUT) {
            outcome = NET_PORT_TIMEOUT;
        } else {
            outcome = NET_PORT_ERROR;
        }
        (void)net_portscan_result_record(&s_port_result, s_port_host, s_ports[i], outcome);
        atomic_store(&s_prog_scanned, s_port_result.scanned);
        atomic_store(&s_prog_open, s_port_result.open);
    }
    s_job_stopped = stopped;
    publish_done();
}

static void dns_worker(void *ctx)
{
    (void)ctx;
    s_dns_err = AKN_OK;
    s_job_stopped = false;
    if (worker_cancelled()) {
        s_job_stopped = true;
        publish_done();
        return;
    }
    memset(&s_dns_resp, 0, sizeof s_dns_resp);
    s_dns_err = akn_net_dns_lookup(s_dns_query_name, s_dns_query_type, NET_DNS_TIMEOUT_MS,
                                   &s_dns_resp);
    publish_done();
}

static bool worker_cancel_cb(void *ctx)
{
    (void)ctx;
    return worker_cancelled();
}

static void http_worker(void *ctx)
{
    (void)ctx;
    s_http_stopped = false;
    memset(&s_http_result, 0, sizeof s_http_result);
    if (worker_cancelled()) {
        s_http_stopped = true;
        s_http_result.error = NET_HTTP_ERR_STOPPED;
        publish_done();
        return;
    }
    akn_net_http_request_t req;
    memset(&req, 0, sizeof req);
    (void)snprintf(req.host, sizeof req.host, "%s", s_http_request.host);
    (void)snprintf(req.path, sizeof req.path, "%s", s_http_request.path);
    req.port = s_http_request.port;
    req.tls = s_http_request.tls;
    req.method = s_http_request.method;
    req.connect_timeout_ms = NET_HTTP_CONNECT_TIMEOUT_MS;
    req.read_timeout_ms = NET_HTTP_READ_TIMEOUT_MS;
    req.dns_timeout_ms = NET_DNS_TIMEOUT_MS;
    akn_err_t e = akn_net_http_request(&req, worker_cancel_cb, NULL, &s_http_result);
    if (e != AKN_OK && s_http_result.error == NET_HTTP_ERR_NONE) {
        s_http_result.error = NET_HTTP_ERR_IO;
    }
    if (s_http_result.error == NET_HTTP_ERR_STOPPED) {
        s_http_stopped = true;
    }
    publish_done();
}

static void tls_worker(void *ctx)
{
    (void)ctx;
    s_tls_stopped = false;
    memset(&s_tls_result, 0, sizeof s_tls_result);
    if (worker_cancelled()) {
        s_tls_stopped = true;
        s_tls_result.error = NET_HTTP_ERR_STOPPED;
        publish_done();
        return;
    }
    akn_net_tls_request_t req;
    memset(&req, 0, sizeof req);
    (void)snprintf(req.host, sizeof req.host, "%s", s_tls_host);
    req.port = s_tls_port;
    req.connect_timeout_ms = NET_HTTP_CONNECT_TIMEOUT_MS;
    req.read_timeout_ms = NET_HTTP_READ_TIMEOUT_MS;
    req.dns_timeout_ms = NET_DNS_TIMEOUT_MS;
    akn_err_t e = akn_net_tls_inspect(&req, worker_cancel_cb, NULL, &s_tls_result);
    if (e != AKN_OK && s_tls_result.error == NET_HTTP_ERR_NONE) {
        s_tls_result.error = NET_HTTP_ERR_IO;
    }
    if (s_tls_result.error == NET_HTTP_ERR_STOPPED) {
        s_tls_stopped = true;
    }
    publish_done();
}

static bool start_job(akn_app_worker_fn fn)
{
    atomic_store(&s_cancel, false);
    akn_err_t e = akn_app_worker_start(fn, NULL);
    if (e != AKN_OK) {
        set_err("worker busy");
        AKN_LOGW("nettool", "job refused: %s", akn_err_str(e));
        invalidate_all();
        return false;
    }
    return true;
}

static void start_ping(void)
{
    net_subnet_t sub;
    if (net_subnet_from_cidr(s_cidr, &sub) != AKN_OK) {
        set_err("bad CIDR");
        AKN_LOGW("nettool", "ping refused: bad CIDR");
        return;
    }
    net_sweep_plan_t plan;
    if (net_sweep_plan_init(&plan, &sub, NET_TOOLKIT_MAX_SWEEP_HOSTS) != AKN_OK) {
        set_err("max 254 hosts (/24)");
        AKN_LOGW("nettool", "ping refused: subnet larger than /24");
        return;
    }
    s_ping_subnet = sub;
    s_target_count = 0u;
    uint32_t ip = 0u;
    while (s_target_count < NET_TOOLKIT_MAX_SWEEP_HOSTS &&
           net_sweep_plan_next(&plan, &ip)) {
        s_targets[s_target_count++] = ip;
    }
    atomic_store(&s_prog_total, s_target_count);
    s_err[0] = '\0';
    AKN_LOGI("nettool", "ping start targets=%lu", (unsigned long)s_target_count);
    s_mode = MODE_PING_RUN;
    s_scroll = 0u;
    invalidate_all();
    if (!start_job(ping_worker)) {
        s_mode = MODE_PING_SETUP;
        invalidate_all();
    }
}

static void start_port_scan(void)
{
    uint32_t host = 0u;
    if (!net_ipv4_parse(s_target_ip, &host) || host == 0u) {
        set_err("bad IP");
        AKN_LOGW("nettool", "port refused: bad IP");
        return;
    }
    uint16_t first = 0u;
    uint16_t last = 0u;
    if (net_portscan_parse_range(s_port_range, &first, &last) != AKN_OK) {
        set_err("bad port range");
        AKN_LOGW("nettool", "port refused: bad port range");
        return;
    }
    net_portscan_plan_t plan;
    if (net_portscan_plan_init(&plan, host, first, last, NET_PORT_TIMEOUT_MS,
                               (uint16_t)NET_TOOLKIT_PORT_RANGE_MAX) != AKN_OK) {
        set_err("max 1024 ports");
        AKN_LOGW("nettool", "port refused: range over 1024");
        return;
    }
    s_port_host = host;
    s_port_count = 0u;
    uint16_t port = 0u;
    while (s_port_count < NET_TOOLKIT_PORT_RANGE_MAX && net_portscan_plan_next(&plan, &port)) {
        s_ports[s_port_count++] = port;
    }
    atomic_store(&s_prog_total, s_port_count);
    s_err[0] = '\0';
    AKN_LOGI("nettool", "port start ports=%lu", (unsigned long)s_port_count);
    s_mode = MODE_PORT_RUN;
    s_scroll = 0u;
    invalidate_all();
    if (!start_job(port_worker)) {
        s_mode = MODE_PORT_SETUP;
        invalidate_all();
    }
}

static void start_dns(void)
{
    char qname[NET_DNS_MAX_NAME];
    if (s_dns_type == NET_DNS_PTR) {
        uint32_t ip = 0u;
        if (net_ipv4_parse(s_dns_name, &ip)) {
            if (net_dns_ptr_name(ip, qname, sizeof qname) != AKN_OK) {
                set_err("bad PTR");
                AKN_LOGW("nettool", "dns refused: bad PTR");
                return;
            }
        } else if (strstr(s_dns_name, ".in-addr.arpa") != NULL) {
            (void)snprintf(qname, sizeof qname, "%s", s_dns_name);
        } else {
            set_err("PTR needs IPv4");
            AKN_LOGW("nettool", "dns refused: PTR needs IPv4");
            return;
        }
    } else {
        (void)snprintf(qname, sizeof qname, "%s", s_dns_name);
    }
    uint8_t qbuf[NET_DNS_MAX_MSG];
    size_t qlen = 0u;
    if (net_dns_build_query(qname, s_dns_type, 1u, qbuf, sizeof qbuf, &qlen) != AKN_OK) {
        set_err("bad name");
        AKN_LOGW("nettool", "dns refused: bad name");
        return;
    }
    (void)snprintf(s_dns_query_name, sizeof s_dns_query_name, "%s", qname);
    s_dns_query_type = s_dns_type;
    s_err[0] = '\0';
    AKN_LOGI("nettool", "dns start type=%s", net_dns_type_name(s_dns_type));
    s_mode = MODE_DNS_RUN;
    s_scroll = 0u;
    invalidate_all();
    if (!start_job(dns_worker)) {
        s_mode = MODE_DNS_SETUP;
        invalidate_all();
    }
}

static void cycle_http_method(void)
{
    s_http_method = s_http_method == NET_HTTP_METHOD_GET ? NET_HTTP_METHOD_HEAD
                                                         : NET_HTTP_METHOD_GET;
    AKN_LOGI("nettool", "http method=%s",
             s_http_method == NET_HTTP_METHOD_GET ? "GET" : "HEAD");
    invalidate_all();
    akn_buzzer_click();
}

static void http_confirm_done(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("nettool", "http cancelled");
        invalidate_all();
        return;
    }
    s_err[0] = '\0';
    s_mode = MODE_HTTP_RUN;
    s_scroll = 0u;
    AKN_LOGI("nettool", "http start method=%s",
             s_http_request.method == NET_HTTP_METHOD_GET ? "GET" : "HEAD");
    invalidate_all();
    if (!start_job(http_worker)) {
        s_mode = MODE_HTTP_SETUP;
        invalidate_all();
    }
}

static void start_http(void)
{
    net_http_request_t parsed;
    if (net_http_parse_url(s_http_url, &parsed) != AKN_OK) {
        set_err("bad URL");
        AKN_LOGW("nettool", "http refused: bad URL");
        invalidate_all();
        return;
    }
    parsed.method = s_http_method;
    char reqbuf[NET_HTTP_REQ_MAX];
    size_t reqlen = 0u;
    if (net_http_build_request(&parsed, reqbuf, sizeof reqbuf, &reqlen) != AKN_OK) {
        set_err("bad URL");
        AKN_LOGW("nettool", "http refused: bad URL");
        invalidate_all();
        return;
    }
    s_http_request = parsed;
    char target[72];
    preview(target, sizeof target, s_http_url, 60u);
    char msg[NET_DIALOG_MSG_MAX];
    (void)snprintf(msg, sizeof msg, "%s %s\nauthorised endpoints only",
                   s_http_method == NET_HTTP_METHOD_GET ? "GET" : "HEAD", target);
    if (akn_ui_dialog_confirm("HTTP request", msg, http_confirm_done, NULL) != AKN_OK) {
        set_err("dialog busy");
        AKN_LOGW("nettool", "http refused: dialog busy");
        invalidate_all();
    }
}

static void tls_confirm_done(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("nettool", "tls cancelled");
        invalidate_all();
        return;
    }
    s_err[0] = '\0';
    s_mode = MODE_TLS_RUN;
    s_scroll = 0u;
    AKN_LOGI("nettool", "tls start verify=inspection");
    invalidate_all();
    if (!start_job(tls_worker)) {
        s_mode = MODE_TLS_SETUP;
        invalidate_all();
    }
}

static void start_tls(void)
{
    char host[NET_HTTP_HOST_MAX];
    uint16_t port = 0u;
    if (net_http_parse_host_port(s_tls_target, host, sizeof host, 443u, &port) != AKN_OK) {
        set_err("bad host:port");
        AKN_LOGW("nettool", "tls refused: bad host:port");
        invalidate_all();
        return;
    }
    (void)snprintf(s_tls_host, sizeof s_tls_host, "%s", host);
    s_tls_port = port;
    (void)snprintf(s_fmt_tmp, sizeof s_fmt_tmp, "%s:%u", host, (unsigned)port);
    char target[72];
    preview(target, sizeof target, s_fmt_tmp, 54u);
    char msg[NET_DIALOG_MSG_MAX];
    (void)snprintf(msg, sizeof msg,
                   "inspect %s\ninspection: verification off\nauthorised endpoints only",
                   target);
    if (akn_ui_dialog_confirm("TLS inspect", msg, tls_confirm_done, NULL) != AKN_OK) {
        set_err("dialog busy");
        AKN_LOGW("nettool", "tls refused: dialog busy");
        invalidate_all();
    }
}

static void finish_job(void)
{
    if (s_mode == MODE_PING_RUN) {
        if (s_job_stopped) {
            AKN_LOGW("nettool", "ping stopped probed=%lu live=%lu",
                     (unsigned long)s_sweep_result.probes,
                     (unsigned long)s_sweep_result.live);
        } else {
            AKN_LOGI("nettool", "ping done probed=%lu live=%lu timeout=%lu",
                     (unsigned long)s_sweep_result.probes,
                     (unsigned long)s_sweep_result.live,
                     (unsigned long)s_sweep_result.timeouts);
        }
        s_report.has_ping = true;
        s_report.ping_subnet = s_ping_subnet;
        s_report.ping = s_sweep_result;
        s_mode = MODE_PING_RESULT;
        s_scroll = 0u;
        invalidate_all();
    } else if (s_mode == MODE_PORT_RUN) {
        if (s_job_stopped) {
            AKN_LOGW("nettool", "port stopped scanned=%lu open=%lu",
                     (unsigned long)s_port_result.scanned,
                     (unsigned long)s_port_result.open);
        } else {
            AKN_LOGI("nettool", "port done scanned=%lu open=%lu",
                     (unsigned long)s_port_result.scanned,
                     (unsigned long)s_port_result.open);
        }
        s_report.has_ports = true;
        s_report.port_host = s_port_host;
        s_report.ports = s_port_result;
        s_mode = MODE_PORT_RESULT;
        s_scroll = 0u;
        invalidate_all();
    } else if (s_mode == MODE_DNS_RUN) {
        if (s_job_stopped) {
            AKN_LOGW("nettool", "dns stopped");
        } else if (s_dns_err != AKN_OK) {
            AKN_LOGW("nettool", "dns failed: %s", akn_err_str(s_dns_err));
        } else {
            AKN_LOGI("nettool", "dns done type=%s answers=%u rcode=%s",
                     net_dns_type_name(s_dns_query_type),
                     (unsigned)s_dns_resp.answer_count,
                     net_dns_rcode_name(s_dns_resp.rcode));
        }
        s_report.has_dns = true;
        s_report.dns_type = s_dns_query_type;
        s_report.dns_ok = (s_dns_err == AKN_OK);
        s_report.dns_err = s_dns_err;
        s_report.dns = s_dns_resp;
        s_mode = MODE_DNS_RESULT;
        s_scroll = 0u;
        invalidate_all();
    } else if (s_mode == MODE_HTTP_RUN) {
        build_http_lines();
        if (s_http_stopped) {
            AKN_LOGW("nettool", "http stopped");
        } else if (s_http_result.error != NET_HTTP_ERR_NONE) {
            AKN_LOGW("nettool", "http failed: %s", net_http_error_str(s_http_result.error));
        } else {
            AKN_LOGI("nettool", "http done status=%u bytes=%lu",
                     (unsigned)s_http_result.response.status,
                     (unsigned long)s_http_result.response.body_bytes);
        }
        s_mode = MODE_HTTP_RESULT;
        s_scroll = 0u;
        invalidate_all();
    } else if (s_mode == MODE_TLS_RUN) {
        build_tls_lines();
        if (s_tls_stopped) {
            AKN_LOGW("nettool", "tls stopped");
        } else if (s_tls_result.error != NET_HTTP_ERR_NONE) {
            AKN_LOGW("nettool", "tls failed: %s", net_http_error_str(s_tls_result.error));
        } else {
            AKN_LOGI("nettool", "tls done chain=%u key=%s verify=inspection",
                     (unsigned)net_tls_chain_lines(&s_tls_result.info),
                     net_tls_key_type_str(s_tls_result.info.leaf.key_type));
        }
        s_mode = MODE_TLS_RESULT;
        s_scroll = 0u;
        invalidate_all();
    }
}

static bool report_scan(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    uint32_t *max = ctx;
    uint32_t num = 0u;
    if (net_report_parse_name(name, &num) && num > *max) {
        *max = num;
    }
    return true;
}

static void save_worker(void *ctx)
{
    (void)ctx;
    uint32_t max = 0u;
    akn_err_t e = akn_storage_list(AKN_DIR_CAPTURES, report_scan, &max);
    if (e != AKN_OK) {
        AKN_LOGW("nettool", "save failed: %s", akn_err_str(e));
        return;
    }
    char name[16];
    net_report_next_name(max, name, sizeof name);
    size_t len = 0u;
    e = net_report_format(&s_report, s_report_text, sizeof s_report_text, &len);
    if (e != AKN_OK) {
        AKN_LOGW("nettool", "save failed: %s", akn_err_str(e));
        return;
    }
    akn_file_t *f = NULL;
    e = akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_WRITE_ATOMIC, &f);
    if (e != AKN_OK) {
        AKN_LOGW("nettool", "save failed: %s", akn_err_str(e));
        return;
    }
    e = akn_storage_write(f, s_report_text, len);
    if (e != AKN_OK) {
        akn_storage_discard(f);
        AKN_LOGW("nettool", "save failed: %s", akn_err_str(e));
        return;
    }
    e = akn_storage_close(f);
    if (e != AKN_OK) {
        AKN_LOGW("nettool", "save failed: %s", akn_err_str(e));
        return;
    }
    AKN_LOGI("nettool", "saved %s", name);
}

static void save_results(void)
{
    if (!net_report_has_data(&s_report)) {
        AKN_LOGI("nettool", "save refused: nothing to save");
        return;
    }
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        if (state == AKN_STORAGE_EXPORTED) {
            AKN_LOGI("nettool", "save refused: storage busy: exported over USB");
        } else {
            AKN_LOGI("nettool", "save refused: %s", akn_storage_state_str(state));
        }
        return;
    }
    akn_err_t e = akn_app_worker_start(save_worker, NULL);
    if (e != AKN_OK) {
        AKN_LOGI("nettool", "save refused: %s", akn_err_str(e));
    }
}

/* ---- subnet calculator ------------------------------------------------------------------- */

static bool calc_update(void)
{
    uint32_t ip = 0u;
    if (!net_ipv4_parse(s_calc_ip, &ip)) {
        s_calc_valid = false;
        return false;
    }
    uint8_t prefix = 0u;
    uint32_t mask = 0u;
    if (!net_prefix_or_mask_parse(s_calc_mask, &prefix, &mask)) {
        s_calc_valid = false;
        return false;
    }
    if (net_subnet_from_ip_prefix(ip, prefix, &s_calc) != AKN_OK) {
        s_calc_valid = false;
        return false;
    }
    s_calc_valid = true;
    s_report.has_subnet = true;
    s_report.subnet = s_calc;
    return true;
}

/* ---- ARP view ---------------------------------------------------------------------------- */

static void enter_arp(void)
{
    size_t n = 0u;
    s_arp_err = akn_net_arp_table(s_arp, AKN_NET_ARP_MAX, &n);
    s_arp_count = (s_arp_err == AKN_OK) ? (uint32_t)n : 0u;
    if (s_arp_err == AKN_OK) {
        s_report.has_arp = true;
        s_report.arp_count = s_arp_count;
        memcpy(s_report.arp, s_arp, sizeof s_arp);
        AKN_LOGI("nettool", "arp entries=%lu", (unsigned long)s_arp_count);
    } else {
        AKN_LOGW("nettool", "arp failed: %s", akn_err_str(s_arp_err));
    }
    s_err[0] = '\0';
    s_mode = MODE_ARP;
    s_scroll = 0u;
    invalidate_all();
}

/* ---- previews ---------------------------------------------------------------------------- */

static void preview(char *out, size_t n, const char *src, size_t max_chars)
{
    if (n == 0u) {
        return;
    }
    size_t len = strlen(src);
    if (len <= max_chars) {
        (void)snprintf(out, n, "%s", src);
    } else if (max_chars > 2u) {
        (void)snprintf(out, n, "%.*s..", (int)(max_chars - 2u), src);
    } else {
        (void)snprintf(out, n, "%.*s", (int)max_chars, src);
    }
}

/* ---- HTTP / TLS result views ------------------------------------------------------------- */

static void ui_line_add(char (*lines)[NET_UI_LINE_MAX], size_t *count, size_t max,
                        const char *text)
{
    if (lines == NULL || count == NULL || text == NULL || *count >= max) {
        return;
    }
    char tmp[NET_UI_LINE_MAX];
    size_t o = 0u;
    for (const char *p = text; *p != '\0' && o + 1u < sizeof tmp; p++) {
        unsigned char c = (unsigned char)*p;
        tmp[o++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '.';
    }
    tmp[o] = '\0';
    fit_cols(tmp, 36u);
    (void)snprintf(lines[*count], NET_UI_LINE_MAX, "%s", tmp);
    (*count)++;
}

static void build_http_lines(void)
{
    s_http_line_count = 0u;
    if (s_http_stopped || s_http_result.error == NET_HTTP_ERR_STOPPED) {
        ui_line_add(s_http_lines, &s_http_line_count, NET_HTTP_LINES_MAX, "(stopped)");
        return;
    }
    if (s_http_result.error != NET_HTTP_ERR_NONE) {
        (void)snprintf(s_fmt_tmp, sizeof s_fmt_tmp, "failed: %s",
                       net_http_error_str(s_http_result.error));
        ui_line_add(s_http_lines, &s_http_line_count, NET_HTTP_LINES_MAX, s_fmt_tmp);
        return;
    }
    const net_http_response_t *r = &s_http_result.response;
    if (net_http_format_status(r, s_fmt_tmp, sizeof s_fmt_tmp) == AKN_OK) {
        ui_line_add(s_http_lines, &s_http_line_count, NET_HTTP_LINES_MAX, s_fmt_tmp);
    }
    if (s_http_request.tls &&
        net_tls_format_verify(false, s_fmt_tmp, sizeof s_fmt_tmp) == AKN_OK) {
        ui_line_add(s_http_lines, &s_http_line_count, NET_HTTP_LINES_MAX, s_fmt_tmp);
    }
    for (uint8_t i = 0u; i < r->header_count; i++) {
        if (net_http_format_header(r, i, s_fmt_tmp, sizeof s_fmt_tmp) == AKN_OK) {
            ui_line_add(s_http_lines, &s_http_line_count, NET_HTTP_LINES_MAX, s_fmt_tmp);
        }
    }
    bool head = s_http_request.method == NET_HTTP_METHOD_HEAD;
    if (net_http_format_body_summary(r, head, s_fmt_tmp, sizeof s_fmt_tmp) == AKN_OK) {
        ui_line_add(s_http_lines, &s_http_line_count, NET_HTTP_LINES_MAX, s_fmt_tmp);
    }
    if (head || r->body_binary) {
        if (r->body_binary) {
            ui_line_add(s_http_lines, &s_http_line_count, NET_HTTP_LINES_MAX,
                        "(binary preview hidden)");
        }
        return;
    }
    size_t i = 0u;
    while (i < r->body_len && s_http_line_count < NET_HTTP_LINES_MAX) {
        char chunk[NET_UI_LINE_MAX];
        size_t o = 0u;
        while (i < r->body_len && r->body[i] != '\n' && o + 1u < 38u) {
            unsigned char c = r->body[i++];
            if (c == '\r') {
                continue;
            }
            if (c == '\t') {
                c = ' ';
            }
            chunk[o++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '.';
        }
        if (i < r->body_len && r->body[i] == '\n') {
            i++;
        }
        chunk[o] = '\0';
        ui_line_add(s_http_lines, &s_http_line_count, NET_HTTP_LINES_MAX, chunk);
    }
}

static void build_tls_lines(void)
{
    s_tls_line_count = 0u;
    if (s_tls_stopped || s_tls_result.error == NET_HTTP_ERR_STOPPED) {
        ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, "(stopped)");
        return;
    }
    if (s_tls_result.error != NET_HTTP_ERR_NONE) {
        (void)snprintf(s_fmt_tmp, sizeof s_fmt_tmp, "failed: %s",
                       net_http_error_str(s_tls_result.error));
        ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, s_fmt_tmp);
        return;
    }
    const net_tls_info_t *info = &s_tls_result.info;
    time_t now_t = time(NULL);
    uint64_t now = now_t > 0 ? (uint64_t)now_t : 0u;
    if (net_tls_format_summary(info, now, s_fmt_tmp, sizeof s_fmt_tmp) == AKN_OK) {
        ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, s_fmt_tmp);
    }
    if (net_tls_format_subject(&info->leaf, s_fmt_tmp, sizeof s_fmt_tmp) == AKN_OK) {
        char line[NET_UI_LINE_MAX];
        (void)snprintf(line, sizeof line, "subject: %.27s", s_fmt_tmp);
        ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, line);
    }
    if (net_tls_format_issuer(&info->leaf, s_fmt_tmp, sizeof s_fmt_tmp) == AKN_OK) {
        char line[NET_UI_LINE_MAX];
        (void)snprintf(line, sizeof line, "issuer: %.27s", s_fmt_tmp);
        ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, line);
    }
    char t1[32];
    char t2[32];
    if (net_tls_format_time(&info->leaf.not_before, t1, sizeof t1) == AKN_OK &&
        net_tls_format_time(&info->leaf.not_after, t2, sizeof t2) == AKN_OK) {
        (void)snprintf(s_fmt_tmp, sizeof s_fmt_tmp, "valid %s .. %s", t1, t2);
        ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, s_fmt_tmp);
    } else {
        ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, "valid unknown");
    }
    (void)snprintf(s_fmt_tmp, sizeof s_fmt_tmp, "expiry: %s",
                   net_tls_validity_str(net_tls_check_validity(&info->leaf, now)));
    ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, s_fmt_tmp);
    if (net_tls_format_san(&info->leaf, s_fmt_tmp, sizeof s_fmt_tmp) == AKN_OK) {
        char line[NET_UI_LINE_MAX];
        (void)snprintf(line, sizeof line, "san: %.31s", s_fmt_tmp);
        ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, line);
    }
    if (net_tls_format_key(&info->leaf, s_fmt_tmp, sizeof s_fmt_tmp) == AKN_OK) {
        char line[NET_UI_LINE_MAX];
        (void)snprintf(line, sizeof line, "key: %.31s", s_fmt_tmp);
        ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, line);
    }
    size_t chain = net_tls_chain_lines(info);
    (void)snprintf(s_fmt_tmp, sizeof s_fmt_tmp, "chain %u:", (unsigned)chain);
    ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, s_fmt_tmp);
    for (size_t i = 0u; i < chain; i++) {
        if (net_tls_format_chain_line(info, i, s_fmt_tmp, sizeof s_fmt_tmp) == AKN_OK) {
            ui_line_add(s_tls_lines, &s_tls_line_count, NET_TLS_LINES_MAX, s_fmt_tmp);
        }
    }
}

static void http_status_text(char *out, size_t n)
{
    if (out == NULL || n == 0u) {
        return;
    }
    if (s_http_stopped || s_http_result.error == NET_HTTP_ERR_STOPPED) {
        (void)snprintf(out, n, "stopped");
    } else if (s_http_result.error != NET_HTTP_ERR_NONE) {
        (void)snprintf(out, n, "failed: %s", net_http_error_str(s_http_result.error));
    } else {
        const net_http_response_t *r = &s_http_result.response;
        char sum[48];
        if (net_http_format_body_summary(r, s_http_request.method == NET_HTTP_METHOD_HEAD, sum,
                                         sizeof sum) != AKN_OK) {
            sum[0] = '\0';
        }
        (void)snprintf(out, n, "done %u %s", (unsigned)r->status, sum);
    }
}

static void tls_status_text(char *out, size_t n)
{
    if (out == NULL || n == 0u) {
        return;
    }
    if (s_tls_stopped || s_tls_result.error == NET_HTTP_ERR_STOPPED) {
        (void)snprintf(out, n, "stopped");
    } else if (s_tls_result.error != NET_HTTP_ERR_NONE) {
        (void)snprintf(out, n, "failed: %s", net_http_error_str(s_tls_result.error));
    } else if (net_tls_format_verify(false, out, n) != AKN_OK) {
        (void)snprintf(out, n, "verify: not verified (inspection)");
    }
}

/* ---- renderers --------------------------------------------------------------------------- */

static void render_connect(gfx_surface_t *s)
{
    static const char *const k_labels[CONN_ROWS] = {"SSID", "Password", "Connect"};
    char pv[24];
    preview(pv, sizeof pv, s_ssid, 12u);
    char pw[16];
    if (s_password[0] != '\0') {
        (void)snprintf(pw, sizeof pw, "set(%u)", (unsigned)strlen(s_password));
    } else {
        (void)snprintf(pw, sizeof pw, "open");
    }
    const char *vals[CONN_ROWS] = {pv, pw, "OK"};
    for (size_t i = 0u; i < CONN_ROWS; i++) {
        draw_row(s, i, k_labels[i], vals[i], i == s_conn_row);
    }
    if (s_err[0] != '\0') {
        char line[48];
        (void)snprintf(line, sizeof line, "%s", s_err);
        fit_cols(line, 36u);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 92, line, AKN_THEME_ERROR,
                       AKN_THEME_BG, true);
    }
    draw_footer(s, "single radio: STA only", "no Wi-Fi attack apps at once");
}

static void render_connecting(gfx_surface_t *s)
{
    char line[44];
    char pv[24];
    preview(pv, sizeof pv, s_ssid, 14u);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "connecting", AKN_THEME_ACCENT,
                   AKN_THEME_BG, true);
    (void)snprintf(line, sizeof line, "SSID %s", pv);
    fit_cols(line, 36u);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 32, line, AKN_THEME_FG, AKN_THEME_BG,
                   true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 44, "single radio: STA only",
                   AKN_THEME_FG, AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 56, "BACK cancels", AKN_THEME_FG,
                   AKN_THEME_BG, true);
}

static void render_tools(gfx_surface_t *s)
{
    static const char *const k_labels[TOOL_ROWS] = {
        "Status",    "Ping sweep", "ARP table",   "Port scan", "DNS lookup",
        "HTTP GET/HEAD", "TLS inspect", "Subnet calc", "Save results", "Disconnect",
    };
    char status[20];
    if (s_connected && s_ip_str[0] != '\0') {
        (void)snprintf(status, sizeof status, "%s", s_ip_str);
    } else {
        (void)snprintf(status, sizeof status, "disconnected");
    }
    size_t vis = tools_visible_rows();
    for (size_t i = 0u; i < TOOL_ROWS; i++) {
        if (i < s_scroll || i >= s_scroll + vis) {
            continue;
        }
        size_t row = i - s_scroll;
        draw_row(s, row, k_labels[i], i == TOOL_ROW_STATUS ? status : NULL, i == s_tools_row);
    }
    draw_footer(s, "single radio: STA only", "no Wi-Fi attack apps at once");
}

static void render_ping_setup(gfx_surface_t *s)
{
    char pv[24];
    preview(pv, sizeof pv, s_cidr, 14u);
    draw_row(s, PING_ROW_SUBNET, "Subnet", pv, s_setup_row == PING_ROW_SUBNET);
    draw_row(s, PING_ROW_START, "Start sweep", "OK", s_setup_row == PING_ROW_START);
    if (s_err[0] != '\0') {
        char line[48];
        (void)snprintf(line, sizeof line, "%s", s_err);
        fit_cols(line, 36u);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 68, line, AKN_THEME_ERROR,
                       AKN_THEME_BG, true);
    }
    draw_footer(s, "max 254 hosts (min /24)", "BACK tools");
}

static void render_ping_run(gfx_surface_t *s)
{
    char line[48];
    unsigned done = atomic_load(&s_prog_done);
    unsigned total = atomic_load(&s_prog_total);
    unsigned ok = atomic_load(&s_prog_ok);
    unsigned to = atomic_load(&s_prog_timeout);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "PING SWEEP", AKN_THEME_ACCENT,
                   AKN_THEME_BG, true);
    (void)snprintf(line, sizeof line, "probed %u/%u", done, total);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 32, line, AKN_THEME_FG, AKN_THEME_BG,
                   true);
    (void)snprintf(line, sizeof line, "live %u  timeout %u", ok, to);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 44, line, AKN_THEME_FG, AKN_THEME_BG,
                   true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 56, "BACK/OK stops now", AKN_THEME_FG,
                   AKN_THEME_BG, true);
}

static void render_ping_result(gfx_surface_t *s)
{
    char line[48];
    char status[44];
    (void)snprintf(status, sizeof status, "%s  live %lu/%lu",
                   s_job_stopped ? "stopped" : "done", (unsigned long)s_sweep_result.live,
                   (unsigned long)s_sweep_result.probes);
    draw_list_header(s, "PING RESULT", status);
    if (s_sweep_result.count == 0u) {
        draw_list_line(s, 0u, "(no live hosts)");
    } else {
        for (size_t row = 0u; row < LIST_MAX_ROWS; row++) {
            size_t idx = s_scroll + row;
            if (idx >= s_sweep_result.count) {
                break;
            }
            if (net_fmt_live_host(s_sweep_result.hosts[idx].ip,
                                  s_sweep_result.hosts[idx].rtt_us, line,
                                  sizeof line) == AKN_OK) {
                draw_list_line(s, row, line);
            }
        }
    }
    draw_footer(s, "UP/DN scroll", "OK/BACK tools");
}

static void render_arp(gfx_surface_t *s)
{
    char status[44];
    if (s_arp_err != AKN_OK) {
        (void)snprintf(status, sizeof status, "failed: %s", akn_err_str(s_arp_err));
    } else {
        (void)snprintf(status, sizeof status, "entries %lu", (unsigned long)s_arp_count);
    }
    draw_list_header(s, "ARP TABLE", status);
    if (s_arp_err == AKN_OK && s_arp_count == 0u) {
        draw_list_line(s, 0u, "(arp table empty)");
    }
    for (size_t row = 0u; row < LIST_MAX_ROWS; row++) {
        size_t idx = s_scroll + row;
        if (idx >= s_arp_count) {
            break;
        }
        char line[48];
        if (net_fmt_arp_entry(s_arp[idx].ip, s_arp[idx].mac, line, sizeof line) == AKN_OK) {
            draw_list_line(s, row, line);
        }
    }
    draw_footer(s, "UP/DN scroll", "OK/BACK tools");
}

static void render_port_setup(gfx_surface_t *s)
{
    char ipv[24];
    char pv[24];
    preview(ipv, sizeof ipv, s_target_ip, 15u);
    preview(pv, sizeof pv, s_port_range, 10u);
    draw_row(s, PORT_ROW_TARGET, "Target IP", ipv, s_setup_row == PORT_ROW_TARGET);
    draw_row(s, PORT_ROW_PORTS, "Ports", pv, s_setup_row == PORT_ROW_PORTS);
    draw_row(s, PORT_ROW_START, "Start scan", "OK", s_setup_row == PORT_ROW_START);
    if (s_err[0] != '\0') {
        char line[48];
        (void)snprintf(line, sizeof line, "%s", s_err);
        fit_cols(line, 36u);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 92, line, AKN_THEME_ERROR,
                       AKN_THEME_BG, true);
    }
    draw_footer(s, "max 1024 ports", "BACK tools");
}

static void render_port_run(gfx_surface_t *s)
{
    char line[48];
    unsigned scanned = atomic_load(&s_prog_scanned);
    unsigned total = atomic_load(&s_prog_total);
    unsigned o = atomic_load(&s_prog_open);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "PORT SCAN", AKN_THEME_ACCENT,
                   AKN_THEME_BG, true);
    (void)snprintf(line, sizeof line, "scanned %u/%u", scanned, total);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 32, line, AKN_THEME_FG, AKN_THEME_BG,
                   true);
    (void)snprintf(line, sizeof line, "open %u  closed %lu", o,
                   (unsigned long)s_port_result.closed);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 44, line, AKN_THEME_FG, AKN_THEME_BG,
                   true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 56, "BACK/OK stops now", AKN_THEME_FG,
                   AKN_THEME_BG, true);
}

static void render_port_result(gfx_surface_t *s)
{
    char status[44];
    (void)snprintf(status, sizeof status, "%s  open %lu/%lu",
                   s_job_stopped ? "stopped" : "done", (unsigned long)s_port_result.open,
                   (unsigned long)s_port_result.scanned);
    draw_list_header(s, "PORT RESULT", status);
    if (s_port_result.count == 0u) {
        draw_list_line(s, 0u, "(no open ports)");
    } else {
        for (size_t row = 0u; row < LIST_MAX_ROWS; row++) {
            size_t idx = s_scroll + row;
            if (idx >= s_port_result.count) {
                break;
            }
            char line[48];
            if (net_fmt_open_port(s_port_result.ports[idx].ip, s_port_result.ports[idx].port,
                                  line, sizeof line) == AKN_OK) {
                draw_list_line(s, row, line);
            }
        }
    }
    draw_footer(s, "UP/DN scroll", "OK/BACK tools");
}

static void render_dns_setup(gfx_surface_t *s)
{
    char pv[24];
    preview(pv, sizeof pv, s_dns_name, 14u);
    draw_row(s, DNS_ROW_NAME, "Name", pv, s_setup_row == DNS_ROW_NAME);
    draw_row(s, DNS_ROW_TYPE, "Type", net_dns_type_name(s_dns_type),
             s_setup_row == DNS_ROW_TYPE);
    draw_row(s, DNS_ROW_LOOKUP, "Lookup", "OK", s_setup_row == DNS_ROW_LOOKUP);
    if (s_err[0] != '\0') {
        char line[48];
        (void)snprintf(line, sizeof line, "%s", s_err);
        fit_cols(line, 36u);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 92, line, AKN_THEME_ERROR,
                       AKN_THEME_BG, true);
    }
    draw_footer(s, "UDP/53 timeout 3 s", "BACK tools");
}

static void render_dns_run(gfx_surface_t *s)
{
    char line[48];
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "DNS LOOKUP", AKN_THEME_ACCENT,
                   AKN_THEME_BG, true);
    (void)snprintf(line, sizeof line, "type %s", net_dns_type_name(s_dns_query_type));
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 32, line, AKN_THEME_FG, AKN_THEME_BG,
                   true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 44, "looking up...", AKN_THEME_FG,
                   AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 56, "BACK stops", AKN_THEME_FG,
                   AKN_THEME_BG, true);
}

static void render_dns_result(gfx_surface_t *s)
{
    char status[44];
    if (s_job_stopped) {
        (void)snprintf(status, sizeof status, "%s stopped", net_dns_type_name(s_dns_query_type));
    } else if (s_dns_err != AKN_OK) {
        (void)snprintf(status, sizeof status, "%s failed: %s",
                       net_dns_type_name(s_dns_query_type), akn_err_str(s_dns_err));
    } else {
        (void)snprintf(status, sizeof status, "%s rcode %s",
                       net_dns_type_name(s_dns_query_type),
                       net_dns_rcode_name(s_dns_resp.rcode));
    }
    draw_list_header(s, "DNS RESULT", status);
    if (s_job_stopped || s_dns_err != AKN_OK || s_dns_resp.answer_count == 0u) {
        draw_list_line(s, 0u, "(no answers)");
    } else {
        for (size_t row = 0u; row < LIST_MAX_ROWS; row++) {
            size_t idx = s_scroll + row;
            if (idx >= s_dns_resp.answer_count) {
                break;
            }
            char val[NET_DNS_MAX_NAME];
            if (net_fmt_dns_value(&s_dns_resp, idx, val, sizeof val) != AKN_OK) {
                continue;
            }
            char line[NET_DNS_MAX_NAME + 32u];
            (void)snprintf(line, sizeof line, "%s ttl %lu", val,
                           (unsigned long)s_dns_resp.ttl[idx]);
            draw_list_line(s, row, line);
        }
    }
    draw_footer(s, "UP/DN scroll", "OK/BACK tools");
}

static void render_http_setup(gfx_surface_t *s)
{
    char pv[24];
    preview(pv, sizeof pv, s_http_url, 14u);
    draw_row(s, HTTP_ROW_URL, "URL / host", pv, s_setup_row == HTTP_ROW_URL);
    draw_row(s, HTTP_ROW_METHOD, "Method",
             s_http_method == NET_HTTP_METHOD_GET ? "GET" : "HEAD",
             s_setup_row == HTTP_ROW_METHOD);
    draw_row(s, HTTP_ROW_SEND, "Request", "OK", s_setup_row == HTTP_ROW_SEND);
    if (s_err[0] != '\0') {
        char line[48];
        (void)snprintf(line, sizeof line, "%s", s_err);
        fit_cols(line, 36u);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 92, line, AKN_THEME_ERROR,
                       AKN_THEME_BG, true);
    }
    draw_footer(s, "authorised endpoints only", "BACK tools");
}

static void render_http_run(gfx_surface_t *s)
{
    char line[48];
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "HTTP REQUEST", AKN_THEME_ACCENT,
                   AKN_THEME_BG, true);
    (void)snprintf(line, sizeof line, "method %s  tls %u",
                   s_http_request.method == NET_HTTP_METHOD_GET ? "GET" : "HEAD",
                   (unsigned)(s_http_request.tls ? 1u : 0u));
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 32, line, AKN_THEME_FG, AKN_THEME_BG,
                   true);
    char full[160];
    (void)snprintf(full, sizeof full, "host %s:%u", s_http_request.host,
                   (unsigned)s_http_request.port);
    preview(line, sizeof line, full, 34u);
    fit_cols(line, 36u);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 44, line, AKN_THEME_FG, AKN_THEME_BG,
                   true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 56, "waiting...  BACK stops",
                   AKN_THEME_FG, AKN_THEME_BG, true);
}

static void render_http_result(gfx_surface_t *s)
{
    char status[44];
    http_status_text(status, sizeof status);
    draw_list_header(s, "HTTP RESULT", status);
    if (s_http_line_count == 0u) {
        draw_list_line(s, 0u, "(no response)");
    }
    for (size_t row = 0u; row < LIST_MAX_ROWS; row++) {
        size_t idx = s_scroll + row;
        if (idx >= s_http_line_count) {
            break;
        }
        draw_list_line(s, row, s_http_lines[idx]);
    }
    draw_footer(s, "UP/DN scroll", "OK/BACK tools");
}

static void render_tls_setup(gfx_surface_t *s)
{
    char pv[24];
    preview(pv, sizeof pv, s_tls_target, 14u);
    draw_row(s, TLS_ROW_HOST, "Host:port", pv, s_setup_row == TLS_ROW_HOST);
    draw_row(s, TLS_ROW_START, "Inspect", "OK", s_setup_row == TLS_ROW_START);
    if (s_err[0] != '\0') {
        char line[48];
        (void)snprintf(line, sizeof line, "%s", s_err);
        fit_cols(line, 36u);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 68, line, AKN_THEME_ERROR,
                       AKN_THEME_BG, true);
    }
    draw_footer(s, "authorised endpoints only", "no trust changes");
}

static void render_tls_run(gfx_surface_t *s)
{
    char line[48];
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "TLS INSPECT", AKN_THEME_ACCENT,
                   AKN_THEME_BG, true);
    char full[160];
    (void)snprintf(full, sizeof full, "host %s:%u", s_tls_host, (unsigned)s_tls_port);
    preview(line, sizeof line, full, 34u);
    fit_cols(line, 36u);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 32, line, AKN_THEME_FG, AKN_THEME_BG,
                   true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 44, "handshaking...", AKN_THEME_FG,
                   AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 56, "BACK stops", AKN_THEME_FG,
                   AKN_THEME_BG, true);
}

static void render_tls_result(gfx_surface_t *s)
{
    char status[44];
    tls_status_text(status, sizeof status);
    draw_list_header(s, "TLS RESULT", status);
    if (s_tls_line_count == 0u) {
        draw_list_line(s, 0u, "(no certificate)");
    }
    for (size_t row = 0u; row < LIST_MAX_ROWS; row++) {
        size_t idx = s_scroll + row;
        if (idx >= s_tls_line_count) {
            break;
        }
        draw_list_line(s, row, s_tls_lines[idx]);
    }
    draw_footer(s, "UP/DN scroll", "OK/BACK tools");
}

static void render_subnet(gfx_surface_t *s)
{
    char pv[24];
    preview(pv, sizeof pv, s_calc_ip, 15u);
    char mv[24];
    preview(mv, sizeof mv, s_calc_mask, 15u);
    draw_row(s, 0u, "Address", pv, s_calc_row == 0u);
    draw_row(s, 1u, "Mask", mv, s_calc_row == 1u);
    if (!s_calc_valid) {
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 68, "bad IP or mask",
                       AKN_THEME_ERROR, AKN_THEME_BG, true);
    } else {
        char line[48];
        char net[16], bcast[16], first[16], last[16], mask[16];
        (void)net_ipv4_format(s_calc.network, net, sizeof net);
        (void)net_ipv4_format(s_calc.broadcast, bcast, sizeof bcast);
        (void)net_ipv4_format(s_calc.first_host, first, sizeof first);
        (void)net_ipv4_format(s_calc.last_host, last, sizeof last);
        (void)net_ipv4_format(s_calc.mask, mask, sizeof mask);
        (void)snprintf(line, sizeof line, "Network  %s", net);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 68, line, AKN_THEME_FG,
                       AKN_THEME_BG, true);
        (void)snprintf(line, sizeof line, "Broadcast %s", bcast);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 80, line, AKN_THEME_FG,
                       AKN_THEME_BG, true);
        (void)snprintf(line, sizeof line, "Range %s-%s", first, last);
        fit_cols(line, 36u);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 92, line, AKN_THEME_FG,
                       AKN_THEME_BG, true);
        (void)snprintf(line, sizeof line, "Hosts %lu", (unsigned long)s_calc.host_count);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 104, line, AKN_THEME_FG,
                       AKN_THEME_BG, true);
        (void)snprintf(line, sizeof line, "Mask %s", mask);
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, 116, line, AKN_THEME_FG,
                       AKN_THEME_BG, true);
    }
    draw_footer(s, "OK edit", "BACK tools");
}

static void app_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_fill(s, akn_ui_content_rect(), AKN_THEME_BG);
    if (s_mode == MODE_EDIT) {
        editor_render(s);
    } else if (s_mode == MODE_CONNECT) {
        render_connect(s);
    } else if (s_mode == MODE_CONNECTING) {
        render_connecting(s);
    } else if (s_mode == MODE_TOOLS) {
        render_tools(s);
    } else if (s_mode == MODE_PING_SETUP) {
        render_ping_setup(s);
    } else if (s_mode == MODE_PING_RUN) {
        render_ping_run(s);
    } else if (s_mode == MODE_PING_RESULT) {
        render_ping_result(s);
    } else if (s_mode == MODE_ARP) {
        render_arp(s);
    } else if (s_mode == MODE_PORT_SETUP) {
        render_port_setup(s);
    } else if (s_mode == MODE_PORT_RUN) {
        render_port_run(s);
    } else if (s_mode == MODE_PORT_RESULT) {
        render_port_result(s);
    } else if (s_mode == MODE_DNS_SETUP) {
        render_dns_setup(s);
    } else if (s_mode == MODE_DNS_RUN) {
        render_dns_run(s);
    } else if (s_mode == MODE_DNS_RESULT) {
        render_dns_result(s);
    } else if (s_mode == MODE_HTTP_SETUP) {
        render_http_setup(s);
    } else if (s_mode == MODE_HTTP_RUN) {
        render_http_run(s);
    } else if (s_mode == MODE_HTTP_RESULT) {
        render_http_result(s);
    } else if (s_mode == MODE_TLS_SETUP) {
        render_tls_setup(s);
    } else if (s_mode == MODE_TLS_RUN) {
        render_tls_run(s);
    } else if (s_mode == MODE_TLS_RESULT) {
        render_tls_result(s);
    } else if (s_mode == MODE_SUBNET) {
        render_subnet(s);
    }
}

/* ---- activation -------------------------------------------------------------------------- */

static void cycle_dns_type(void)
{
    if (s_dns_type == NET_DNS_A) {
        s_dns_type = NET_DNS_AAAA;
    } else if (s_dns_type == NET_DNS_AAAA) {
        s_dns_type = NET_DNS_PTR;
    } else {
        s_dns_type = NET_DNS_A;
    }
    AKN_LOGI("nettool", "dns type=%s", net_dns_type_name(s_dns_type));
    invalidate_all();
    akn_buzzer_click();
}

static void tools_activate(void)
{
    switch (s_tools_row) {
        case TOOL_ROW_STATUS:
            akn_buzzer_click();
            break;
        case TOOL_ROW_PING:
            s_setup_row = 0u;
            s_err[0] = '\0';
            s_mode = MODE_PING_SETUP;
            invalidate_all();
            break;
        case TOOL_ROW_ARP:
            enter_arp();
            break;
        case TOOL_ROW_PORT:
            s_setup_row = 0u;
            s_err[0] = '\0';
            s_mode = MODE_PORT_SETUP;
            invalidate_all();
            break;
        case TOOL_ROW_DNS:
            s_setup_row = 0u;
            s_err[0] = '\0';
            s_mode = MODE_DNS_SETUP;
            invalidate_all();
            break;
        case TOOL_ROW_HTTP:
            s_setup_row = 0u;
            s_err[0] = '\0';
            s_mode = MODE_HTTP_SETUP;
            invalidate_all();
            break;
        case TOOL_ROW_TLS:
            s_setup_row = 0u;
            s_err[0] = '\0';
            s_mode = MODE_TLS_SETUP;
            invalidate_all();
            break;
        case TOOL_ROW_SUBNET:
            enter_subnet();
            break;
        case TOOL_ROW_SAVE:
            save_results();
            akn_buzzer_click();
            break;
        case TOOL_ROW_DISCONNECT:
            disconnect_now();
            break;
        case TOOL_ROWS:
            break;
    }
}

static void connect_activate(void)
{
    if (s_conn_row == CONN_ROW_SSID) {
        editor_open(EDIT_SSID, MODE_CONNECT);
    } else if (s_conn_row == CONN_ROW_PASS) {
        editor_open(EDIT_PASS, MODE_CONNECT);
    } else if (s_conn_row == CONN_ROW_CONNECT) {
        connect_request();
    }
}

static void setup_activate(void)
{
    if (s_mode == MODE_PING_SETUP) {
        if (s_setup_row == PING_ROW_SUBNET) {
            editor_open(EDIT_CIDR, MODE_PING_SETUP);
        } else if (s_setup_row == PING_ROW_START) {
            start_ping();
        }
    } else if (s_mode == MODE_PORT_SETUP) {
        if (s_setup_row == PORT_ROW_TARGET) {
            editor_open(EDIT_IP, MODE_PORT_SETUP);
        } else if (s_setup_row == PORT_ROW_PORTS) {
            editor_open(EDIT_PORTS, MODE_PORT_SETUP);
        } else if (s_setup_row == PORT_ROW_START) {
            start_port_scan();
        }
    } else if (s_mode == MODE_DNS_SETUP) {
        if (s_setup_row == DNS_ROW_NAME) {
            editor_open(EDIT_DNS, MODE_DNS_SETUP);
        } else if (s_setup_row == DNS_ROW_TYPE) {
            cycle_dns_type();
        } else if (s_setup_row == DNS_ROW_LOOKUP) {
            start_dns();
        }
    } else if (s_mode == MODE_HTTP_SETUP) {
        if (s_setup_row == HTTP_ROW_URL) {
            editor_open(EDIT_HTTP_URL, MODE_HTTP_SETUP);
        } else if (s_setup_row == HTTP_ROW_METHOD) {
            cycle_http_method();
        } else if (s_setup_row == HTTP_ROW_SEND) {
            start_http();
        }
    } else if (s_mode == MODE_TLS_SETUP) {
        if (s_setup_row == TLS_ROW_HOST) {
            editor_open(EDIT_TLS_HOST, MODE_TLS_SETUP);
        } else if (s_setup_row == TLS_ROW_START) {
            start_tls();
        }
    } else if (s_mode == MODE_SUBNET) {
        if (s_calc_row == 0u) {
            editor_open(EDIT_CALC_IP, MODE_SUBNET);
        } else {
            editor_open(EDIT_CALC_MASK, MODE_SUBNET);
        }
    }
}

static size_t mode_row_count(void)
{
    if (s_mode == MODE_CONNECT) {
        return CONN_ROWS;
    }
    if (s_mode == MODE_TOOLS) {
        return TOOL_ROWS;
    }
    if (s_mode == MODE_PING_SETUP) {
        return PING_ROWS;
    }
    if (s_mode == MODE_PORT_SETUP) {
        return PORT_ROWS;
    }
    if (s_mode == MODE_DNS_SETUP) {
        return DNS_ROWS;
    }
    if (s_mode == MODE_HTTP_SETUP) {
        return HTTP_ROWS;
    }
    if (s_mode == MODE_TLS_SETUP) {
        return TLS_ROWS;
    }
    if (s_mode == MODE_SUBNET) {
        return 2u;
    }
    return 0u;
}

static size_t *mode_row(void)
{
    if (s_mode == MODE_CONNECT) {
        return &s_conn_row;
    }
    if (s_mode == MODE_TOOLS) {
        return &s_tools_row;
    }
    if (s_mode == MODE_SUBNET) {
        return &s_calc_row;
    }
    return &s_setup_row;
}

static size_t dns_result_count(void)
{
    if (s_job_stopped || s_dns_err != AKN_OK) {
        return 0u;
    }
    return s_dns_resp.answer_count;
}

static size_t mode_list_count(void)
{
    if (s_mode == MODE_PING_RESULT) {
        return s_sweep_result.count;
    }
    if (s_mode == MODE_ARP) {
        return s_arp_count;
    }
    if (s_mode == MODE_PORT_RESULT) {
        return s_port_result.count;
    }
    if (s_mode == MODE_DNS_RESULT) {
        return dns_result_count();
    }
    if (s_mode == MODE_HTTP_RESULT) {
        return s_http_line_count;
    }
    if (s_mode == MODE_TLS_RESULT) {
        return s_tls_line_count;
    }
    return 0u;
}

static bool is_list_mode(void)
{
    return s_mode == MODE_PING_RESULT || s_mode == MODE_ARP || s_mode == MODE_PORT_RESULT ||
           s_mode == MODE_DNS_RESULT || s_mode == MODE_HTTP_RESULT ||
           s_mode == MODE_TLS_RESULT;
}

static bool is_run_mode(void)
{
    return s_mode == MODE_PING_RUN || s_mode == MODE_PORT_RUN || s_mode == MODE_DNS_RUN ||
           s_mode == MODE_HTTP_RUN || s_mode == MODE_TLS_RUN;
}

static bool is_setup_mode(void)
{
    return s_mode == MODE_PING_SETUP || s_mode == MODE_PORT_SETUP || s_mode == MODE_DNS_SETUP ||
           s_mode == MODE_HTTP_SETUP || s_mode == MODE_TLS_SETUP || s_mode == MODE_SUBNET;
}

static void back_from_screen(void)
{
    if (is_list_mode() || is_setup_mode()) {
        s_mode = MODE_TOOLS;
        s_err[0] = '\0';
        s_scroll = 0u;
        tools_ensure_visible();
        invalidate_all();
    }
}

static bool app_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type == AKN_EVT_TICK) {
        if (s_mode == MODE_CONNECTING) {
            poll_connect();
        } else if (s_mode == MODE_TOOLS) {
            poll_connected();
        } else if (is_run_mode()) {
            invalidate_all();
        }
        return true;
    }
    if (e->type == AKN_EVT_APP_REQUEST && e->app.id == AKN_APP_REQ_NOTIFY &&
        e->app.arg == NOTE_DONE) {
        finish_job();
        return true;
    }
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    akn_key_t key = (akn_key_t)e->key.key;
    bool press_or_repeat = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    bool short_press = e->key.action == AKN_KEY_SHORT;

    if (s_mode == MODE_EDIT) {
        if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat) {
            if (!editor_adjust(key == AKN_KEY_DOWN ? 1 : -1)) {
                akn_buzzer_reject();
            }
            invalidate_all();
            return true;
        }
        if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && press_or_repeat) {
            if (key == AKN_KEY_LEFT && s_edit_cursor > 0u) {
                s_edit_cursor--;
            } else if (key == AKN_KEY_RIGHT && s_edit_cursor < s_edit_len) {
                s_edit_cursor++;
            }
            invalidate_all();
            return true;
        }
        if (key == AKN_KEY_OK && short_press) {
            if (!editor_ok()) {
                akn_buzzer_reject();
            }
            invalidate_all();
            return true;
        }
        if (key == AKN_KEY_BACK && short_press) {
            editor_finish();
            if (s_mode == MODE_SUBNET) {
                (void)calc_update();
                invalidate_all();
            }
            return true;
        }
        return true;
    }
    if (s_mode == MODE_CONNECTING) {
        if ((key == AKN_KEY_BACK || key == AKN_KEY_OK) && short_press) {
            akn_net_close();
            s_connected = false;
            s_err[0] = '\0';
            AKN_LOGI("nettool", "connect cancelled");
            s_mode = MODE_CONNECT;
            s_conn_row = CONN_ROW_CONNECT;
            invalidate_all();
        }
        return true;
    }
    if (is_run_mode()) {
        if ((key == AKN_KEY_BACK || key == AKN_KEY_OK) && short_press) {
            atomic_store(&s_cancel, true);
            AKN_LOGI("nettool", "stop requested");
        }
        return true;
    }
    if (key == AKN_KEY_UP || key == AKN_KEY_DOWN) {
        if (!press_or_repeat) {
            return true;
        }
        if (is_list_mode()) {
            scroll_move(key == AKN_KEY_DOWN ? 1 : -1, mode_list_count());
            invalidate_all();
        } else {
            size_t count = mode_row_count();
            size_t *row = mode_row();
            if (count > 0u) {
                if (key == AKN_KEY_DOWN) {
                    *row = (*row + 1u) % count;
                } else {
                    *row = (*row + count - 1u) % count;
                }
                if (s_mode == MODE_TOOLS) {
                    tools_ensure_visible();
                }
                akn_buzzer_click();
                invalidate_all();
            }
        }
        return true;
    }
    if (key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) {
        if (!press_or_repeat) {
            return true;
        }
        if (s_mode == MODE_DNS_SETUP && s_setup_row == DNS_ROW_TYPE) {
            cycle_dns_type();
        } else if (s_mode == MODE_HTTP_SETUP && s_setup_row == HTTP_ROW_METHOD) {
            cycle_http_method();
        } else {
            akn_buzzer_reject();
        }
        return true;
    }
    if (key == AKN_KEY_OK && short_press) {
        if (is_list_mode()) {
            back_from_screen();
            return true;
        }
        if (s_mode == MODE_CONNECT) {
            connect_activate();
        } else if (s_mode == MODE_TOOLS) {
            tools_activate();
        } else {
            setup_activate();
        }
        return true;
    }
    if (key == AKN_KEY_BACK && short_press) {
        if (s_mode == MODE_CONNECT || s_mode == MODE_TOOLS) {
            return false; /* akn_ui pops the app; on_stop closes the station */
        }
        back_from_screen();
        return true;
    }
    return true;
}

/* ---- lifecycle --------------------------------------------------------------------------- */

static akn_err_t app_on_start(void **state)
{
    (void)state;
    (void)snprintf(s_ssid, sizeof s_ssid, "LabNet");
    s_password[0] = '\0';
    (void)snprintf(s_cidr, sizeof s_cidr, "192.168.1.0/24");
    (void)snprintf(s_target_ip, sizeof s_target_ip, "192.168.1.1");
    (void)snprintf(s_port_range, sizeof s_port_range, "1-1024");
    (void)snprintf(s_dns_name, sizeof s_dns_name, "example.com");
    (void)snprintf(s_calc_ip, sizeof s_calc_ip, "192.168.1.10");
    (void)snprintf(s_calc_mask, sizeof s_calc_mask, "255.255.255.0");
    (void)snprintf(s_http_url, sizeof s_http_url, "http://192.168.1.1/");
    (void)snprintf(s_tls_target, sizeof s_tls_target, "192.168.1.1:443");
    s_http_method = NET_HTTP_METHOD_GET;
    s_http_stopped = false;
    s_tls_stopped = false;
    memset(&s_http_request, 0, sizeof s_http_request);
    memset(&s_http_result, 0, sizeof s_http_result);
    memset(&s_tls_result, 0, sizeof s_tls_result);
    s_http_line_count = 0u;
    s_tls_line_count = 0u;
    s_dns_type = NET_DNS_A;
    s_calc_valid = false;
    s_job_stopped = false;
    s_mode = MODE_CONNECT;
    s_edit_field = EDIT_NONE;
    s_conn_row = 0u;
    s_tools_row = 0u;
    s_setup_row = 0u;
    s_calc_row = 0u;
    s_scroll = 0u;
    s_err[0] = '\0';
    s_connected = false;
    s_ip_str[0] = '\0';
    memset(&s_ip_info, 0, sizeof s_ip_info);
    net_report_init(&s_report);
    net_sweep_result_init(&s_sweep_result);
    net_portscan_result_init(&s_port_result);
    atomic_store(&s_cancel, false);
    atomic_store(&s_prog_done, 0u);
    atomic_store(&s_prog_total, 0u);
    atomic_store(&s_prog_ok, 0u);
    atomic_store(&s_prog_timeout, 0u);
    atomic_store(&s_prog_scanned, 0u);
    atomic_store(&s_prog_open, 0u);
    s_screen = (akn_screen_t){
        .name = "Net: Toolkit",
        .on_event = app_event,
        .on_render = app_render,
        .state = NULL,
    };
    (void)nettool_tick_start();
    AKN_LOGI("nettool", "open");
    return AKN_OK;
}

static void app_on_stop(void *state)
{
    (void)state;
    atomic_store(&s_cancel, true);
    nettool_tick_stop();
    akn_net_close();
    s_connected = false;
    s_ip_str[0] = '\0';
    AKN_LOGI("nettool", "closed");
}

static akn_screen_t *app_screen(void *state)
{
    (void)state;
    return &s_screen;
}

const akn_app_t app_net_toolkit = {
    .id = "nettool",
    .title = "Net: Toolkit",
    .category = "Network",
    .on_start = app_on_start,
    .on_stop = app_on_stop,
    .screen = app_screen,
    .caps_required = 0, /* onboard Wi-Fi, always available (ADR-0030) */
};

