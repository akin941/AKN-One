/*
 * cli_core.c — pure core of the AKN ONE Serial CLI (TASKS.md AKN-0039,
 * ADR-0087): line buffer, tokenizer, command table, bounded output framing and
 * the services hooks. No ESP-IDF header, no I/O, no logging, no allocation.
 * Every command is read-only; `reboot confirm` only calls the injected reboot
 * hook after the explicit two-token command.
 */
#include "cli_core.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---- bounded output framing ------------------------------------------------------------- */

typedef struct {
    cli_write_fn write;
    void *ctx;
    char buf[CLI_OUT_FRAME_MAX];
    size_t len;
} cli_writer_t;

static void writer_emit(cli_writer_t *w, const char *data, size_t len)
{
    if (len == 0u || w->write == NULL) {
        return;
    }
    w->write(w->ctx, data, len);
}

/*
 * Largest prefix of b[0..len) that does not end in the middle of a UTF-8
 * multi-byte sequence. Invalid/binary bytes are passed through unchanged
 * (the caller cuts at the full frame); a valid sequence is never split.
 */
static size_t utf8_safe_cut(const char *b, size_t len)
{
    if (len < 2u) {
        return len;
    }
    size_t maxback = len < 4u ? len : 4u;
    for (size_t i = 1u; i <= maxback; i++) {
        unsigned char c = (unsigned char)b[len - i];
        if ((c & 0xC0u) == 0x80u) {
            continue; /* continuation byte: keep scanning back */
        }
        size_t need = 0u;
        if ((c & 0xE0u) == 0xC0u) {
            need = 2u;
        } else if ((c & 0xF0u) == 0xE0u) {
            need = 3u;
        } else if ((c & 0xF8u) == 0xF0u) {
            need = 4u;
        }
        if (need == 0u) {
            return len; /* ASCII or not a valid lead byte: safe to cut here */
        }
        if (need > i) {
            size_t cut = len - i;
            return cut > 0u ? cut : len;
        }
        return len;
    }
    return len;
}

static void writer_flush_full(cli_writer_t *w)
{
    size_t cut = utf8_safe_cut(w->buf, w->len);
    writer_emit(w, w->buf, cut);
    size_t rem = w->len - cut;
    if (rem > 0u) {
        memmove(w->buf, w->buf + cut, rem);
    }
    w->len = rem;
}

static void writer_put(cli_writer_t *w, const char *data, size_t len)
{
    const char *p = data;
    size_t n = len;
    while (n > 0u) {
        size_t space = CLI_OUT_FRAME_MAX - w->len;
        size_t take = n < space ? n : space;
        memcpy(w->buf + w->len, p, take);
        w->len += take;
        p += take;
        n -= take;
        if (w->len == CLI_OUT_FRAME_MAX) {
            writer_flush_full(w);
        }
    }
}

static void writer_flush(cli_writer_t *w)
{
    if (w->len > 0u) {
        writer_emit(w, w->buf, w->len);
        w->len = 0u;
    }
}

/* Format one line (at most 254 chars + newline = one 255-byte frame) and flush. */
static void out_line(cli_writer_t *w, const char *fmt, ...)
{
    char tmp[CLI_OUT_FRAME_MAX];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    size_t len = (size_t)n;
    if (len > CLI_OUT_FRAME_MAX - 2u) {
        len = CLI_OUT_FRAME_MAX - 2u;
    }
    writer_put(w, tmp, len);
    writer_put(w, "\n", 1u);
    writer_flush(w);
}

/* ---- tokenizer -------------------------------------------------------------------------- */

/* Returns argc, or -1 for too many tokens, -2 for an unterminated quote, -3 if
 * the token storage would overflow (cannot happen for a <= 255-byte line). */
static int tokenize(const char *line, char *storage, size_t cap, char *argv[], int max_tokens)
{
    const char *r = line;
    char *w = storage;
    char *wend = storage + cap;
    int argc = 0;
    for (;;) {
        while (*r == ' ' || *r == '\t') {
            r++;
        }
        if (*r == '\0') {
            break;
        }
        if (argc >= max_tokens) {
            return -1;
        }
        argv[argc++] = w;
        while (*r != '\0' && *r != ' ' && *r != '\t') {
            char c = *r++;
            if (c == '"' || c == '\'') {
                char q = c;
                while (*r != '\0' && *r != q) {
                    if (w >= wend - 1) {
                        return -3;
                    }
                    *w++ = *r++;
                }
                if (*r != q) {
                    return -2;
                }
                r++; /* closing quote */
            } else {
                if (w >= wend - 1) {
                    return -3;
                }
                *w++ = c;
            }
        }
        if (w >= wend) {
            return -3;
        }
        *w++ = '\0';
    }
    return argc;
}

/* ---- commands --------------------------------------------------------------------------- */

typedef enum {
    CMD_HELP = 0,
    CMD_INFO,
    CMD_STATUS,
    CMD_LS,
    CMD_CAT,
    CMD_SURVEY,
    CMD_SELFTEST,
    CMD_VERSION,
    CMD_UPTIME,
    CMD_ECHO,
    CMD_REBOOT,
    CMD_COUNT,
} cli_cmd_id_t;

typedef struct {
    const char *name;
    const char *usage;
    const char *help;
    cli_cmd_id_t id;
    uint8_t min_args;
    uint8_t max_args; /* 0xFF: unbounded */
} cli_cmd_t;

static const cli_cmd_t k_cmds[] = {
    {"help", "help", "list commands", CMD_HELP, 0u, 0u},
    {"info", "info", "firmware, board, uptime, heap, reset reason", CMD_INFO, 0u, 0u},
    {"status", "status", "heap, storage and last survey summary", CMD_STATUS, 0u, 0u},
    {"ls", "ls [dir]", "list captures/ or logs/ (whitelisted records)", CMD_LS, 0u, 1u},
    {"cat", "cat <file>", "print a whitelisted record (max 4096 bytes)", CMD_CAT, 1u, 1u},
    {"survey", "survey", "latest saved survey AP table", CMD_SURVEY, 0u, 0u},
    {"selftest", "selftest", "read-only diagnostics/selftest summary", CMD_SELFTEST, 0u, 0u},
    {"version", "version", "firmware version, commit and build", CMD_VERSION, 0u, 0u},
    {"uptime", "uptime", "seconds since boot", CMD_UPTIME, 0u, 0u},
    {"echo", "echo <text>", "print text", CMD_ECHO, 1u, 0xFFu},
    {"reboot", "reboot confirm", "restart the device (needs 'confirm')", CMD_REBOOT, 0u, 1u},
};

#define CLI_CMD_COUNT (sizeof k_cmds / sizeof k_cmds[0])

static void fill_info(cli_ctx_t *ctx, cli_info_t *info)
{
    memset(info, 0, sizeof *info);
    if (ctx->services != NULL && ctx->services->info != NULL) {
        ctx->services->info(ctx->services->ctx, info);
    }
}

static void fill_storage(cli_ctx_t *ctx, cli_storage_t *st)
{
    memset(st, 0, sizeof *st);
    if (ctx->services != NULL && ctx->services->storage != NULL) {
        ctx->services->storage(ctx->services->ctx, st);
    }
}

static const char *dir_arg(akn_record_dir_t dir)
{
    return akn_record_dir_name(dir);
}

static void emit_storage_unavailable(cli_ctx_t *ctx, cli_writer_t *w)
{
    cli_storage_t st;
    fill_storage(ctx, &st);
    if (st.state[0] != '\0') {
        out_line(w, "storage unavailable: %s", st.state);
    } else {
        out_line(w, "storage unavailable");
    }
}

static void cmd_help(cli_writer_t *w)
{
    out_line(w, "commands:");
    for (size_t i = 0u; i < CLI_CMD_COUNT; i++) {
        out_line(w, "  %-18s %s", k_cmds[i].usage, k_cmds[i].help);
    }
}

static void cmd_info(cli_ctx_t *ctx, cli_writer_t *w)
{
    if (ctx->services == NULL || ctx->services->info == NULL) {
        out_line(w, "info unavailable");
        return;
    }
    cli_info_t info;
    fill_info(ctx, &info);
    out_line(w, "firmware: %s", info.fw_version);
    out_line(w, "commit: %s", info.fw_commit);
    out_line(w, "build: %s", info.build_time);
    out_line(w, "board: %s", info.board);
    out_line(w, "uptime: %u s", (unsigned)info.uptime_s);
    out_line(w, "heap: %u bytes free (min %u)", (unsigned)info.heap_free,
             (unsigned)info.heap_min);
    out_line(w, "reset: %s", info.reset_reason);
}

static void cmd_version(cli_ctx_t *ctx, cli_writer_t *w)
{
    if (ctx->services == NULL || ctx->services->info == NULL) {
        out_line(w, "version unavailable");
        return;
    }
    cli_info_t info;
    fill_info(ctx, &info);
    out_line(w, "akn-one %s", info.fw_version);
    out_line(w, "commit: %s", info.fw_commit);
    out_line(w, "build: %s", info.build_time);
}

static void cmd_uptime(cli_ctx_t *ctx, cli_writer_t *w)
{
    if (ctx->services == NULL || ctx->services->info == NULL) {
        out_line(w, "uptime unavailable");
        return;
    }
    cli_info_t info;
    fill_info(ctx, &info);
    out_line(w, "uptime: %u s", (unsigned)info.uptime_s);
}

static void cmd_status(cli_ctx_t *ctx, cli_writer_t *w)
{
    cli_info_t info;
    fill_info(ctx, &info);
    out_line(w, "uptime: %u s", (unsigned)info.uptime_s);
    out_line(w, "heap: %u bytes free (min %u)", (unsigned)info.heap_free,
             (unsigned)info.heap_min);
    cli_storage_t st;
    fill_storage(ctx, &st);
    if (st.state[0] == '\0') {
        out_line(w, "storage: unavailable");
    } else if (st.mounted) {
        out_line(w, "storage: %s (%u/%u KB free)", st.state, (unsigned)st.free_kb,
                 (unsigned)st.total_kb);
    } else {
        out_line(w, "storage: %s", st.state);
    }
    memset(&ctx->survey, 0, sizeof ctx->survey);
    if (ctx->services != NULL && ctx->services->survey != NULL) {
        ctx->services->survey(ctx->services->ctx, &ctx->survey);
    }
    if (ctx->survey.available && ctx->survey.count > 0u) {
        out_line(w, "last survey: %s (%u APs)", ctx->survey.source,
                 (unsigned)ctx->survey.count);
    } else {
        out_line(w, "last survey: none");
    }
}

typedef struct {
    cli_writer_t *w;
    uint32_t count;
    bool emit;
} ls_visit_t;

static bool ls_visit(akn_record_dir_t dir, const char *name, uint32_t size, void *vctx)
{
    ls_visit_t *lv = vctx;
    akn_record_dir_t d = AKN_RECORD_DIR_CAPTURES;
    if (!akn_record_name_valid(name, &d) || d != dir) {
        return true;
    }
    lv->count++;
    if (lv->emit) {
        out_line(lv->w, "%s/%s  %lu bytes", dir_arg(dir), name, (unsigned long)size);
    }
    return true;
}

static bool parse_dir(const char *arg, akn_record_dir_t *out)
{
    size_t n = strlen(arg);
    if (n > 0u && arg[n - 1u] == '/') {
        n--;
    }
    if (n == 8u && memcmp(arg, "captures", 8u) == 0) {
        *out = AKN_RECORD_DIR_CAPTURES;
        return true;
    }
    if (n == 4u && memcmp(arg, "logs", 4u) == 0) {
        *out = AKN_RECORD_DIR_LOGS;
        return true;
    }
    return false;
}

static bool status_is_unavailable(cli_store_status_t st)
{
    return st == CLI_STORE_UNAVAILABLE || st == CLI_STORE_NOT_FOUND;
}

static void cmd_ls(cli_ctx_t *ctx, cli_writer_t *w, int argc, char *argv[])
{
    if (ctx->services == NULL || ctx->services->list == NULL) {
        out_line(w, "storage unavailable");
        return;
    }
    if (argc == 2) {
        akn_record_dir_t dir;
        if (!parse_dir(argv[1], &dir)) {
            out_line(w, "unknown directory '%s' (use captures or logs)", argv[1]);
            return;
        }
        ls_visit_t lv = {.w = w, .count = 0u, .emit = true};
        cli_store_status_t st = ctx->services->list(ctx->services->ctx, dir, ls_visit, &lv);
        if (st != CLI_STORE_OK) {
            if (status_is_unavailable(st)) {
                emit_storage_unavailable(ctx, w);
            } else {
                out_line(w, "storage error");
            }
            return;
        }
        if (lv.count == 0u) {
            out_line(w, "no files in %s/", dir_arg(dir));
        }
        return;
    }
    static const akn_record_dir_t dirs[2] = {AKN_RECORD_DIR_CAPTURES, AKN_RECORD_DIR_LOGS};
    cli_store_status_t sts[2];
    ls_visit_t lv[2];
    for (size_t i = 0u; i < 2u; i++) {
        lv[i].w = w;
        lv[i].count = 0u;
        lv[i].emit = false;
        sts[i] = ctx->services->list(ctx->services->ctx, dirs[i], ls_visit, &lv[i]);
    }
    if (sts[0] != CLI_STORE_OK && sts[1] != CLI_STORE_OK) {
        if (status_is_unavailable(sts[0]) || status_is_unavailable(sts[1])) {
            emit_storage_unavailable(ctx, w);
        } else {
            out_line(w, "storage error");
        }
        return;
    }
    for (size_t i = 0u; i < 2u; i++) {
        if (sts[i] == CLI_STORE_OK) {
            out_line(w, "%s/ %lu files", dir_arg(dirs[i]), (unsigned long)lv[i].count);
        } else {
            out_line(w, "%s/ unavailable", dir_arg(dirs[i]));
        }
    }
}

typedef struct {
    cli_writer_t *w;
    bool any;
    char last;
} cat_emit_t;

static void cat_emit(void *vctx, const char *data, size_t len)
{
    cat_emit_t *c = vctx;
    if (len == 0u) {
        return;
    }
    writer_put(c->w, data, len);
    c->any = true;
    c->last = data[len - 1u];
}

static void cmd_cat(cli_ctx_t *ctx, cli_writer_t *w, int argc, char *argv[])
{
    if (argc != 2) {
        return; /* argument rule already printed usage */
    }
    const char *arg = argv[1];
    const char *name = arg;
    bool has_dir = false;
    akn_record_dir_t want = AKN_RECORD_DIR_CAPTURES;
    if (strncmp(arg, "captures/", 9u) == 0) {
        name = arg + 9;
        has_dir = true;
        want = AKN_RECORD_DIR_CAPTURES;
    } else if (strncmp(arg, "logs/", 5u) == 0) {
        name = arg + 5;
        has_dir = true;
        want = AKN_RECORD_DIR_LOGS;
    }
    akn_record_dir_t dir = AKN_RECORD_DIR_CAPTURES;
    if (!akn_record_name_valid(name, &dir) || (has_dir && dir != want)) {
        out_line(w, "not allowed: %s", arg);
        return;
    }
    if (ctx->services == NULL || ctx->services->read == NULL) {
        out_line(w, "storage unavailable");
        return;
    }
    cat_emit_t ce = {.w = w, .any = false, .last = '\0'};
    uint32_t file_size = 0u;
    cli_store_status_t st = ctx->services->read(ctx->services->ctx, dir, name, CLI_CAT_MAX,
                                                cat_emit, &ce, &file_size);
    if (st != CLI_STORE_OK) {
        if (st == CLI_STORE_TOO_LARGE) {
            out_line(w, "file too large (%u bytes > %u)", (unsigned)file_size,
                     (unsigned)CLI_CAT_MAX);
        } else if (st == CLI_STORE_NOT_FOUND) {
            out_line(w, "file not found: %s", arg);
        } else if (st == CLI_STORE_UNAVAILABLE) {
            emit_storage_unavailable(ctx, w);
        } else {
            out_line(w, "read error: %s", arg);
        }
        return;
    }
    if (!ce.any || ce.last != '\n') {
        writer_put(w, "\n", 1u);
    }
    writer_flush(w);
}

static void cmd_survey(cli_ctx_t *ctx, cli_writer_t *w)
{
    memset(&ctx->survey, 0, sizeof ctx->survey);
    if (ctx->services != NULL && ctx->services->survey != NULL) {
        ctx->services->survey(ctx->services->ctx, &ctx->survey);
    }
    const akn_record_survey_t *sv = &ctx->survey;
    if (!sv->available || sv->count == 0u) {
        out_line(w, "no survey data");
        return;
    }
    out_line(w, "survey: %s (%u AP%s)", sv->source, (unsigned)sv->count,
             sv->count == 1u ? "" : "s");
    out_line(w, "%-32s %-17s %2s %4s %-16s %-7s %s", "SSID", "BSSID", "CH", "RSSI", "SEC",
             "WPS", "PMF");
    size_t n = sv->count > AKN_RECORD_SURVEY_MAX_APS ? AKN_RECORD_SURVEY_MAX_APS : sv->count;
    for (size_t i = 0u; i < n; i++) {
        const akn_record_ap_t *a = &sv->aps[i];
        out_line(w, "%-32.32s %-17s %2u %4d %-16.16s %-7.7s %s", a->ssid, a->bssid,
                 (unsigned)a->channel, (int)a->rssi, a->security, a->wps, a->pmf);
    }
}

static void cmd_selftest(cli_ctx_t *ctx, cli_writer_t *w)
{
    memset(&ctx->selftest, 0, sizeof ctx->selftest);
    bool ok = ctx->services != NULL && ctx->services->selftest != NULL &&
              ctx->services->selftest(ctx->services->ctx, &ctx->selftest);
    if (!ok || ctx->selftest.count == 0u) {
        out_line(w, "selftest: unavailable");
        return;
    }
    size_t n = ctx->selftest.count > CLI_SELFTEST_MAX ? CLI_SELFTEST_MAX : ctx->selftest.count;
    out_line(w, "selftest: %u checks (read-only summary; run Self-Test app to execute)",
             (unsigned)n);
    for (size_t i = 0u; i < n; i++) {
        const cli_selftest_row_t *r = &ctx->selftest.rows[i];
        out_line(w, "  %-15s %-9s %s (%lu ms)", r->name, r->result, r->evidence,
                 (unsigned long)r->ms);
    }
}

static void cmd_echo(cli_writer_t *w, int argc, char *argv[])
{
    for (int i = 1; i < argc; i++) {
        if (i > 1) {
            writer_put(w, " ", 1u);
        }
        writer_put(w, argv[i], strlen(argv[i]));
    }
    writer_put(w, "\n", 1u);
    writer_flush(w);
}

static void cmd_reboot(cli_ctx_t *ctx, cli_writer_t *w, int argc, char *argv[])
{
    if (argc == 2 && strcmp(argv[1], "confirm") == 0) {
        out_line(w, "rebooting...");
        if (ctx->services != NULL && ctx->services->reboot != NULL) {
            ctx->services->reboot(ctx->services->ctx);
        }
        return;
    }
    out_line(w, "reboot requires confirmation: type 'reboot confirm'");
}

static void dispatch(cli_ctx_t *ctx, const char *line, cli_write_fn write, void *wctx)
{
    char storage[CLI_LINE_MAX];
    char *argv[CLI_MAX_TOKENS];
    cli_writer_t w = {.write = write, .ctx = wctx, .len = 0u};
    int argc = tokenize(line, storage, sizeof storage, argv, (int)CLI_MAX_TOKENS);
    if (argc == -2) {
        out_line(&w, "syntax error: unterminated quote");
        return;
    }
    if (argc == -1) {
        out_line(&w, "too many arguments");
        return;
    }
    if (argc < 0) {
        out_line(&w, "syntax error");
        return;
    }
    if (argc == 0) {
        return;
    }
    const cli_cmd_t *cmd = NULL;
    for (size_t i = 0u; i < CLI_CMD_COUNT; i++) {
        if (strcmp(argv[0], k_cmds[i].name) == 0) {
            cmd = &k_cmds[i];
            break;
        }
    }
    if (cmd == NULL) {
        out_line(&w, "unknown command '%s' — type help", argv[0]);
        return;
    }
    int args = argc - 1;
    if (args < (int)cmd->min_args || args > (int)cmd->max_args) {
        out_line(&w, "usage: %s", cmd->usage);
        return;
    }
    switch (cmd->id) {
        case CMD_HELP:
            cmd_help(&w);
            break;
        case CMD_INFO:
            cmd_info(ctx, &w);
            break;
        case CMD_STATUS:
            cmd_status(ctx, &w);
            break;
        case CMD_LS:
            cmd_ls(ctx, &w, argc, argv);
            break;
        case CMD_CAT:
            cmd_cat(ctx, &w, argc, argv);
            break;
        case CMD_SURVEY:
            cmd_survey(ctx, &w);
            break;
        case CMD_SELFTEST:
            cmd_selftest(ctx, &w);
            break;
        case CMD_VERSION:
            cmd_version(ctx, &w);
            break;
        case CMD_UPTIME:
            cmd_uptime(ctx, &w);
            break;
        case CMD_ECHO:
            cmd_echo(&w, argc, argv);
            break;
        case CMD_REBOOT:
            cmd_reboot(ctx, &w, argc, argv);
            break;
        case CMD_COUNT:
        default:
            break;
    }
}

/* ---- public API ------------------------------------------------------------------------- */

void cli_init(cli_ctx_t *ctx, const cli_services_t *services)
{
    if (ctx == NULL) {
        return;
    }
    memset(ctx, 0, sizeof *ctx);
    ctx->services = services;
}

void cli_execute_line(cli_ctx_t *ctx, const char *line, cli_write_fn write, void *wctx)
{
    if (ctx == NULL || line == NULL) {
        return;
    }
    if (strlen(line) > CLI_LINE_MAX - 1u) {
        cli_writer_t w = {.write = write, .ctx = wctx, .len = 0u};
        out_line(&w, "line too long (max %u)", (unsigned)(CLI_LINE_MAX - 1u));
        return;
    }
    dispatch(ctx, line, write, wctx);
}

void cli_feed(cli_ctx_t *ctx, const char *data, size_t len, cli_write_fn write, void *wctx)
{
    if (ctx == NULL || data == NULL) {
        return;
    }
    for (size_t i = 0u; i < len; i++) {
        char c = data[i];
        if (c == '\r' || c == '\n') {
            if (ctx->overflow) {
                cli_writer_t w = {.write = write, .ctx = wctx, .len = 0u};
                out_line(&w, "line too long (max %u)", (unsigned)(CLI_LINE_MAX - 1u));
            } else if (ctx->len > 0u) {
                ctx->line[ctx->len] = '\0';
                dispatch(ctx, ctx->line, write, wctx);
            }
            ctx->len = 0u;
            ctx->overflow = false;
            continue;
        }
        if (c == '\b' || c == 0x7F) {
            if (!ctx->overflow && ctx->len > 0u) {
                ctx->len--;
            }
            continue;
        }
        if (c == 0x15) { /* Ctrl-U: clear the line */
            ctx->len = 0u;
            ctx->overflow = false;
            continue;
        }
        if (c == '\t' || (unsigned char)c >= 0x20u) {
            if (!ctx->overflow) {
                if (ctx->len < CLI_LINE_MAX - 1u) {
                    ctx->line[ctx->len++] = c;
                } else {
                    ctx->overflow = true;
                }
            }
        }
        /* Other control bytes are ignored. */
    }
}

typedef struct {
    const cli_io_ops_t *ops;
} io_write_ctx_t;

static void io_write_cb(void *vctx, const char *data, size_t len)
{
    const cli_io_ops_t *ops = ((io_write_ctx_t *)vctx)->ops;
    if (ops == NULL || ops->write == NULL) {
        return;
    }
    size_t off = 0u;
    while (off < len) {
        int n = ops->write(ops->ctx, data + off, len - off, CLI_IO_TIMEOUT_MS);
        if (n <= 0) {
            break;
        }
        size_t take = (size_t)n;
        if (take > len - off) {
            take = len - off;
        }
        off += take;
    }
}

int cli_io_step(cli_ctx_t *ctx, const cli_io_ops_t *ops)
{
    if (ctx == NULL || ops == NULL || ops->read == NULL) {
        return -1;
    }
    char buf[CLI_IO_READ_CHUNK];
    int n = ops->read(ops->ctx, buf, sizeof buf, CLI_IO_TIMEOUT_MS);
    if (n <= 0) {
        return n;
    }
    size_t got = (size_t)n;
    if (got > sizeof buf) {
        got = sizeof buf;
    }
    if (ops->write == NULL) {
        cli_feed(ctx, buf, got, NULL, NULL);
    } else {
        io_write_ctx_t wc = {.ops = ops};
        cli_feed(ctx, buf, got, io_write_cb, &wc);
    }
    return n;
}
