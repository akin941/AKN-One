/*
 * storage_files_core.c — the file manager's pure rules (storage_files_core.h).
 */
#include "storage_files_core.h"
#include <stdio.h>
#include <string.h>

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static int name_cmp(const char *a, const char *b)
{
    size_t i = 0;
    for (; a[i] != '\0' && b[i] != '\0'; i++) {
        char la = lower(a[i]);
        char lb = lower(b[i]);
        if (la != lb) {
            return (unsigned char)la < (unsigned char)lb ? -1 : 1;
        }
    }
    if (a[i] != '\0' || b[i] != '\0') {
        return a[i] != '\0' ? 1 : -1;
    }
    return strcmp(a, b);
}

void fm_entry_sort(fm_entry_t *entries, size_t n)
{
    if (entries == NULL) {
        return;
    }
    for (size_t i = 1; i < n; i++) {
        fm_entry_t key = entries[i];
        size_t j = i;
        while (j > 0 && name_cmp(entries[j - 1].name, key.name) > 0) {
            entries[j] = entries[j - 1];
            j--;
        }
        entries[j] = key;
    }
}

bool fm_name_valid(const char *name)
{
    if (name == NULL) {
        return false;
    }
    size_t n = strlen(name);
    if (n == 0 || n > FM_ENTRY_NAME_MAX || name[0] == '.') {
        return false;
    }
    if (n >= 4 && strcmp(name + n - 4, ".tmp") == 0) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '_' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

/* One-decimal scaled value in tenths, rounded (no floating point). */
static uint32_t tenths(uint64_t value, uint64_t unit)
{
    uint64_t t = (value * 10u + unit / 2u) / unit;
    return t > UINT32_MAX ? UINT32_MAX : (uint32_t)t;
}

void fm_format_size(uint32_t bytes, char *buf, size_t n)
{
    if (buf == NULL || n == 0) {
        return;
    }
    if (bytes < 1024u) {
        (void)snprintf(buf, n, "%lu B", (unsigned long)bytes);
    } else if (bytes < 1024u * 1024u) {
        uint32_t t = tenths(bytes, 1024u);
        (void)snprintf(buf, n, "%lu.%lu KB", (unsigned long)(t / 10u),
                       (unsigned long)(t % 10u));
    } else {
        uint32_t t = tenths(bytes, 1024u * 1024u);
        (void)snprintf(buf, n, "%lu.%lu MB", (unsigned long)(t / 10u),
                       (unsigned long)(t % 10u));
    }
}

void fm_format_space(uint64_t free_bytes, uint64_t total_bytes, char *buf, size_t n)
{
    if (buf == NULL || n == 0) {
        return;
    }
    if (total_bytes >= 1024u * 1024u) {
        uint32_t f = tenths(free_bytes, 1024u * 1024u);
        uint32_t t = tenths(total_bytes, 1024u * 1024u);
        (void)snprintf(buf, n, "%lu.%lu/%lu.%lu MB free", (unsigned long)(f / 10u),
                       (unsigned long)(f % 10u), (unsigned long)(t / 10u),
                       (unsigned long)(t % 10u));
    } else {
        (void)snprintf(buf, n, "%lu/%lu kB free", (unsigned long)(free_bytes / 1024u),
                       (unsigned long)(total_bytes / 1024u));
    }
}

const char *fm_dir_label(akn_dir_t dir)
{
    switch (dir) {
        case AKN_DIR_CAPTURES:
            return "captures";
        case AKN_DIR_LOGS:
            return "logs";
        case AKN_DIR_APPS:
            return "apps";
        case AKN_DIR_CONFIG:
            return "config";
        case AKN_DIR_SCRIPTS:
            return "scripts";
    }
    return "?";
}

const char *fm_storage_note(akn_storage_state_t state)
{
    if (state == AKN_STORAGE_MOUNTED) {
        return NULL;
    }
    if (state == AKN_STORAGE_EXPORTED) {
        return "storage exported over USB";
    }
    return "storage unavailable";
}

bool fm_export_name(unsigned number, char *out, size_t n)
{
    if (out == NULL || n == 0 || number < 1u || number > 9999u) {
        return false;
    }
    return snprintf(out, n, "export_%04u.txt", number) < (int)n;
}

unsigned fm_export_parse(const char *name)
{
    if (name == NULL || strlen(name) != 15u || strncmp(name, "export_", 7u) != 0 ||
        strcmp(name + 11, ".txt") != 0) {
        return 0u;
    }
    unsigned value = 0u;
    for (int i = 7; i < 11; i++) {
        if (name[i] < '0' || name[i] > '9') {
            return 0u;
        }
        value = value * 10u + (unsigned)(name[i] - '0');
    }
    return value >= 1u && value <= 9999u ? value : 0u;
}

static bool byte_is_binary(uint8_t b)
{
    if (b == '\n' || b == '\r' || b == '\t') {
        return false;
    }
    return b < 0x20u || b == 0x7Fu;
}

static void preview_emit(fm_preview_t *out, const char *line, size_t len, bool *full)
{
    if (out->count >= FM_PREVIEW_LINES) {
        out->truncated = true;
        *full = true;
        return;
    }
    if (len >= FM_LINE_CHARS) {
        len = FM_LINE_CHARS - 1u;
    }
    memcpy(out->lines[out->count], line, len);
    out->lines[out->count][len] = '\0';
    out->count++;
}

void fm_preview_build(const uint8_t *data, size_t len, uint32_t file_size, int cols,
                      fm_preview_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    if (data == NULL) {
        len = 0;
    }
    if (len > FM_PREVIEW_BYTES) {
        len = FM_PREVIEW_BYTES; /* the caller reads at most FM_PREVIEW_BYTES anyway */
    }
    for (size_t i = 0; i < len; i++) {
        if (byte_is_binary(data[i])) {
            out->binary = true;
            out->truncated = file_size > len;
            return;
        }
    }
    if (cols <= 0) {
        cols = 36;
    }
    if (cols >= (int)FM_LINE_CHARS) {
        cols = (int)FM_LINE_CHARS - 1;
    }
    char cur[FM_LINE_CHARS];
    size_t cur_len = 0;
    bool full = false;
    bool just_wrapped = false;
    for (size_t i = 0; i < len && !full; i++) {
        char c = (char)data[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            if (cur_len > 0 || !just_wrapped) {
                preview_emit(out, cur, cur_len, &full);
            }
            cur_len = 0;
            just_wrapped = false;
            continue;
        }
        just_wrapped = false;
        if (c == '\t') {
            c = ' ';
        }
        cur[cur_len++] = c;
        if ((int)cur_len >= cols) {
            preview_emit(out, cur, cur_len, &full);
            cur_len = 0;
            just_wrapped = true;
        }
    }
    if (!full && cur_len > 0) {
        preview_emit(out, cur, cur_len, &full);
    }
    if (file_size > (uint32_t)len) {
        out->truncated = true;
    }
}
