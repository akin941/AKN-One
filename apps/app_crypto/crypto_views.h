/*
 * crypto_views.h — pure view model of the Crypto app (TASKS.md AKN-0018
 * AC 3/5): the tool table, default inputs and the result screen's lines.
 * All computations go through crypto_core; random bytes are passed in from
 * the platform RNG port. No drawing, no ESP-IDF; host-tested.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CV_INPUT_MAX   96u
#define CV_LINES_MAX   24u
#define CV_LINE_CHARS  56u /* 50 cells on 320 px + NUL */
#define CV_RANDOM_BYTES 16u

typedef enum {
    CV_SHA256 = 0,
    CV_SHA512,
    CV_MD5,
    CV_B64_ENCODE,
    CV_B64_DECODE,
    CV_HEX_ENCODE,
    CV_HEX_DECODE,
    CV_RANDOM,
    CV_TOOL_COUNT
} crypto_tool_t;

typedef struct {
    const char *label;        /* menu row */
    const char *token;        /* log token */
    const char *default_input;
    const char *alphabet;     /* editor alphabet */
    bool needs_input;
} cv_tool_desc_t;

const cv_tool_desc_t *cv_tool_desc(crypto_tool_t tool);

/*
 * Builds the result screen's lines for `tool` on `input` (NUL-terminated).
 * For CV_RANDOM, `random`/`rlen` are the bytes already read from the
 * platform RNG. Long values are wrapped at `cols` cells (clamped to
 * 1..CV_LINE_CHARS-1). Returns the number of lines written (at most
 * CV_LINES_MAX); every line is NUL-terminated.
 */
size_t cv_format_lines(crypto_tool_t tool, const char *input, const uint8_t *random, size_t rlen,
                       int cols, char lines[CV_LINES_MAX][CV_LINE_CHARS]);
