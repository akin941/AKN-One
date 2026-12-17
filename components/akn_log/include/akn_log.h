/*
 * akn_log.h — L1 logging facade over esp_log
 * All firmware code uses AKN_LOG* macros instead of ESP_LOG* directly.
 * The file sink (AKN-0206) sits below the macros: no call site changes.
 */
#pragma once

#include "akn_err.h"
#include "esp_log.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * Initializes the logging subsystem.
 * Must be called before any AKN_LOG* macro.
 * Sets the default log level from Kconfig (CONFIG_LOG_DEFAULT_LEVEL).
 */
void akn_log_init(void);

/*
 * The capture ring (AKN-0206): akn_log_init() also keeps a copy of every
 * console line in a static ring of CONFIG_AKN_LOG_RING_BYTES (0 = off),
 * dropping whole oldest lines when it is full. This moves whole lines,
 * oldest first, into buf (at most max bytes) and returns the count;
 * *dropped (optional) = lines lost since the previous take. Any task. The
 * storage service drains it into the log file; nothing else should.
 */
size_t akn_log_ring_take(char *buf, size_t max, uint32_t *dropped);

/*
 * A copy of the newest whole lines the capture ring holds (at most max bytes, oldest first), left
 * in place: the self-test report's log tail (AKN-0707). Empty (0) when the capture is off or
 * nothing is complete. Any task; a spinlock and a copy of at most max bytes.
 */
size_t akn_log_ring_tail(char *buf, size_t max);

/* Capture-ring statistics (any task): capacity, bytes held, complete lines
 * held and lines dropped since boot. Zeroed when capture is off. */
typedef struct {
    size_t capacity;
    size_t used;
    uint32_t lines;
    uint32_t dropped;
} akn_log_ring_info_t;
void akn_log_ring_info(akn_log_ring_info_t *out);

/**
 * Sets the log level for a specific tag.
 * @param tag The log tag (e.g. "board", "ui", "input")
 * @param level One of ESP_LOG_NONE, ESP_LOG_ERROR, ESP_LOG_WARN, ESP_LOG_INFO, ESP_LOG_DEBUG,
 * ESP_LOG_VERBOSE
 */
void akn_log_set_level(const char *tag, int level);

/*
 * Boot-critical failure (ARCHITECTURE.md §5): logs `panic: <what> failed:
 * <error>` at ERROR, waits 5 s so the line reaches the console, and
 * reboots. Never returns. Used by the composition root (main) for board and
 * display init; a buzzer error pattern is added once akn_buzzer exists
 * (it is L3, so it cannot be called from here without an injected hook).
 */
__attribute__((noreturn)) void akn_panic(const char *what, akn_err_t err);

/*
 * Logging macros — mirror ESP_LOG* but with akn_ prefix.
 * Tags are per-component, lowercase snake_case: "board", "ui", "input", "event", etc.
 *
 * Usage:
 *   AKN_LOGI("board", "SPI bus initialized at %d Hz", freq_hz);
 *   AKN_LOGE("input", "Failed to configure GPIO %d", pin);
 */

/*
 * esp_log_write() adds no formatting of its own — no tag prefix, no
 * timestamp, no trailing newline (see esp_log_write.h). The format string
 * passed to it must already be complete, so the facade prepends the tag
 * and appends "\n" here, once, rather than at every call site.
 */
#define AKN_LOGV(tag, fmt, ...)                                                                  \
    do {                                                                                           \
        if (akn_log_level_allowed(tag, ESP_LOG_VERBOSE)) {                                       \
            esp_log_write(ESP_LOG_VERBOSE, tag, "%s: " fmt "\n", tag, ##__VA_ARGS__);              \
        }                                                                                          \
    } while (0)

#define AKN_LOGD(tag, fmt, ...)                                                                  \
    do {                                                                                           \
        if (akn_log_level_allowed(tag, ESP_LOG_DEBUG)) {                                         \
            esp_log_write(ESP_LOG_DEBUG, tag, "%s: " fmt "\n", tag, ##__VA_ARGS__);                \
        }                                                                                          \
    } while (0)

#define AKN_LOGI(tag, fmt, ...)                                                                  \
    do {                                                                                           \
        if (akn_log_level_allowed(tag, ESP_LOG_INFO)) {                                          \
            esp_log_write(ESP_LOG_INFO, tag, "%s: " fmt "\n", tag, ##__VA_ARGS__);                 \
        }                                                                                          \
    } while (0)

#define AKN_LOGW(tag, fmt, ...)                                                                  \
    do {                                                                                           \
        if (akn_log_level_allowed(tag, ESP_LOG_WARN)) {                                          \
            esp_log_write(ESP_LOG_WARN, tag, "%s: " fmt "\n", tag, ##__VA_ARGS__);                 \
        }                                                                                          \
    } while (0)

#define AKN_LOGE(tag, fmt, ...)                                                                  \
    do {                                                                                           \
        if (akn_log_level_allowed(tag, ESP_LOG_ERROR)) {                                         \
            esp_log_write(ESP_LOG_ERROR, tag, "%s: " fmt "\n", tag, ##__VA_ARGS__);                \
        }                                                                                          \
    } while (0)

/* Internal helper to check if a log level is enabled for a tag */
static inline bool akn_log_level_allowed(const char *tag, int level)
{
    (void)tag;
    return esp_log_level_get(tag) >= level;
}