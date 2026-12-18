/*
 * node_pmkid_save.c — captures/node_pmkid_NNNN.22000 writer with byte-exact
 * read-back validation (AKN-0032, ADR-0079). Uses the storage file API.
 */
#include "node_pmkid_save.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "akn_storage.h"

static const char k_prefix[] = "node_pmkid_";
static const char k_suffix[] = ".22000";
#define PREFIX_LEN (sizeof(k_prefix) - 1u)
#define SUFFIX_LEN (sizeof(k_suffix) - 1u)

bool node_pmkid_save_parse_name(const char *name, uint32_t *index)
{
    if (name == NULL || index == NULL) {
        return false;
    }
    size_t len = strlen(name);
    if (len != PREFIX_LEN + 4u + SUFFIX_LEN) {
        return false;
    }
    if (memcmp(name, k_prefix, PREFIX_LEN) != 0 ||
        memcmp(name + PREFIX_LEN + 4u, k_suffix, SUFFIX_LEN) != 0) {
        return false;
    }
    uint32_t v = 0u;
    for (size_t i = 0u; i < 4u; i++) {
        char c = name[PREFIX_LEN + i];
        if (c < '0' || c > '9') {
            return false;
        }
        v = v * 10u + (uint32_t)(c - '0');
    }
    if (v < 1u || v > 9999u) {
        return false;
    }
    *index = v;
    return true;
}

static bool scan_highest(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    uint32_t idx = 0u;
    uint32_t *highest = ctx;
    if (node_pmkid_save_parse_name(name, &idx) && idx > *highest) {
        *highest = idx;
    }
    return true;
}

static akn_err_t write_all(const node_link_pmkid_t *pmkid, const char *name)
{
    akn_file_t *f = NULL;
    akn_err_t err = akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_WRITE_ATOMIC, &f);
    if (err != AKN_OK) {
        return err;
    }
    for (uint8_t i = 0u; i < pmkid->count && err == AKN_OK; i++) {
        const node_link_pmkid_finding_t *fd = &pmkid->findings[i];
        if (fd->line_len == 0u || fd->line_len > NODE_PROTO_PMKID_LINE_MAX) {
            err = AKN_ERR_INVALID_ARG;
            break;
        }
        err = akn_storage_write(f, fd->line, (size_t)fd->line_len);
        if (err == AKN_OK) {
            err = akn_storage_write(f, "\n", 1u);
        }
    }
    if (err != AKN_OK) {
        akn_storage_discard(f);
        return err;
    }
    return akn_storage_close(f);
}

static akn_err_t validate_file(const node_link_pmkid_t *pmkid, const char *name)
{
    akn_file_t *f = NULL;
    akn_err_t err = akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_READ, &f);
    if (err != AKN_OK) {
        return err;
    }
    static EXT_RAM_BSS_ATTR char buf[NODE_PROTO_PMKID_LINE_MAX + 1u];
    for (uint8_t i = 0u; i < pmkid->count && err == AKN_OK; i++) {
        const node_link_pmkid_finding_t *fd = &pmkid->findings[i];
        size_t got = 0u;
        err = akn_storage_read(f, buf, (size_t)fd->line_len, &got);
        if (err == AKN_OK && (got != (size_t)fd->line_len ||
                              memcmp(buf, fd->line, (size_t)fd->line_len) != 0)) {
            err = AKN_ERR_IO;
        }
        if (err == AKN_OK) {
            char nl = 0;
            got = 0u;
            err = akn_storage_read(f, &nl, 1u, &got);
            if (err == AKN_OK && (got != 1u || nl != '\n')) {
                err = AKN_ERR_IO;
            }
        }
    }
    if (err == AKN_OK) {
        char extra = 0;
        size_t got = 0u;
        err = akn_storage_read(f, &extra, 1u, &got);
        if (err == AKN_OK && got != 0u) {
            err = AKN_ERR_IO;
        }
    }
    (void)akn_storage_close(f);
    return err;
}

akn_err_t node_pmkid_save_findings(const node_link_pmkid_t *pmkid, char *path_out,
                                   size_t path_cap, uint32_t *saved_count)
{
    if (pmkid == NULL || path_out == NULL || path_cap == 0u || pmkid->count == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    path_out[0] = '\0';
    if (pmkid->count > NODE_LINK_PMKID_MAX_FINDINGS) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        return (state == AKN_STORAGE_EXPORTED) ? AKN_ERR_BUSY : AKN_ERR_STATE;
    }
    uint32_t highest = 0u;
    akn_err_t err = akn_storage_list(AKN_DIR_CAPTURES, scan_highest, &highest);
    if (err != AKN_OK) {
        return err;
    }
    uint32_t index = highest + 1u;
    if (index > 9999u) {
        return AKN_ERR_NO_SPACE;
    }
    char name[NODE_PMKID_SAVE_NAME_MAX + 1u];
    int wrote = snprintf(name, sizeof name, "%s%04lu%s", k_prefix, (unsigned long)index, k_suffix);
    if (wrote < 0 || (size_t)wrote >= sizeof name) {
        return AKN_ERR_NO_SPACE;
    }
    err = write_all(pmkid, name);
    if (err != AKN_OK) {
        (void)akn_storage_remove(AKN_DIR_CAPTURES, name);
        return err;
    }
    err = validate_file(pmkid, name);
    if (err != AKN_OK) {
        (void)akn_storage_remove(AKN_DIR_CAPTURES, name);
        return err;
    }
    int p = snprintf(path_out, path_cap, "captures/%s", name);
    if (p < 0 || (size_t)p >= path_cap) {
        path_out[0] = '\0';
        return AKN_ERR_NO_SPACE;
    }
    if (saved_count != NULL) {
        *saved_count = pmkid->count;
    }
    return AKN_OK;
}
