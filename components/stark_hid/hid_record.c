/*
 * hid_record.c — the USB-HID run record (TASKS.md STARK-1206). See hid_record.h.
 */
#include "hid_record.h"

#include <stdio.h>
#include <string.h>

/* The length snprintf wrote, or 0 when it failed or did not fit in n. */
static size_t written(size_t n, int w)
{
    return (w < 0 || (size_t)w >= n) ? 0u : (size_t)w;
}

stark_err_t hid_record_line(const hid_record_src_t *src, uint32_t *cursor, char *out, size_t n,
                            size_t *len)
{
    if (src == NULL || cursor == NULL || out == NULL || len == NULL || n < HID_RECORD_LINE ||
        src->script == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    int w = 0;
    switch (*cursor) {
        case 0u:
            w = snprintf(out, n, "%s\n", HID_RECORD_HEADER);
            break;
        case 1u:
            w = snprintf(out, n, "script name=%.32s bytes=%lu hash=0x%08lx lines=%lu keys=%lu\n",
                         src->script, (unsigned long)src->bytes, (unsigned long)src->file_hash,
                         (unsigned long)src->lines, (unsigned long)src->keys);
            break;
        case 2u:
            w = snprintf(out, n, "run end=%s keys=%lu ms=%lu line=%u stream=0x%08lx\n",
                         hid_end_str(src->outcome.end), (unsigned long)src->outcome.keys,
                         (unsigned long)src->outcome.ms, (unsigned)src->outcome.line,
                         (unsigned long)src->stream_hash);
            break;
        case 3u:
            w = snprintf(out, n, "-- end --\n");
            break;
        default:
            *len = 0u;
            return STARK_OK;
    }
    *len = written(n, w);
    (*cursor)++;
    return *len > 0u ? STARK_OK : STARK_ERR_INVALID_ARG;
}

stark_err_t hid_record_name(uint32_t number, char *out, size_t n)
{
    if (out == NULL || number == 0u || number > HID_RECORD_NUMBER_MAX || n < HID_RECORD_NAME_MAX) {
        return STARK_ERR_INVALID_ARG;
    }
    (void)snprintf(out, n, "hid_%04lu.txt", (unsigned long)number);
    return STARK_OK;
}

uint32_t hid_record_name_number(const char *name)
{
    if (name == NULL || strlen(name) != 12u || strncmp(name, "hid_", 4) != 0 ||
        strcmp(name + 8, ".txt") != 0) {
        return 0u;
    }
    uint32_t v = 0u;
    for (unsigned i = 4u; i < 8u; i++) {
        if (name[i] < '0' || name[i] > '9') {
            return 0u;
        }
        v = v * 10u + (uint32_t)(name[i] - '0');
    }
    return v;
}

stark_err_t hid_record_name_next(uint32_t highest, char *out, size_t n)
{
    if (highest >= HID_RECORD_NUMBER_MAX) {
        return STARK_ERR_NO_SPACE;
    }
    return hid_record_name(highest + 1u, out, n);
}

uint32_t hid_record_hash(uint32_t h, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    for (size_t i = 0u; i < n; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}
