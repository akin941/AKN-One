/*
 * lf_log.c — the LF read file's lines, names and checksum (TASKS.md STARK-1106). Pure; see
 * lf_log.h and docs/lf-format.md.
 */
#include "lf_log.h"

#include <stdio.h>
#include <string.h>

enum { POS_HEADER = 0, POS_TAG = 1, POS_OW = 2, POS_DEV = 3 };

static stark_err_t emit(size_t n, size_t *len, int w)
{
    if (w < 0 || (size_t)w >= n) {
        return STARK_ERR_NO_SPACE;
    }
    *len = (size_t)w;
    return STARK_OK;
}

static int tag_line(const lf_tag_t *t, char *out, size_t n)
{
    if (t == NULL || t->kind == LF_TAG_NONE) {
        return snprintf(out, n, "tag none\n");
    }
    if (t->kind == LF_TAG_EM4100) {
        return snprintf(out, n, "tag em4100 version=0x%02x id=0x%08lx rate=%u frames=%u\n",
                        (unsigned)t->em.version, (unsigned long)t->em.id, (unsigned)t->em.rate,
                        (unsigned)t->em.frames);
    }
    if (t->hid.h10301) {
        return snprintf(out, n, "tag hid bits=26 facility=%u card=%u frames=%u\n",
                        (unsigned)t->hid.facility, (unsigned)t->hid.card, (unsigned)t->hid.frames);
    }
    return snprintf(out, n, "tag hid bits=%u data=0x%011llx frames=%u\n", (unsigned)t->hid.bits,
                    (unsigned long long)t->hid.data, (unsigned)t->hid.frames);
}

static int dev_line(const lf_ow_dev_t *d, char *out, size_t n)
{
    const char *fam = ow_family_name(d->rom[0]);
    char rom[24];
    (void)snprintf(rom, sizeof rom, "%02x-%02x%02x%02x%02x%02x%02x-%02x", d->rom[0], d->rom[6],
                   d->rom[5], d->rom[4], d->rom[3], d->rom[2], d->rom[1], d->rom[7]);
    if (d->has_temp) {
        int32_t c16 = d->temp.c16;
        uint32_t mag = (uint32_t)(c16 < 0 ? -c16 : c16);
        return snprintf(out, n, "dev rom=%s family=%s temp=%s%lu.%04lu res=%u\n", rom,
                        fam != NULL ? fam : "unknown", c16 < 0 ? "-" : "",
                        (unsigned long)(mag / 16u), (unsigned long)((mag % 16u) * 625u),
                        (unsigned)d->temp.resolution);
    }
    return snprintf(out, n, "dev rom=%s family=%s%s\n", rom, fam != NULL ? fam : "unknown",
                    d->temp_failed ? " temp=failed" : "");
}

stark_err_t lf_log_line(const lf_log_src_t *src, uint32_t *cursor, char *out, size_t n, size_t *len)
{
    if (src == NULL || cursor == NULL || out == NULL || len == NULL || n < LF_LOG_LINE ||
        (src->ndev > 0u && src->dev == NULL)) {
        return STARK_ERR_INVALID_ARG;
    }
    uint32_t at = *cursor;
    size_t ndev = src->scanned != 0 ? src->ndev : 0u;
    uint32_t end = POS_DEV + (uint32_t)ndev;
    int w;
    if (at == POS_HEADER) {
        w = snprintf(out, n, "%s\n", LF_LOG_HEADER);
    } else if (at == POS_TAG) {
        w = tag_line(src->tag, out, n);
    } else if (at == POS_OW) {
        w = src->scanned != 0 ? snprintf(out, n, "onewire devices=%u\n", (unsigned)ndev)
                              : snprintf(out, n, "onewire none\n");
    } else if (at < end) {
        w = dev_line(&src->dev[at - POS_DEV], out, n);
    } else if (at == end) {
        w = snprintf(out, n, "-- end --\n");
    } else {
        *len = 0u;
        return STARK_OK;
    }
    *cursor = at + 1u;
    return emit(n, len, w);
}

stark_err_t lf_log_name(uint32_t number, char *out, size_t n)
{
    if (out == NULL || number == 0u || number > LF_LOG_NUMBER_MAX || n < LF_LOG_NAME_MAX) {
        return STARK_ERR_INVALID_ARG;
    }
    (void)snprintf(out, n, "lf_%04lu.txt", (unsigned long)number);
    return STARK_OK;
}

uint32_t lf_log_name_number(const char *name)
{
    if (name == NULL || strlen(name) != 11u || strncmp(name, "lf_", 3) != 0 ||
        strcmp(name + 7, ".txt") != 0) {
        return 0u;
    }
    uint32_t v = 0u;
    for (unsigned i = 3u; i < 7u; i++) {
        if (name[i] < '0' || name[i] > '9') {
            return 0u;
        }
        v = v * 10u + (uint32_t)(name[i] - '0');
    }
    return v;
}

stark_err_t lf_log_name_next(uint32_t highest, char *out, size_t n)
{
    if (highest >= LF_LOG_NUMBER_MAX) {
        return STARK_ERR_NO_SPACE;
    }
    return lf_log_name(highest + 1u, out, n);
}

uint32_t lf_log_hash(uint32_t h, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}
