/*
 * cli_core.h — pure, ESP-IDF-free core of the AKN ONE Serial CLI (TASKS.md
 * AKN-0039, ADR-0087). Host-tested: line buffer with CR/LF submit, backspace
 * and Ctrl-U clear; whitespace/quote tokenizer; fixed command table with
 * argument rules; bounded line-framed output writer (frames of at most 256
 * bytes, binary-safe and never splitting a UTF-8 sequence); and a poll-step
 * helper the port drives with its USB-Serial/JTAG read/write primitives.
 *
 * Every command is read-only: no command starts a radio, transmits, writes
 * or deletes storage. Data comes from the injected cli_services_t hooks, so
 * host tests use fake I/O and the target port wires akn_diag / akn_storage /
 * akn_board (cli_services.c). No secrets are handled here.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "akn_records.h"

#define CLI_LINE_MAX       256u /* input line buffer incl. NUL (max 255 chars) */
#define CLI_OUT_FRAME_MAX  256u /* max bytes in one output write frame */
#define CLI_MAX_TOKENS     16u  /* command + arguments */
#define CLI_CAT_MAX        4096u /* `cat` prints at most 4 KB */
#define CLI_IO_READ_CHUNK  128u /* bytes read per port poll step */
#define CLI_IO_TIMEOUT_MS  50u  /* port read/write timeout */
#define CLI_SELFTEST_MAX   12u  /* registered self-test rows reported */

typedef void (*cli_write_fn)(void *ctx, const char *data, size_t len);

typedef struct {
    char state[24];
    bool mounted;
    uint32_t total_kb;
    uint32_t free_kb;
} cli_storage_t;

typedef struct {
    char fw_version[32];
    char fw_commit[32];
    char build_time[32];
    char board[32];
    char reset_reason[24];
    uint32_t uptime_s;
    uint32_t heap_free;
    uint32_t heap_min;
} cli_info_t;

typedef bool (*cli_file_visit_fn)(akn_record_dir_t dir, const char *name, uint32_t size,
                                  void *ctx);

typedef enum {
    CLI_STORE_OK = 0,
    CLI_STORE_NOT_FOUND,
    CLI_STORE_TOO_LARGE,
    CLI_STORE_UNAVAILABLE,
    CLI_STORE_IO,
} cli_store_status_t;

typedef struct {
    char name[16];
    char result[10];
    char evidence[49];
    uint32_t ms;
} cli_selftest_row_t;

typedef struct {
    uint8_t count;
    cli_selftest_row_t rows[CLI_SELFTEST_MAX];
} cli_selftest_t;

/*
 * Read-only data hooks installed by the port. All are optional except info()
 * (a NULL hook makes the dependent command report "unavailable"); the core
 * never calls a filesystem, radio or clock itself.
 *
 * read(): stream a whitelisted file to emit() without logging. When the file
 * is larger than max_bytes, emit NOTHING, set *file_size to the full size and
 * return CLI_STORE_TOO_LARGE. Otherwise copy up to max_bytes, set *file_size
 * and return CLI_STORE_OK.
 */
typedef struct {
    void *ctx;
    void (*info)(void *ctx, cli_info_t *out);
    void (*storage)(void *ctx, cli_storage_t *out);
    void (*survey)(void *ctx, akn_record_survey_t *out);
    bool (*selftest)(void *ctx, cli_selftest_t *out);
    cli_store_status_t (*list)(void *ctx, akn_record_dir_t dir, cli_file_visit_fn visit,
                               void *vctx);
    cli_store_status_t (*read)(void *ctx, akn_record_dir_t dir, const char *name,
                               uint32_t max_bytes, cli_write_fn emit, void *emit_ctx,
                               uint32_t *file_size);
    void (*reboot)(void *ctx);
} cli_services_t;

/*
 * CLI state. Large scratch tables live in the caller's object (the port
 * places it in PSRAM; host tests use a static object), so a command needs no
 * 4 KB stack buffer.
 */
typedef struct {
    char line[CLI_LINE_MAX];
    size_t len;
    bool overflow;
    const cli_services_t *services;
    akn_record_survey_t survey;
    cli_selftest_t selftest;
} cli_ctx_t;

/* Reset the line buffer and attach the services table (may be NULL). */
void cli_init(cli_ctx_t *ctx, const cli_services_t *services);

/*
 * Feed raw input bytes from the port. CR or LF submits the line (CRLF's LF
 * then submits an empty line, which prints nothing); backspace (0x08/0x7F)
 * removes the last character; Ctrl-U (0x15) clears the line; bytes past 255
 * mark the line too long and it is refused at submit without running.
 * Output is written through write() in frames of at most CLI_OUT_FRAME_MAX
 * bytes. Output is not logged.
 */
void cli_feed(cli_ctx_t *ctx, const char *data, size_t len, cli_write_fn write, void *wctx);

/* Execute one already-complete line (no trailing newline). */
void cli_execute_line(cli_ctx_t *ctx, const char *line, cli_write_fn write, void *wctx);

/* Port transport table for cli_io_step(): read returns bytes > 0, 0 on
 * timeout and < 0 on error; write returns bytes accepted (> 0) or <= 0. */
typedef int (*cli_io_read_fn)(void *ctx, char *buf, size_t cap, uint32_t timeout_ms);
typedef int (*cli_io_write_fn)(void *ctx, const char *buf, size_t len, uint32_t timeout_ms);

typedef struct {
    void *ctx;
    cli_io_read_fn read;
    cli_io_write_fn write;
} cli_io_ops_t;

/*
 * One poll step: read up to CLI_IO_READ_CHUNK bytes (waiting at most
 * timeout_ms), feed them to cli_feed() and write any response through ops.
 * Returns the byte count read (0 on timeout/idle, < 0 on error/NULL args).
 */
int cli_io_step(cli_ctx_t *ctx, const cli_io_ops_t *ops);
