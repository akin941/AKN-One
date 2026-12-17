/*
 * akn_err.c — error string implementation
 * The switch is intentionally exhaustive (no default) so that adding
 * a new enum value without a corresponding case produces a compiler warning
 * (with -Wswitch-enum) or error (with -Werror=switch-enum).
 */
#include "akn_err.h"

const char *akn_err_str(akn_err_t err)
{
    switch (err) {
        case AKN_OK:
            return "OK";
        case AKN_ERR_INVALID_ARG:
            return "Invalid argument";
        case AKN_ERR_NO_MEM:
            return "Out of memory";
        case AKN_ERR_TIMEOUT:
            return "Timeout";
        case AKN_ERR_NOT_FOUND:
            return "Not found";
        case AKN_ERR_NOT_SUPPORTED:
            return "Not supported";
        case AKN_ERR_BUSY:
            return "Busy";
        case AKN_ERR_IO:
            return "I/O error";
        case AKN_ERR_STATE:
            return "Invalid state";
        case AKN_ERR_NO_SPACE:
            return "No space";
        case AKN_ERR_CANCELLED:
            return "Cancelled";
    }
    /* Unreachable if all enum values are handled; GCC/Clang warn with -Wswitch-enum */
    return "Unknown error";
}