/*
 * crypto_views.c — the Crypto app's pure tool table and result lines.
 */
#include "crypto_views.h"
#include <stdio.h>
#include <string.h>
#include "crypto_core.h"

#define CV_ALPHA \
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+/=-_.@!#$%&*"

/* Alphabet matching the storage name rule where a text is used as a file
 * name; the general alphabet covers Base64/HEX characters too. */
static const cv_tool_desc_t k_tools[CV_TOOL_COUNT] = {
    [CV_SHA256] = {"SHA-256", "sha256", "abc", CV_ALPHA, true},
    [CV_SHA512] = {"SHA-512", "sha512", "abc", CV_ALPHA, true},
    [CV_MD5] = {"MD5 (legacy)", "md5", "abc", CV_ALPHA, true},
    [CV_B64_ENCODE] = {"Base64 encode", "b64enc", "hello", CV_ALPHA, true},
    [CV_B64_DECODE] = {"Base64 decode", "b64dec", "aGVsbG8=", CV_ALPHA, true},
    [CV_HEX_ENCODE] = {"HEX encode", "hexenc", "hi", CV_ALPHA, true},
    [CV_HEX_DECODE] = {"HEX decode", "hexdec", "6869", CV_ALPHA, true},
    [CV_RANDOM] = {"Random bytes", "random", "", CV_ALPHA, false},
};

const cv_tool_desc_t *cv_tool_desc(crypto_tool_t tool)
{
    return (unsigned)tool < CV_TOOL_COUNT ? &k_tools[tool] : NULL;
}

static size_t add_line(char lines[CV_LINES_MAX][CV_LINE_CHARS], size_t count, const char *s)
{
    if (count >= CV_LINES_MAX) {
        return count;
    }
    (void)snprintf(lines[count], CV_LINE_CHARS, "%s", s);
    return count + 1u;
}

static size_t add_wrapped(char lines[CV_LINES_MAX][CV_LINE_CHARS], size_t count, const char *s,
                          int cols)
{
    if (cols <= 0) {
        cols = 36;
    }
    if (cols >= (int)CV_LINE_CHARS) {
        cols = (int)CV_LINE_CHARS - 1;
    }
    size_t len = strlen(s);
    do {
        size_t n = len > (size_t)cols ? (size_t)cols : len;
        if (count < CV_LINES_MAX) {
            memcpy(lines[count], s, n);
            lines[count][n] = '\0';
            count++;
        }
        s += n;
        len -= n;
    } while (len > 0u);
    return count;
}

static size_t add_prefixed(char lines[CV_LINES_MAX][CV_LINE_CHARS], size_t count, const char *prefix,
                           const char *value, int cols)
{
    if (cols <= 0) {
        cols = 36;
    }
    if (cols >= (int)CV_LINE_CHARS) {
        cols = (int)CV_LINE_CHARS - 1;
    }
    size_t plen = strlen(prefix);
    if (plen >= (size_t)cols) {
        return add_wrapped(lines, count, value, cols);
    }
    size_t vlen = strlen(value);
    size_t room = (size_t)cols - plen;
    if (room > vlen) {
        room = vlen;
    }
    if (count < CV_LINES_MAX) {
        memcpy(lines[count], prefix, plen);
        memcpy(lines[count] + plen, value, room);
        lines[count][plen + room] = '\0';
        count++;
    }
    /* First chunk carries the prefix; continuation chunks wrap the value. */
    if (room >= vlen) {
        return count;
    }
    return add_wrapped(lines, count, value + room, cols);
}

static size_t add_digest(char lines[CV_LINES_MAX][CV_LINE_CHARS], size_t count, const char *head,
                         const uint8_t *digest, size_t dlen, int cols)
{
    char hex[CRYPTO_SHA512_LEN * 2u + 1u];
    if (crypto_digest_hex(digest, dlen, hex, sizeof hex) < 0) {
        return add_line(lines, count, "error: digest buffer");
    }
    count = add_line(lines, count, head);
    return add_wrapped(lines, count, hex, cols);
}

static size_t format_result(crypto_tool_t tool, const char *input, const uint8_t *random,
                            size_t rlen, int cols, char lines[CV_LINES_MAX][CV_LINE_CHARS])
{
    size_t count = 0u;
    char line[CV_LINE_CHARS];
    char hex[CV_INPUT_MAX * 2u + 1u];
    const char *in = input != NULL ? input : "";
    if (cols <= 0) {
        cols = 36;
    }
    if (cols >= (int)CV_LINE_CHARS) {
        cols = (int)CV_LINE_CHARS - 1;
    }

    if (tool == CV_RANDOM) {
        if (random == NULL || rlen == 0u) {
            return add_line(lines, count, "error: rng unavailable");
        }
        if (rlen > CV_RANDOM_BYTES) {
            rlen = CV_RANDOM_BYTES;
        }
        if (crypto_hex_encode(random, rlen, hex, sizeof hex) < 0) {
            return add_line(lines, count, "error: buffer");
        }
        count = add_line(lines, count, "Random bytes (platform RNG):");
        count = add_wrapped(lines, count, hex, cols);
        (void)snprintf(line, sizeof line, "Bytes: %u", (unsigned)rlen);
        count = add_line(lines, count, line);
        return count;
    }

    count = add_prefixed(lines, count, "Input: ", in, cols);

    uint8_t digest[CRYPTO_SHA512_LEN];
    switch (tool) {
        case CV_SHA256:
            crypto_sha256((const uint8_t *)in, strlen(in), digest);
            return add_digest(lines, count, "SHA-256:", digest, CRYPTO_SHA256_LEN, cols);
        case CV_SHA512:
            crypto_sha512((const uint8_t *)in, strlen(in), digest);
            return add_digest(lines, count, "SHA-512:", digest, CRYPTO_SHA512_LEN, cols);
        case CV_MD5:
            crypto_md5((const uint8_t *)in, strlen(in), digest);
            count = add_digest(lines, count, "MD5 (legacy):", digest, CRYPTO_MD5_LEN, cols);
            return add_line(lines, count, "legacy checksum, not security");
        case CV_B64_ENCODE: {
            size_t need = ((strlen(in) + 2u) / 3u) * 4u + 1u;
            if (need > sizeof hex) {
                return add_line(lines, count, "error: input too long");
            }
            int n = crypto_base64_encode((const uint8_t *)in, strlen(in), hex, sizeof hex);
            if (n < 0) {
                return add_line(lines, count, "error: encode failed");
            }
            count = add_line(lines, count, "Base64:");
            return add_wrapped(lines, count, hex, cols);
        }
        case CV_B64_DECODE: {
            uint8_t out[CV_INPUT_MAX];
            size_t olen = 0u;
            if (crypto_base64_decode(in, out, sizeof out, &olen) != 0) {
                return add_line(lines, count, "error: invalid base64");
            }
            char ascii[CV_INPUT_MAX + 1u];
            (void)crypto_bytes_to_ascii(out, olen, ascii, sizeof ascii);
            count = add_prefixed(lines, count, "Decoded: ", ascii, cols);
            (void)snprintf(line, sizeof line, "Bytes: %u", (unsigned)olen);
            return add_line(lines, count, line);
        }
        case CV_HEX_ENCODE: {
            size_t need = strlen(in) * 2u + 1u;
            if (need > sizeof hex) {
                return add_line(lines, count, "error: input too long");
            }
            if (crypto_hex_encode((const uint8_t *)in, strlen(in), hex, sizeof hex) < 0) {
                return add_line(lines, count, "error: encode failed");
            }
            return add_prefixed(lines, count, "HEX: ", hex, cols);
        }
        case CV_HEX_DECODE: {
            uint8_t out[CV_INPUT_MAX];
            size_t olen = 0u;
            if (crypto_hex_decode(in, out, sizeof out, &olen) != 0) {
                return add_line(lines, count, "error: invalid hex");
            }
            char ascii[CV_INPUT_MAX + 1u];
            (void)crypto_bytes_to_ascii(out, olen, ascii, sizeof ascii);
            count = add_prefixed(lines, count, "ASCII: ", ascii, cols);
            (void)snprintf(line, sizeof line, "Bytes: %u", (unsigned)olen);
            return add_line(lines, count, line);
        }
        case CV_RANDOM:
        case CV_TOOL_COUNT:
            break;
    }
    return add_line(lines, count, "error: unknown tool");
}

size_t cv_format_lines(crypto_tool_t tool, const char *input, const uint8_t *random, size_t rlen,
                       int cols, char lines[CV_LINES_MAX][CV_LINE_CHARS])
{
    for (size_t i = 0; i < CV_LINES_MAX; i++) {
        lines[i][0] = '\0';
    }
    return format_result(tool, input, random, rlen, cols, lines);
}
