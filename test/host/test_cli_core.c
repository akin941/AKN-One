/*
 * test_cli_core.c — host tests for the pure Serial CLI core (TASKS.md
 * AKN-0039, ADR-0087): line buffer/editing, tokenizer, command table and
 * argument rules, whitelist/traversal/cat 4096-byte limit, survey table,
 * selftest, reboot confirmation, bounded/UTF-8-safe output framing and the
 * port poll step over fake I/O.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "cli_core.h"

static void setup_fixtures(void);

void setUp(void)
{
    setup_fixtures();
}

void tearDown(void) {}

/* ---- output capture with frame/UTF-8 checks ------------------------------------------- */

typedef struct {
    char data[16384];
    size_t len;
    size_t chunks;
    size_t max_chunk;
    bool overflow;
    bool check_utf8;
    bool utf8_split;
    int expected_cont;
} cap_t;

static cap_t g_out;
static bool g_want_utf8;

static void cap_reset(void)
{
    memset(&g_out, 0, sizeof g_out);
    g_out.check_utf8 = g_want_utf8;
}

static void cap_write(void *ctx, const char *data, size_t len)
{
    (void)ctx;
    g_out.chunks++;
    if (len > g_out.max_chunk) {
        g_out.max_chunk = len;
    }
    if (len > CLI_OUT_FRAME_MAX) {
        g_out.overflow = true;
    }
    if (g_out.len + len < sizeof g_out.data) {
        memcpy(g_out.data + g_out.len, data, len);
        g_out.len += len;
    } else {
        g_out.overflow = true;
    }
    if (g_out.check_utf8) {
        for (size_t i = 0u; i < len; i++) {
            unsigned char c = (unsigned char)data[i];
            if (g_out.expected_cont > 0) {
                if ((c & 0xC0u) != 0x80u) {
                    g_out.utf8_split = true;
                } else {
                    g_out.expected_cont--;
                }
            } else if ((c & 0xE0u) == 0xC0u) {
                g_out.expected_cont = 1;
            } else if ((c & 0xF0u) == 0xE0u) {
                g_out.expected_cont = 2;
            } else if ((c & 0xF8u) == 0xF0u) {
                g_out.expected_cont = 3;
            }
        }
        if (g_out.expected_cont > 0) {
            g_out.utf8_split = true; /* frame ends mid-sequence */
        }
    }
}

static const char *out_str(void)
{
    g_out.data[g_out.len] = '\0';
    return g_out.data;
}

/* ---- fake data and services ------------------------------------------------------------ */

static uint8_t g_exact[4096];
static uint8_t g_big[4097];
static uint8_t g_utf8[300];
static const uint8_t g_bin[300] = {
    0x00, 'A', 0xFF, 0x00, 'B', 0x80, 0x7F, 0x00, 'C', 0x01,
};

static const char k_survey_line[] = "# akn-one wifi survey v2\n";

typedef struct {
    akn_record_dir_t dir;
    const char *name;
    const uint8_t *data;
    uint32_t len;
} fake_file_t;

static const fake_file_t k_files[] = {
    {AKN_RECORD_DIR_CAPTURES, "portal_0001.txt", (const uint8_t *)"hello", 5u},
    {AKN_RECORD_DIR_CAPTURES, "wps_result_0002.txt", (const uint8_t *)"PIN!", 4u},
    {AKN_RECORD_DIR_CAPTURES, "node_pmkid_0001.22000", (const uint8_t *)"WPA", 3u},
    {AKN_RECORD_DIR_CAPTURES, "secret.txt", (const uint8_t *)"bad", 3u},
    {AKN_RECORD_DIR_CAPTURES, "exact.22000", g_exact, 4096u},
    {AKN_RECORD_DIR_CAPTURES, "big.22000", g_big, 4097u},
    {AKN_RECORD_DIR_CAPTURES, "utf8.22000", g_utf8, 300u},
    {AKN_RECORD_DIR_CAPTURES, "bin.22000", g_bin, 300u},
    {AKN_RECORD_DIR_LOGS, "wifi_0041.txt", (const uint8_t *)k_survey_line,
     (uint32_t)(sizeof k_survey_line - 1u)},
    {AKN_RECORD_DIR_LOGS, "uart_0001.log", (const uint8_t *)"uart", 4u},
    {AKN_RECORD_DIR_LOGS, "akn.log", (const uint8_t *)"bad", 3u},
};

static bool g_storage_absent;
static bool g_no_survey;
static bool g_no_selftest;
static int g_reboot_calls;

static void setup_fixtures(void)
{
    memset(g_exact, 'A', sizeof g_exact);
    memset(g_big, 'A', sizeof g_big);
    g_big[4096] = 'B';
    for (size_t i = 0u; i < 100u; i++) {
        g_utf8[i * 3u] = 0xE2u;
        g_utf8[i * 3u + 1u] = 0x82u;
        g_utf8[i * 3u + 2u] = 0xACu;
    }
    g_storage_absent = false;
    g_no_survey = false;
    g_no_selftest = false;
    g_reboot_calls = 0;
}

static void fake_info(void *ctx, cli_info_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    (void)snprintf(out->fw_version, sizeof out->fw_version, "v1.2.3-gabc1234");
    (void)snprintf(out->fw_commit, sizeof out->fw_commit, "abc1234");
    (void)snprintf(out->build_time, sizeof out->build_time, "Dec 18 2026 10:00:00");
    (void)snprintf(out->board, sizeof out->board, "devkitc1-kit");
    (void)snprintf(out->reset_reason, sizeof out->reset_reason, "poweron");
    out->uptime_s = 42u;
    out->heap_free = 123456u;
    out->heap_min = 120000u;
}

static void fake_storage(void *ctx, cli_storage_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    if (g_storage_absent) {
        (void)snprintf(out->state, sizeof out->state, "no card");
        out->mounted = false;
        return;
    }
    (void)snprintf(out->state, sizeof out->state, "mounted");
    out->mounted = true;
    out->total_kb = 1000u;
    out->free_kb = 400u;
}

static void fake_survey(void *ctx, akn_record_survey_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    if (g_no_survey) {
        return;
    }
    out->available = true;
    (void)snprintf(out->source, sizeof out->source, "logs/wifi_0041.txt");
    out->count = 2u;
    akn_record_ap_t *a = &out->aps[0];
    (void)snprintf(a->ssid, sizeof a->ssid, "LabNet");
    (void)snprintf(a->bssid, sizeof a->bssid, "00:11:22:33:44:55");
    a->channel = 6u;
    a->rssi = -42;
    (void)snprintf(a->security, sizeof a->security, "WPA2-PSK");
    (void)snprintf(a->wps, sizeof a->wps, "enabled");
    (void)snprintf(a->pmf, sizeof a->pmf, "capable");
    akn_record_ap_t *b = &out->aps[1];
    b->hidden = true;
    (void)snprintf(b->ssid, sizeof b->ssid, "(hidden)");
    (void)snprintf(b->bssid, sizeof b->bssid, "00:11:22:33:44:66");
    b->channel = 11u;
    b->rssi = -70;
    (void)snprintf(b->security, sizeof b->security, "unknown");
    (void)snprintf(b->wps, sizeof b->wps, "n/a");
    (void)snprintf(b->pmf, sizeof b->pmf, "n/a");
}

static bool fake_selftest(void *ctx, cli_selftest_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    if (g_no_selftest) {
        return false;
    }
    out->count = 2u;
    (void)snprintf(out->rows[0].name, sizeof out->rows[0].name, "RAM");
    (void)snprintf(out->rows[0].result, sizeof out->rows[0].result, "pass");
    (void)snprintf(out->rows[0].evidence, sizeof out->rows[0].evidence, "32768 B");
    out->rows[0].ms = 12u;
    (void)snprintf(out->rows[1].name, sizeof out->rows[1].name, "Storage");
    (void)snprintf(out->rows[1].result, sizeof out->rows[1].result, "skip");
    (void)snprintf(out->rows[1].evidence, sizeof out->rows[1].evidence, "no card");
    out->rows[1].ms = 0u;
    return true;
}

typedef struct {
    akn_record_dir_t dir;
    cli_file_visit_fn visit;
    void *vctx;
} list_wrap_t;

static bool list_wrap_cb(const char *name, uint32_t size, void *ctx)
{
    list_wrap_t *w = ctx;
    return w->visit(w->dir, name, size, w->vctx);
}

static cli_store_status_t fake_list(void *ctx, akn_record_dir_t dir, cli_file_visit_fn visit,
                                    void *vctx)
{
    (void)ctx;
    if (g_storage_absent) {
        return CLI_STORE_UNAVAILABLE;
    }
    if (visit == NULL) {
        return CLI_STORE_IO;
    }
    list_wrap_t w = {.dir = dir, .visit = visit, .vctx = vctx};
    for (size_t i = 0u; i < sizeof k_files / sizeof k_files[0]; i++) {
        if (k_files[i].dir != dir) {
            continue;
        }
        if (!list_wrap_cb(k_files[i].name, k_files[i].len, &w)) {
            break;
        }
    }
    return CLI_STORE_OK;
}

static cli_store_status_t fake_read(void *ctx, akn_record_dir_t dir, const char *name,
                                    uint32_t max_bytes, cli_write_fn emit, void *emit_ctx,
                                    uint32_t *file_size)
{
    (void)ctx;
    if (g_storage_absent) {
        return CLI_STORE_UNAVAILABLE;
    }
    for (size_t i = 0u; i < sizeof k_files / sizeof k_files[0]; i++) {
        const fake_file_t *f = &k_files[i];
        if (f->dir != dir || strcmp(f->name, name) != 0) {
            continue;
        }
        *file_size = f->len;
        if (f->len > max_bytes) {
            return CLI_STORE_TOO_LARGE;
        }
        for (size_t off = 0u; off < f->len;) {
            size_t n = f->len - off;
            if (n > 50u) {
                n = 50u;
            }
            emit(emit_ctx, (const char *)f->data + off, n);
            off += n;
        }
        return CLI_STORE_OK;
    }
    return CLI_STORE_NOT_FOUND;
}

static void fake_reboot(void *ctx)
{
    (void)ctx;
    g_reboot_calls++;
}

static const cli_services_t k_services = {
    .ctx = NULL,
    .info = fake_info,
    .storage = fake_storage,
    .survey = fake_survey,
    .selftest = fake_selftest,
    .list = fake_list,
    .read = fake_read,
    .reboot = fake_reboot,
};

static cli_ctx_t s_ctx;

static void run(const char *input)
{
    cap_reset();
    cli_init(&s_ctx, &k_services);
    cli_feed(&s_ctx, input, strlen(input), cap_write, NULL);
}

/* ---- tests ----------------------------------------------------------------------------- */

static void test_help_and_command_table(void)
{
    run("help\n");
    TEST_ASSERT_FALSE(g_out.overflow);
    TEST_ASSERT_TRUE(g_out.max_chunk <= CLI_OUT_FRAME_MAX);
    const char *o = out_str();
    TEST_ASSERT_NOT_NULL(strstr(o, "commands:\n"));
    TEST_ASSERT_NOT_NULL(strstr(o, "help"));
    TEST_ASSERT_NOT_NULL(strstr(o, "info"));
    TEST_ASSERT_NOT_NULL(strstr(o, "status"));
    TEST_ASSERT_NOT_NULL(strstr(o, "ls [dir]"));
    TEST_ASSERT_NOT_NULL(strstr(o, "cat <file>"));
    TEST_ASSERT_NOT_NULL(strstr(o, "survey"));
    TEST_ASSERT_NOT_NULL(strstr(o, "selftest"));
    TEST_ASSERT_NOT_NULL(strstr(o, "version"));
    TEST_ASSERT_NOT_NULL(strstr(o, "uptime"));
    TEST_ASSERT_NOT_NULL(strstr(o, "echo <text>"));
    TEST_ASSERT_NOT_NULL(strstr(o, "reboot confirm"));
}

static void test_unknown_command_exact(void)
{
    run("frobnicate\n");
    TEST_ASSERT_EQUAL_STRING("unknown command 'frobnicate' — type help\n", out_str());
}

static void test_info_version_uptime(void)
{
    run("info\n");
    TEST_ASSERT_EQUAL_STRING("firmware: v1.2.3-gabc1234\n"
                             "commit: abc1234\n"
                             "build: Dec 18 2026 10:00:00\n"
                             "board: devkitc1-kit\n"
                             "uptime: 42 s\n"
                             "heap: 123456 bytes free (min 120000)\n"
                             "reset: poweron\n",
                             out_str());
    run("version\n");
    TEST_ASSERT_EQUAL_STRING("akn-one v1.2.3-gabc1234\n"
                             "commit: abc1234\n"
                             "build: Dec 18 2026 10:00:00\n",
                             out_str());
    run("uptime\n");
    TEST_ASSERT_EQUAL_STRING("uptime: 42 s\n", out_str());
}

static void test_status(void)
{
    run("status\n");
    TEST_ASSERT_EQUAL_STRING("uptime: 42 s\n"
                             "heap: 123456 bytes free (min 120000)\n"
                             "storage: mounted (400/1000 KB free)\n"
                             "last survey: logs/wifi_0041.txt (2 APs)\n",
                             out_str());
    g_no_survey = true;
    run("status\n");
    TEST_ASSERT_NOT_NULL(strstr(out_str(), "last survey: none\n"));
    g_no_survey = false;
    g_storage_absent = true;
    run("status\n");
    TEST_ASSERT_NOT_NULL(strstr(out_str(), "storage: no card\n"));
}

static void test_tokenizer_echo_quotes_and_errors(void)
{
    run("echo hello world\n");
    TEST_ASSERT_EQUAL_STRING("hello world\n", out_str());
    run("echo   \"hello   world\"\n");
    TEST_ASSERT_EQUAL_STRING("hello   world\n", out_str());
    run("echo 'a b'   c\n");
    TEST_ASSERT_EQUAL_STRING("a b c\n", out_str());
    run("echo \"\"\n");
    TEST_ASSERT_EQUAL_STRING("\n", out_str());
    run("echo\t tabbed\ttext\n");
    TEST_ASSERT_EQUAL_STRING("tabbed text\n", out_str());
    run("echo \"unterminated\n");
    TEST_ASSERT_EQUAL_STRING("syntax error: unterminated quote\n", out_str());
    run("echo\n");
    TEST_ASSERT_EQUAL_STRING("usage: echo <text>\n", out_str());
    /* 17 tokens > CLI_MAX_TOKENS */
    run("echo a b c d e f g h i j k l m n o p q\n");
    TEST_ASSERT_EQUAL_STRING("too many arguments\n", out_str());
}

static void test_argument_rules(void)
{
    run("cat\n");
    TEST_ASSERT_EQUAL_STRING("usage: cat <file>\n", out_str());
    run("cat a b\n");
    TEST_ASSERT_EQUAL_STRING("usage: cat <file>\n", out_str());
    run("ls a b\n");
    TEST_ASSERT_EQUAL_STRING("usage: ls [dir]\n", out_str());
    run("help x\n");
    TEST_ASSERT_EQUAL_STRING("usage: help\n", out_str());
    run("info x\n");
    TEST_ASSERT_EQUAL_STRING("usage: info\n", out_str());
    run("reboot a b\n");
    TEST_ASSERT_EQUAL_STRING("usage: reboot confirm\n", out_str());
}

static void test_ls_root_and_dirs(void)
{
    run("ls\n");
    TEST_ASSERT_EQUAL_STRING("captures/ 7 files\nlogs/ 2 files\n", out_str());
    run("ls captures\n");
    const char *o = out_str();
    TEST_ASSERT_NOT_NULL(strstr(o, "captures/portal_0001.txt  5 bytes\n"));
    TEST_ASSERT_NOT_NULL(strstr(o, "captures/wps_result_0002.txt  4 bytes\n"));
    TEST_ASSERT_NOT_NULL(strstr(o, "captures/node_pmkid_0001.22000  3 bytes\n"));
    TEST_ASSERT_NULL(strstr(o, "secret.txt"));
    run("ls logs/\n");
    o = out_str();
    TEST_ASSERT_NOT_NULL(strstr(o, "logs/wifi_0041.txt"));
    TEST_ASSERT_NOT_NULL(strstr(o, "logs/uart_0001.log  4 bytes\n"));
    TEST_ASSERT_NULL(strstr(o, "akn.log"));
    run("ls apps\n");
    TEST_ASSERT_EQUAL_STRING("unknown directory 'apps' (use captures or logs)\n", out_str());
    g_storage_absent = true;
    run("ls\n");
    TEST_ASSERT_EQUAL_STRING("storage unavailable: no card\n", out_str());
    run("ls captures\n");
    TEST_ASSERT_EQUAL_STRING("storage unavailable: no card\n", out_str());
}

static void test_cat_whitelist_traversal_and_missing(void)
{
    run("cat portal_0001.txt\n");
    TEST_ASSERT_EQUAL_STRING("hello\n", out_str());
    run("cat captures/portal_0001.txt\n");
    TEST_ASSERT_EQUAL_STRING("hello\n", out_str());
    run("cat logs/portal_0001.txt\n");
    TEST_ASSERT_EQUAL_STRING("not allowed: logs/portal_0001.txt\n", out_str());
    run("cat ../portal_0001.txt\n");
    TEST_ASSERT_EQUAL_STRING("not allowed: ../portal_0001.txt\n", out_str());
    run("cat secret.txt\n");
    TEST_ASSERT_EQUAL_STRING("not allowed: secret.txt\n", out_str());
    run("cat captures/secret.txt\n");
    TEST_ASSERT_EQUAL_STRING("not allowed: captures/secret.txt\n", out_str());
    run("cat /etc/passwd\n");
    TEST_ASSERT_EQUAL_STRING("not allowed: /etc/passwd\n", out_str());
    run("cat portal_9999.txt\n");
    TEST_ASSERT_EQUAL_STRING("file not found: portal_9999.txt\n", out_str());
    g_storage_absent = true;
    run("cat portal_0001.txt\n");
    TEST_ASSERT_EQUAL_STRING("storage unavailable: no card\n", out_str());
}

static void test_cat_4096_byte_limit(void)
{
    g_out.check_utf8 = false;
    run("cat exact.22000\n");
    TEST_ASSERT_FALSE(g_out.overflow);
    TEST_ASSERT_EQUAL_size_t(4097u, g_out.len);
    TEST_ASSERT_EQUAL_INT('A', g_out.data[4095]);
    TEST_ASSERT_EQUAL_INT('\n', g_out.data[4096]);
    TEST_ASSERT_TRUE(g_out.max_chunk <= CLI_OUT_FRAME_MAX);
    run("cat big.22000\n");
    TEST_ASSERT_EQUAL_STRING("file too large (4097 bytes > 4096)\n", out_str());
}

static void test_cat_binary_and_utf8_framing(void)
{
    g_want_utf8 = true;
    run("cat utf8.22000\n");
    g_want_utf8 = false;
    TEST_ASSERT_FALSE(g_out.overflow);
    TEST_ASSERT_FALSE(g_out.utf8_split);
    TEST_ASSERT_EQUAL_size_t(301u, g_out.len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(g_utf8, (const uint8_t *)g_out.data, sizeof g_utf8);
    TEST_ASSERT_EQUAL_INT('\n', g_out.data[300]);
    TEST_ASSERT_TRUE(g_out.max_chunk <= CLI_OUT_FRAME_MAX);

    run("cat bin.22000\n");
    TEST_ASSERT_FALSE(g_out.overflow);
    TEST_ASSERT_EQUAL_size_t(301u, g_out.len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(g_bin, (const uint8_t *)g_out.data, 10u);
    TEST_ASSERT_EQUAL_INT('\n', g_out.data[300]);
    TEST_ASSERT_TRUE(g_out.max_chunk <= CLI_OUT_FRAME_MAX);
}

static void test_survey_table_and_no_data(void)
{
    run("survey\n");
    const char *o = out_str();
    TEST_ASSERT_NOT_NULL(strstr(o, "survey: logs/wifi_0041.txt (2 APs)\n"));
    TEST_ASSERT_NOT_NULL(strstr(o, "SSID"));
    TEST_ASSERT_NOT_NULL(strstr(o, "BSSID"));
    TEST_ASSERT_NOT_NULL(strstr(o, "RSSI"));
    TEST_ASSERT_NOT_NULL(strstr(o, "LabNet"));
    TEST_ASSERT_NOT_NULL(strstr(o, "00:11:22:33:44:55"));
    TEST_ASSERT_NOT_NULL(strstr(o, "WPA2-PSK"));
    TEST_ASSERT_NOT_NULL(strstr(o, "enabled"));
    TEST_ASSERT_NOT_NULL(strstr(o, "capable"));
    TEST_ASSERT_NOT_NULL(strstr(o, "(hidden)"));
    TEST_ASSERT_NOT_NULL(strstr(o, "unknown"));
    g_no_survey = true;
    run("survey\n");
    TEST_ASSERT_EQUAL_STRING("no survey data\n", out_str());
}

static void test_selftest(void)
{
    run("selftest\n");
    const char *o = out_str();
    TEST_ASSERT_NOT_NULL(strstr(o, "selftest: 2 checks"));
    TEST_ASSERT_NOT_NULL(strstr(o, "RAM"));
    TEST_ASSERT_NOT_NULL(strstr(o, "pass"));
    TEST_ASSERT_NOT_NULL(strstr(o, "32768 B"));
    TEST_ASSERT_NOT_NULL(strstr(o, "Storage"));
    TEST_ASSERT_NOT_NULL(strstr(o, "skip"));
    TEST_ASSERT_NOT_NULL(strstr(o, "no card"));
    g_no_selftest = true;
    run("selftest\n");
    TEST_ASSERT_EQUAL_STRING("selftest: unavailable\n", out_str());
}

static void test_reboot_requires_confirm(void)
{
    g_reboot_calls = 0;
    run("reboot\n");
    TEST_ASSERT_EQUAL_STRING("reboot requires confirmation: type 'reboot confirm'\n",
                             out_str());
    TEST_ASSERT_EQUAL_INT(0, g_reboot_calls);
    run("reboot now\n");
    TEST_ASSERT_EQUAL_STRING("reboot requires confirmation: type 'reboot confirm'\n",
                             out_str());
    TEST_ASSERT_EQUAL_INT(0, g_reboot_calls);
    run("reboot confirm\n");
    TEST_ASSERT_EQUAL_STRING("rebooting...\n", out_str());
    TEST_ASSERT_EQUAL_INT(1, g_reboot_calls);
}

static void test_line_editing_and_chunked_feed(void)
{
    run("ec\bcho hi\r\n");
    TEST_ASSERT_EQUAL_STRING("hi\n", out_str());
    run("junk here\x15" "echo ok\n");
    TEST_ASSERT_EQUAL_STRING("ok\n", out_str());
    run("echo crlf\r\n");
    TEST_ASSERT_EQUAL_STRING("crlf\n", out_str());
    run("ec\b\b\b\n");
    TEST_ASSERT_EQUAL_STRING("", out_str());
    /* split across two feed calls */
    cap_reset();
    cli_init(&s_ctx, &k_services);
    cli_feed(&s_ctx, "echo sp", 7u, cap_write, NULL);
    TEST_ASSERT_EQUAL_size_t(0u, g_out.len);
    cli_feed(&s_ctx, "lit\r", 4u, cap_write, NULL);
    TEST_ASSERT_EQUAL_STRING("split\n", out_str());
    /* two commands in one chunk */
    cap_reset();
    cli_init(&s_ctx, &k_services);
    cli_feed(&s_ctx, "echo one\necho two\n", 18u, cap_write, NULL);
    TEST_ASSERT_EQUAL_STRING("one\ntwo\n", out_str());
}

static void test_too_long_line(void)
{
    char buf[270];
    memset(buf, 'x', 260u);
    buf[260] = '\n';
    buf[261] = '\0';
    cap_reset();
    cli_init(&s_ctx, &k_services);
    cli_feed(&s_ctx, buf, 261u, cap_write, NULL);
    TEST_ASSERT_EQUAL_STRING("line too long (max 255)\n", out_str());
    /* the next line still works */
    run("echo after\n");
    TEST_ASSERT_EQUAL_STRING("after\n", out_str());
}

typedef struct {
    const char *chunks[4];
    size_t lens[4];
    int count;
    int idx;
    char out[512];
    size_t out_len;
    uint32_t last_timeout;
    int write_calls;
} fio_t;

static int fio_read(void *ctx, char *buf, size_t cap, uint32_t timeout_ms)
{
    fio_t *io = ctx;
    io->last_timeout = timeout_ms;
    if (io->idx >= io->count) {
        return 0;
    }
    size_t n = io->lens[io->idx];
    if (n > cap) {
        n = cap;
    }
    memcpy(buf, io->chunks[io->idx], n);
    io->idx++;
    return (int)n;
}

static int fio_write(void *ctx, const char *buf, size_t len, uint32_t timeout_ms)
{
    fio_t *io = ctx;
    (void)timeout_ms;
    io->write_calls++;
    size_t take = len > 3u ? 3u : len; /* partial writes exercise the loop */
    if (io->out_len + take <= sizeof io->out) {
        memcpy(io->out + io->out_len, buf, take);
        io->out_len += take;
    }
    return (int)take;
}

static void test_cli_io_step_fake_io(void)
{
    fio_t io;
    memset(&io, 0, sizeof io);
    io.chunks[0] = "ec";
    io.lens[0] = 2u;
    io.chunks[1] = "ho split\r";
    io.lens[1] = 10u;
    io.count = 2;
    const cli_io_ops_t ops = {.ctx = &io, .read = fio_read, .write = fio_write};
    cli_init(&s_ctx, &k_services);
    TEST_ASSERT_EQUAL_INT(2, cli_io_step(&s_ctx, &ops));
    TEST_ASSERT_EQUAL_UINT32(CLI_IO_TIMEOUT_MS, io.last_timeout);
    TEST_ASSERT_EQUAL_size_t(0u, io.out_len);
    TEST_ASSERT_EQUAL_INT(10, cli_io_step(&s_ctx, &ops));
    io.out[io.out_len] = '\0';
    TEST_ASSERT_EQUAL_STRING("split\n", io.out);
    TEST_ASSERT_TRUE(io.write_calls > 1);
    TEST_ASSERT_EQUAL_INT(0, cli_io_step(&s_ctx, &ops));
    TEST_ASSERT_EQUAL_INT(-1, cli_io_step(NULL, &ops));
    TEST_ASSERT_EQUAL_INT(-1, cli_io_step(&s_ctx, NULL));
}

int main(void)
{
    setup_fixtures();
    UNITY_BEGIN();
    RUN_TEST(test_help_and_command_table);
    RUN_TEST(test_unknown_command_exact);
    RUN_TEST(test_info_version_uptime);
    RUN_TEST(test_status);
    RUN_TEST(test_tokenizer_echo_quotes_and_errors);
    RUN_TEST(test_argument_rules);
    RUN_TEST(test_ls_root_and_dirs);
    RUN_TEST(test_cat_whitelist_traversal_and_missing);
    RUN_TEST(test_cat_4096_byte_limit);
    RUN_TEST(test_cat_binary_and_utf8_framing);
    RUN_TEST(test_survey_table_and_no_data);
    RUN_TEST(test_selftest);
    RUN_TEST(test_reboot_requires_confirm);
    RUN_TEST(test_line_editing_and_chunked_feed);
    RUN_TEST(test_too_long_line);
    RUN_TEST(test_cli_io_step_fake_io);
    return UNITY_END();
}
