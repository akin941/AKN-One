/*
 * akn_err.h — L1 error codes, header-only, no dependencies
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

/**
 * AKN error codes.
 * Values are stable and must not be reordered.
 */
typedef enum {
    AKN_OK = 0,
    AKN_ERR_INVALID_ARG,
    AKN_ERR_NO_MEM,
    AKN_ERR_TIMEOUT,
    AKN_ERR_NOT_FOUND,
    AKN_ERR_NOT_SUPPORTED,
    AKN_ERR_BUSY,
    AKN_ERR_IO,
    AKN_ERR_STATE,
    AKN_ERR_NO_SPACE,  /* storage full (AKN-0203) */
    AKN_ERR_CANCELLED, /* stopped on request before it finished (AKN-1505) */
} akn_err_t;

/**
 * Returns a human-readable string for the given error code.
 * The returned string is statically allocated and must not be freed.
 */
const char *akn_err_str(akn_err_t err);

/**
 * Checks a condition and returns the error code if false.
 * Usage: AKN_CHECK(ptr != NULL, AKN_ERR_INVALID_ARG);
 */
#define AKN_CHECK(cond, err)                                                                     \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            return (err);                                                                          \
        }                                                                                          \
    } while (0)

/**
 * Evaluates an expression that returns akn_err_t and returns early on error.
 * Usage: AKN_CHECK_RET(akn_something());
 */
#define AKN_CHECK_RET(expr)                                                                      \
    do {                                                                                           \
        akn_err_t _err = (expr);                                                                 \
        if (_err != AKN_OK) {                                                                    \
            return _err;                                                                           \
        }                                                                                          \
    } while (0)
