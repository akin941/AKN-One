/*
 * ir_profile.c — `.ir` profile names (ir_profile.h). Pure.
 */
#include "ir_profile.h"
#include <stdio.h>
#include <string.h>

static bool allowed(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '.' || c == '_' || c == '-';
}

bool ir_profile_base_valid(const char *base, const char **why)
{
    const char *reason = NULL;
    if (base == NULL || base[0] == '\0') {
        reason = "empty";
    } else if (strlen(base) > IR_PROFILE_BASE_MAX) {
        reason = "too long";
    } else if (base[0] == '.') {
        reason = "starts with .";
    } else {
        for (const char *p = base; *p != '\0'; p++) {
            if (!allowed(*p)) {
                reason = "bad char";
                break;
            }
        }
    }
    if (why != NULL) {
        *why = reason;
    }
    return reason == NULL;
}

akn_err_t ir_profile_build(const char *base, char *out, size_t len, const char **why)
{
    if (!ir_profile_base_valid(base, why) || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    int n = snprintf(out, len, "%s.ir", base);
    if (n < 0 || (size_t)n >= len) {
        if (why != NULL) {
            *why = "too long";
        }
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

bool ir_profile_name_valid(const char *name)
{
    if (name == NULL) {
        return false;
    }
    size_t n = strlen(name);
    if (n < 4 || n > IR_PROFILE_NAME_MAX || strcmp(name + n - 3, ".ir") != 0) {
        return false;
    }
    char base[IR_PROFILE_BASE_MAX + 1];
    if (n - 3 > IR_PROFILE_BASE_MAX) {
        return false;
    }
    memcpy(base, name, n - 3);
    base[n - 3] = '\0';
    return ir_profile_base_valid(base, NULL);
}

bool ir_profile_base_of(const char *name, char *out, size_t len)
{
    if (out == NULL || len == 0 || !ir_profile_name_valid(name)) {
        return false;
    }
    size_t n = strlen(name) - 3;
    if (n + 1 > len) {
        return false;
    }
    memcpy(out, name, n);
    out[n] = '\0';
    return true;
}

static char lower_ascii(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

bool ir_profile_same_name(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    while (*a != '\0' && *b != '\0') {
        if (lower_ascii(*a) != lower_ascii(*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == *b;
}
