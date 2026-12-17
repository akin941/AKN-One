/*
 * akn_diag.c — the diagnostics sampler (akn_diag.h). Target-only; the
 * arithmetic and formatting are diag_core.c (host-tested).
 */
#include "akn_diag.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "diag_core.h"
#include "selftest_svc.h"
#include "esp_app_desc.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "akn_fwupdate.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "akn_event.h"
#include "akn_hal_esp.h"
#include "akn_log.h"

#define DIAG_MAX_TASKS 16
#define HEAP_CAPS      (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

static esp_timer_handle_t s_timer;
static akn_diag_ui_fn s_ui_source;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static akn_diag_snapshot_t s_snap;
static uint32_t s_prev_frames;
static uint64_t s_prev_us;
static uint32_t s_samples;
static TaskStatus_t s_status[DIAG_MAX_TASKS];
static TaskStatus_t s_cpu_status[DIAG_MAX_TASKS];
static uint32_t s_prev_idle;
static uint32_t s_prev_total;
static bool s_cpu_prev;
static uint32_t s_flash_total;
static uint32_t s_flash_app_used;
static uint32_t s_flash_app_slot;

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* Length of the running app image, read once from the partition header (same
 * bounded header walk as the self-test's flash check). */
static void flash_info_init(void)
{
    uint32_t chip = 0;
    if (esp_flash_get_size(NULL, &chip) == ESP_OK) {
        s_flash_total = chip;
    }
    uint32_t app_off = 0;
    uint32_t app_size = 0;
    if (akn_fwupdate_running_slot(&app_off, &app_size) != AKN_OK || app_size == 0u) {
        return;
    }
    s_flash_app_slot = app_size;
    uint8_t hdr[24];
    if (esp_flash_read(NULL, hdr, app_off, sizeof hdr) != ESP_OK || hdr[0] != 0xE9u ||
        hdr[1] == 0u || hdr[1] > 16u) {
        return;
    }
    uint32_t pos = (uint32_t)sizeof hdr;
    for (uint32_t seg = 0; seg < hdr[1]; seg++) {
        uint8_t sh[8];
        if (pos > s_flash_app_slot || s_flash_app_slot - pos < sizeof sh ||
            esp_flash_read(NULL, sh, app_off + pos, sizeof sh) != ESP_OK) {
            return;
        }
        uint32_t data = le32(sh + 4);
        pos += (uint32_t)sizeof sh;
        if (data > s_flash_app_slot - pos) {
            return;
        }
        pos += data;
    }
    uint32_t total = (pos | 15u) + 1u;
    if (hdr[sizeof hdr - 1u] == 1u) {
        total += 32u;
    }
    if (total <= s_flash_app_slot) {
        s_flash_app_used = total;
    }
}

/* The self-test's clock and mutex (AKN-0707); the rest of it is selftest_svc.c. */
static StaticSemaphore_t s_selftest_lock_buf;
static SemaphoreHandle_t s_selftest_lock;

/* arg != NULL: the silent init sample (taken inside app_main, before the
 * main task has returned and freed its stack — a heap figure no later sample
 * could be compared with); the timer passes NULL. */
static void sample(void *arg)
{
    bool quiet = arg != NULL;
    akn_diag_snapshot_t s = {0};
    if (s_ui_source != NULL) {
        s_ui_source(&s.ui);
    }
    uint64_t now = (uint64_t)esp_timer_get_time();
    s.fps_x10 = diag_fps_x10(s.ui.frames, s_prev_frames, now, s_prev_us);
    s_prev_frames = s.ui.frames;
    s_prev_us = now;
    s.heap_free = (uint32_t)heap_caps_get_free_size(HEAP_CAPS);
    s.heap_min = (uint32_t)heap_caps_get_minimum_free_size(HEAP_CAPS);
    s.heap_largest = (uint32_t)heap_caps_get_largest_free_block(HEAP_CAPS);
    s.ram_total = (uint32_t)heap_caps_get_total_size(HEAP_CAPS);
    s.psram_total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    s.psram_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    s.flash_total = s_flash_total;
    s.flash_app_used = s_flash_app_used;
    s.flash_app_slot = s_flash_app_slot;
    s.task_count = (uint32_t)uxTaskGetNumberOfTasks();
    const esp_app_desc_t *desc = esp_app_get_description();
    if (desc != NULL) {
        (void)snprintf(s.version, sizeof s.version, "%s", desc->version);
    }
    akn_log_ring_info_t ring;
    akn_log_ring_info(&ring);
    s.log_lines = ring.lines;
    s.log_bytes = (uint32_t)ring.used;
    s.log_cap = (uint32_t)ring.capacity;
    configRUN_TIME_COUNTER_TYPE total = 0;
    uint32_t idle = 0;
    UBaseType_t nt = uxTaskGetSystemState(s_cpu_status, DIAG_MAX_TASKS, &total);
    for (UBaseType_t i = 0; i < nt; i++) {
        if (strncmp(s_cpu_status[i].pcTaskName, "IDLE", 4) == 0) {
            idle += (uint32_t)s_cpu_status[i].ulRunTimeCounter;
        }
    }
    uint32_t total32 = (uint32_t)total;
    s.cpu_load_pct =
        s_cpu_prev ? diag_cpu_load_pct(s_prev_idle, idle, s_prev_total, total32) : 0u;
    s_prev_idle = idle;
    s_prev_total = total32;
    s_cpu_prev = true;
    akn_event_stats_t ev;
    if (akn_event_stats(&ev) == AKN_OK) {
        s.ev_published = ev.published;
        s.ev_dropped = ev.dropped;
        s.ev_max_depth = ev.max_depth;
    }
    s.uptime_s = (uint32_t)(now / 1000000u);

    portENTER_CRITICAL(&s_lock);
    s_snap = s;
    portEXIT_CRITICAL(&s_lock);

    if (quiet) {
        return; /* snapshot only: no log, no sample event */
    }
    if (CONFIG_AKN_DIAG_LOG_PERIOD_S > 0 && s_samples % CONFIG_AKN_DIAG_LOG_PERIOD_S == 0) {
        char line[96];
        (void)diag_format(&s, line, sizeof line);
        AKN_LOGI("diag", "%s", line);
    }
    s_samples++;

    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_DIAG_SAMPLE;
    (void)akn_event_publish(&e);
}

void akn_diag_log_memory(const char *when)
{
    const uint32_t dma_caps = MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL;
    AKN_LOGI("diag", "mem %s int=%lu int_min=%lu int_big=%lu dma=%lu dma_big=%lu psram=%lu",
               when != NULL ? when : "-", (unsigned long)heap_caps_get_free_size(HEAP_CAPS),
               (unsigned long)heap_caps_get_minimum_free_size(HEAP_CAPS),
               (unsigned long)heap_caps_get_largest_free_block(HEAP_CAPS),
               (unsigned long)heap_caps_get_free_size(dma_caps),
               (unsigned long)heap_caps_get_largest_free_block(dma_caps),
               (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

static uint32_t selftest_now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)((uint64_t)esp_timer_get_time() / 1000u);
}

static void selftest_lock(void *ctx)
{
    (void)ctx;
    (void)xSemaphoreTake(s_selftest_lock, portMAX_DELAY);
}

static void selftest_unlock(void *ctx)
{
    (void)ctx;
    (void)xSemaphoreGive(s_selftest_lock);
}

akn_err_t akn_diag_init(akn_diag_ui_fn ui_source)
{
    if (s_timer != NULL) {
        return AKN_ERR_STATE;
    }
    s_ui_source = ui_source;
    s_prev_us = (uint64_t)esp_timer_get_time();
    s_cpu_prev = false;
    flash_info_init();
    const esp_timer_create_args_t args = {
        .callback = sample,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "akn_diag",
    };
    akn_err_t err = akn_err_from_esp(esp_timer_create(&args, &s_timer));
    if (err != AKN_OK) {
        s_timer = NULL;
        return err;
    }
    sample(&s_samples); /* silent: a valid snapshot from boot on, not only after 1 s */
    s_selftest_lock = xSemaphoreCreateMutexStatic(&s_selftest_lock_buf);
    selftest_svc_init(selftest_now_ms, selftest_lock, selftest_unlock);
    err = akn_err_from_esp(esp_timer_start_periodic(s_timer, 1000000u));
    if (err != AKN_OK) {
        (void)esp_timer_delete(s_timer);
        s_timer = NULL;
    }
    return err;
}

akn_err_t akn_diag_snapshot(akn_diag_snapshot_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_timer == NULL) {
        return AKN_ERR_STATE;
    }
    portENTER_CRITICAL(&s_lock);
    *out = s_snap;
    portEXIT_CRITICAL(&s_lock);
    return AKN_OK;
}

size_t akn_diag_tasks(akn_diag_task_t *out, size_t max)
{
    if (out == NULL) {
        return 0;
    }
    UBaseType_t n = uxTaskGetSystemState(s_status, DIAG_MAX_TASKS, NULL);
    size_t count = 0;
    for (UBaseType_t i = 0; i < n && count < max; i++) {
        strncpy(out[count].name, s_status[i].pcTaskName, sizeof out[count].name - 1);
        out[count].name[sizeof out[count].name - 1] = '\0';
        out[count].stack_free = (uint32_t)s_status[i].usStackHighWaterMark;
        count++;
    }
    return count;
}
