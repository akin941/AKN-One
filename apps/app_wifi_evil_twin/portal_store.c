/*
 * portal_store.c — bounded capture queue and storage writer for the Wi-Fi
 * Evil Twin app (portal_store.h, TASKS.md AKN-0008, ADR-0059).
 */
#include "portal_store.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "akn_app.h"
#include "akn_log.h"
#include "akn_storage.h"

/* SPSC ring: producer writes s_queue[tail % N] then publishes tail; consumer
 * reads tail, copies the slot, then publishes head. Placed in PSRAM by the
 * app linker fragment. */
static portal_capture_t s_queue[PORTAL_STORE_QUEUE_LEN];
static atomic_uint s_head;
static atomic_uint s_tail;

static atomic_uint s_received;
static atomic_uint s_saved;
static atomic_uint s_failed;
static atomic_uint s_dropped;
static atomic_int s_last_err;
static atomic_bool s_worker_active;

static uint32_t count_slot(uint32_t idx)
{
    return idx % PORTAL_STORE_QUEUE_LEN;
}

void portal_store_name_scan(const char *name, uint32_t *highest)
{
    if (name == NULL || highest == NULL) {
        return;
    }
    if (strlen(name) != 15u || strncmp(name, "portal_", 7u) != 0 ||
        strcmp(name + 11, ".txt") != 0) {
        return;
    }
    uint32_t value = 0u;
    for (size_t i = 7u; i < 11u; i++) {
        char c = name[i];
        if (c < '0' || c > '9') {
            return;
        }
        value = value * 10u + (uint32_t)(c - '0');
    }
    if (value > *highest) {
        *highest = value;
    }
}

akn_err_t portal_store_name_next(uint32_t highest, char *out, size_t cap)
{
    if (out == NULL || cap == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    if (highest >= 9999u) {
        return AKN_ERR_NO_SPACE;
    }
    int n = snprintf(out, cap, "portal_%04lu.txt", (unsigned long)(highest + 1u));
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

void portal_store_reset(void)
{
    atomic_store_explicit(&s_head, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_tail, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_received, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_saved, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_failed, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_dropped, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_last_err, (int)AKN_OK, memory_order_relaxed);
    atomic_store_explicit(&s_worker_active, false, memory_order_relaxed);
}

bool portal_store_enqueue(const portal_capture_t *capture)
{
    if (capture == NULL) {
        return false;
    }
    (void)atomic_fetch_add_explicit(&s_received, 1u, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&s_tail, memory_order_relaxed);
    uint32_t head = atomic_load_explicit(&s_head, memory_order_acquire);
    if (tail - head >= PORTAL_STORE_QUEUE_LEN) {
        (void)atomic_fetch_add_explicit(&s_dropped, 1u, memory_order_relaxed);
        return false;
    }
    s_queue[count_slot(tail)] = *capture;
    atomic_store_explicit(&s_tail, tail + 1u, memory_order_release);
    return true;
}

static bool pop_capture(portal_capture_t *out)
{
    uint32_t head = atomic_load_explicit(&s_head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&s_tail, memory_order_acquire);
    if (head == tail) {
        return false;
    }
    *out = s_queue[count_slot(head)];
    atomic_store_explicit(&s_head, head + 1u, memory_order_release);
    return true;
}

bool portal_store_has_pending(void)
{
    uint32_t head = atomic_load_explicit(&s_head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&s_tail, memory_order_acquire);
    return head != tail;
}

bool portal_store_worker_active(void)
{
    return atomic_load_explicit(&s_worker_active, memory_order_acquire);
}

void portal_store_stats(portal_store_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    uint32_t head = atomic_load_explicit(&s_head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&s_tail, memory_order_acquire);
    out->received = atomic_load_explicit(&s_received, memory_order_relaxed);
    out->saved = atomic_load_explicit(&s_saved, memory_order_relaxed);
    out->failed = atomic_load_explicit(&s_failed, memory_order_relaxed);
    out->dropped = atomic_load_explicit(&s_dropped, memory_order_relaxed);
    out->pending = (tail >= head) ? (tail - head) : 0u;
    out->last_err = (akn_err_t)atomic_load_explicit(&s_last_err, memory_order_relaxed);
}

static bool scan_highest(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    portal_store_name_scan(name, (uint32_t *)ctx);
    return true;
}

static akn_err_t write_capture(const portal_capture_t *capture)
{
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        return (state == AKN_STORAGE_EXPORTED) ? AKN_ERR_BUSY : AKN_ERR_STATE;
    }
    uint32_t highest = 0u;
    akn_err_t err = akn_storage_list(AKN_DIR_CAPTURES, scan_highest, &highest);
    if (err != AKN_OK) {
        return err;
    }
    char name[PORTAL_STORE_NAME_MAX];
    err = portal_store_name_next(highest, name, sizeof name);
    if (err != AKN_OK) {
        return err;
    }
    char text[PORTAL_CAPTURE_LINE_MAX + 2u];
    err = portal_capture_format(capture, text, sizeof text - 1u);
    if (err != AKN_OK) {
        return err;
    }
    size_t len = strlen(text);
    text[len++] = '\n';
    akn_file_t *f = NULL;
    err = akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_WRITE_ATOMIC, &f);
    if (err != AKN_OK) {
        return err;
    }
    err = akn_storage_write(f, text, len);
    if (err != AKN_OK) {
        akn_storage_discard(f);
        return err;
    }
    err = akn_storage_close(f);
    if (err == AKN_OK) {
        AKN_LOGI("portal", "saved %s", name);
    }
    return err;
}

void portal_store_worker(void *ctx)
{
    (void)ctx;
    atomic_store_explicit(&s_worker_active, true, memory_order_release);
    portal_capture_t capture;
    while (!akn_app_worker_should_stop()) {
        if (!pop_capture(&capture)) {
            break;
        }
        akn_err_t err = write_capture(&capture);
        if (err == AKN_OK) {
            (void)atomic_fetch_add_explicit(&s_saved, 1u, memory_order_relaxed);
        } else {
            (void)atomic_fetch_add_explicit(&s_failed, 1u, memory_order_relaxed);
            atomic_store_explicit(&s_last_err, (int)err, memory_order_relaxed);
            AKN_LOGW("portal", "save failed: %s", akn_err_str(err));
        }
    }
    atomic_store_explicit(&s_worker_active, false, memory_order_release);
}
