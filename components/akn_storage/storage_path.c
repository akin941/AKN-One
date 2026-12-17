/*
 * storage_path.c — name rules, path building, errno mapping
 * (storage_path.h). Pure.
 */
#include "storage_path.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static const char *const k_dirs[] = {"captures", "logs", "apps", "config", "scripts"};

const char *storage_dir_name(akn_dir_t dir)
{
    return (unsigned)dir < sizeof k_dirs / sizeof k_dirs[0] ? k_dirs[dir] : NULL;
}

bool storage_name_valid(const char *name)
{
    if (name == NULL || name[0] == '\0' || name[0] == '.') {
        return false;
    }
    size_t n = strlen(name);
    if (n > STORAGE_NAME_MAX || (n >= 4 && strcmp(name + n - 4, ".tmp") == 0)) {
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

akn_err_t storage_dir_path(const char *root, akn_dir_t dir, char *out, size_t out_len)
{
    const char *d = storage_dir_name(dir);
    if (root == NULL || d == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    int n = snprintf(out, out_len, "%s/akn/%s", root, d);
    return n >= 0 && (size_t)n < out_len ? AKN_OK : AKN_ERR_INVALID_ARG;
}

akn_err_t storage_path_build(const char *root, akn_dir_t dir, const char *name, bool tmp,
                               char *out, size_t out_len)
{
    if (!storage_name_valid(name)) {
        return AKN_ERR_INVALID_ARG;
    }
    AKN_CHECK_RET(storage_dir_path(root, dir, out, out_len));
    size_t used = strlen(out);
    int n = snprintf(out + used, out_len - used, "/%s%s", name, tmp ? ".tmp" : "");
    return n >= 0 && (size_t)n < out_len - used ? AKN_OK : AKN_ERR_INVALID_ARG;
}

akn_err_t storage_map_errno(int e)
{
    switch (e) {
        case ENOSPC:
            return AKN_ERR_NO_SPACE;
        case ENOENT:
            return AKN_ERR_NOT_FOUND;
        case EEXIST:
            return AKN_ERR_STATE;
        case EINVAL:
        case ENAMETOOLONG:
            return AKN_ERR_INVALID_ARG;
        default:
            return AKN_ERR_IO;
    }
}
