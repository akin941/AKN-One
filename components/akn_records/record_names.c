/*
 * record_names.c — the whitelisted read-only record name rules shared by the
 * Web UI and the Serial CLI (TASKS.md AKN-0039, ADR-0087). Pure C, no
 * allocation. Moved here from web_http_core.c so there is one whitelist.
 */
#include "akn_records.h"

#include <string.h>

static bool starts_with(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

static bool ends_with(const char *s, const char *suffix)
{
    size_t n = strlen(s);
    size_t m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}

bool akn_record_name_valid(const char *name, akn_record_dir_t *dir_out)
{
    if (name == NULL) {
        return false;
    }
    size_t n = strlen(name);
    if (n == 0u || n > AKN_RECORD_NAME_MAX || name[0] == '.') {
        return false;
    }
    for (size_t i = 0u; i < n; i++) {
        char c = name[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) {
            return false; /* rejects '/', backslash, spaces, unicode and control bytes */
        }
    }
    if (ends_with(name, ".tmp") || strstr(name, "..") != NULL) {
        return false;
    }
    /* captures/: portal_*.txt, wps_result_*.txt, *.22000 */
    if ((starts_with(name, "portal_") && ends_with(name, ".txt") && n > 11u) ||
        (starts_with(name, "wps_result_") && ends_with(name, ".txt") && n > 15u) ||
        (ends_with(name, ".22000") && n > 6u)) {
        if (dir_out != NULL) {
            *dir_out = AKN_RECORD_DIR_CAPTURES;
        }
        return true;
    }
    /* logs/: wifi_*.txt (saved survey), uart_*.log */
    if ((starts_with(name, "wifi_") && ends_with(name, ".txt") && n > 9u) ||
        (starts_with(name, "uart_") && ends_with(name, ".log") && n > 9u)) {
        if (dir_out != NULL) {
            *dir_out = AKN_RECORD_DIR_LOGS;
        }
        return true;
    }
    return false;
}

const char *akn_record_dir_name(akn_record_dir_t dir)
{
    return (dir == AKN_RECORD_DIR_LOGS) ? "logs" : "captures";
}
