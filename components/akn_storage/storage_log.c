/*
 * storage_log.c — the log file writer (storage_log.h).
 */
#include "storage_log.h"
#include <stdio.h>
#include <string.h>
#include "log_rotate.h"
#include "akn_storage.h"
#include "storage_file.h"

#define LOG_NAME "akn.log"

static storage_log_take_fn s_take;
static uint32_t s_limit;
static unsigned s_files;
static bool s_size_known;
static uint32_t s_size;
static uint32_t s_written;
static bool s_announced;
static char s_chunk[1024];

void storage_log_init(storage_log_take_fn take, uint32_t limit_bytes, unsigned files)
{
    s_take = take;
    s_limit = limit_bytes;
    s_files = files < 1 ? 1 : (files > LOG_ROTATE_MAX_FILES ? LOG_ROTATE_MAX_FILES : files);
    storage_log_on_mount();
}

void storage_log_on_mount(void)
{
    s_size_known = false;
    s_size = 0;
    s_written = 0;
    s_announced = false;
}

uint32_t storage_log_written(void)
{
    return s_written;
}

static bool ok_or_missing(akn_err_t err)
{
    return err == AKN_OK || err == AKN_ERR_NOT_FOUND;
}

/* Rotates if appending `add` would pass the limit; false if a step failed. */
static bool rotate(uint32_t add)
{
    log_rotate_step_t steps[LOG_ROTATE_MAX_FILES];
    size_t n = log_rotate_plan(s_size, add, s_limit, s_files, steps, LOG_ROTATE_MAX_FILES);
    for (size_t i = 0; i < n; i++) {
        char from[24];
        char to[24];
        log_rotate_name(steps[i].from, from, sizeof from);
        akn_err_t err;
        if (steps[i].to < 0) {
            err = akn_storage_remove(AKN_DIR_LOGS, from);
        } else {
            log_rotate_name(steps[i].to, to, sizeof to);
            err = storage_files_rename(AKN_DIR_LOGS, from, to);
        }
        if (!ok_or_missing(err)) {
            return false; /* the next flush tries again */
        }
    }
    if (n > 0) {
        s_size = 0;
    }
    return true;
}

static akn_err_t append(const char *marker, size_t marker_len, size_t n)
{
    akn_file_t *f = NULL;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_LOGS, LOG_NAME, AKN_FILE_APPEND, &f));
    akn_err_t err = akn_storage_write(f, marker, marker_len);
    if (err == AKN_OK) {
        err = akn_storage_write(f, s_chunk, n);
    }
    akn_err_t cerr = akn_storage_close(f);
    return err != AKN_OK ? err : cerr;
}

akn_err_t storage_log_flush(bool *first)
{
    if (first != NULL) {
        *first = false;
    }
    if (s_take == NULL) {
        return AKN_OK;
    }
    for (;;) {
        uint32_t dropped = 0;
        size_t n = s_take(s_chunk, sizeof s_chunk, &dropped);
        char marker[48] = "";
        if (dropped > 0) {
            (void)snprintf(marker, sizeof marker, "--- %u log lines dropped ---\n",
                           (unsigned)dropped);
        }
        size_t marker_len = strlen(marker);
        if (n == 0 && marker_len == 0) {
            return AKN_OK;
        }
        if (!s_size_known) {
            akn_err_t err = storage_files_size(AKN_DIR_LOGS, LOG_NAME, &s_size);
            if (err == AKN_ERR_NOT_FOUND) {
                s_size = 0;
            } else if (err != AKN_OK) {
                return err;
            }
            s_size_known = true;
        }
        uint32_t add = (uint32_t)(n + marker_len);
        (void)rotate(add); /* on failure: append to the existing file */
        akn_err_t err = append(marker, marker_len, n);
        if (err != AKN_OK) {
            s_size_known = false; /* unknown after a failed write */
            return err;
        }
        s_size += add;
        s_written += add;
        if (!s_announced && first != NULL) {
            *first = true;
        }
        s_announced = true;
    }
}
