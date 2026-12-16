/*
 * stark_fwupdate.c — the firmware-update service and OTA adapter (stark_fwupdate.h). Target-only;
 * the one file that includes esp_ota_ops.h (STARK-1503 AC 3).
 */
#include "stark_fwupdate.h"

#include <stdio.h>
#include <sys/stat.h>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "stark_hal_esp.h"
#include "stark_log.h"
#include "stark_usb_msc.h"

#define TAG      "fwupdate"

/* The read-back chunk: one flash sector, allocated only while a check or an apply runs. */
#define FW_CHUNK 4096u

static fw_update_t s_fw;
static StaticSemaphore_t s_lock_buf;
static SemaphoreHandle_t s_lock;
/* The current pass over the staged file, for the app's progress line (read from any task). */
/* NOTE: the state as of the last unlock, read without the lock: a check or an apply holds the lock
 * for seconds, and the UI task asks for the state on every tick. */
static volatile fw_state_t s_state_view;
static volatile uint32_t s_done_bytes;
static volatile uint32_t s_total_bytes;

/* ---- the port: the staged file over stdio, the inactive slot over esp_ota --------------- */

typedef struct {
    const char *path;
    stark_fwupdate_stop_fn stop;
    FILE *file;
    const esp_partition_t *slot;
    esp_ota_handle_t ota;
} port_ctx_t;

static stark_err_t file_open(void *ctx, uint32_t *size)
{
    port_ctx_t *c = ctx;
    struct stat st;
    if (stat(c->path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return STARK_ERR_NOT_FOUND;
    }
    c->file = fopen(c->path, "rb");
    if (c->file == NULL) {
        return STARK_ERR_IO;
    }
    /* NOTE: off_t is a signed 32-bit type on this target, so `(off_t)UINT32_MAX` is -1 and a
     * comparison against it clamped every file to 4 GB (found by STARK-1506's emulator run). The
     * size is widened to an unsigned 64-bit value first; a negative size is not a file. */
    if (st.st_size < 0) {
        return STARK_ERR_IO;
    }
    uintmax_t bytes = (uintmax_t)st.st_size;
    *size = bytes > UINT32_MAX ? UINT32_MAX : (uint32_t)bytes;
    s_total_bytes = *size;
    s_done_bytes = 0u;
    return STARK_OK;
}

static stark_err_t file_read(void *ctx, uint8_t *buf, size_t cap, size_t *got)
{
    port_ctx_t *c = ctx;
    /* NOTE: the one place a pass waits between chunks, so a stop request is seen within one 4 KB
     * read or write, well inside the app worker's join timeout; the core then aborts the slot. */
    if (c->stop != NULL && c->stop()) {
        *got = 0u;
        return STARK_ERR_CANCELLED;
    }
    *got = fread(buf, 1, cap, c->file);
    s_done_bytes += (uint32_t)*got;
    return *got < cap && ferror(c->file) != 0 ? STARK_ERR_IO : STARK_OK;
}

static void file_close(void *ctx)
{
    port_ctx_t *c = ctx;
    if (c->file != NULL) {
        (void)fclose(c->file);
        c->file = NULL;
    }
}

static stark_err_t slot_begin(void *ctx, uint32_t size)
{
    port_ctx_t *c = ctx;
    /* Erases only the sectors the image needs, not the whole 4 MB slot. */
    return stark_err_from_esp(esp_ota_begin(c->slot, size, &c->ota));
}

static stark_err_t slot_write(void *ctx, const uint8_t *buf, size_t len)
{
    port_ctx_t *c = ctx;
    return stark_err_from_esp(esp_ota_write(c->ota, buf, len));
}

static stark_err_t slot_finish(void *ctx)
{
    port_ctx_t *c = ctx;
    /* esp_ota_end validates the written image as the bootloader will; the handle is released
     * whatever it returns, so a failure here is not followed by an abort of this handle. */
    esp_err_t e = esp_ota_end(c->ota);
    c->ota = 0;
    if (e != ESP_OK) {
        STARK_LOGE(TAG, "slot end failed: %s", esp_err_to_name(e));
        return stark_err_from_esp(e);
    }
    e = esp_ota_set_boot_partition(c->slot);
    if (e != ESP_OK) {
        STARK_LOGE(TAG, "boot select failed: %s", esp_err_to_name(e));
    }
    return stark_err_from_esp(e);
}

static void slot_abort(void *ctx)
{
    port_ctx_t *c = ctx;
    if (c->ota != 0) {
        (void)esp_ota_abort(c->ota);
        c->ota = 0;
    }
}

static fw_apply_port_t port_for(port_ctx_t *c)
{
    fw_apply_port_t p = {c,          file_open,  file_read,   file_close,
                         slot_begin, slot_write, slot_finish, slot_abort};
    return p;
}

/* What an image must match: this chip, the running project, at least the running secure version,
 * and the size of the slot it would be written to. */
static stark_err_t policy_for(fw_image_policy_t *p, const esp_partition_t **slot)
{
    const esp_app_desc_t *d = esp_app_get_description();
    *slot = esp_ota_get_next_update_partition(NULL);
    if (*slot == NULL) {
        return STARK_ERR_NOT_FOUND;
    }
    p->chip_id = FW_CHIP_ESP32S3;
    p->project = d->project_name;
    p->min_secure_version = d->secure_version;
    p->slot_size = (*slot)->size;
    return STARK_OK;
}

/* ---- the service --------------------------------------------------------------------------- */

static void lock(void)
{
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void)
{
    s_state_view = fw_update_state(&s_fw);
    (void)xSemaphoreGive(s_lock);
}

static const char *boot_str(fw_boot_t b)
{
    switch (b) {
        case FW_BOOT_PENDING:
            return "pending";
        case FW_BOOT_ROLLED_BACK:
            return "rolled back";
        case FW_BOOT_NORMAL:
        default:
            return "normal";
    }
}

stark_err_t stark_fwupdate_init(void)
{
    if (s_lock != NULL) {
        return STARK_ERR_STATE;
    }
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    const esp_partition_t *run = esp_ota_get_running_partition();
    if (run == NULL) {
        return STARK_ERR_NOT_FOUND;
    }
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    fw_boot_t boot = FW_BOOT_NORMAL;
    /* A never-updated image has no otadata entry (ESP_ERR_NOT_FOUND / UNDEFINED): normal. */
    if (esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        boot = FW_BOOT_PENDING;
    } else if (esp_ota_get_last_invalid_partition() != NULL) {
        boot = FW_BOOT_ROLLED_BACK;
    }
    fw_update_boot(&s_fw, boot);
    s_state_view = fw_update_state(&s_fw);
    STARK_LOGI(TAG, "boot slot=%s state=%s version=%s", run->label, boot_str(boot),
               esp_app_get_description()->version);
    if (boot != FW_BOOT_PENDING) {
        return STARK_OK;
    }
    /* NOTE: the confirmation criterion is "the boot reached a running UI task" (ADR-0041 §2): this
     * is called after it starts. An image that panics or hangs before here is never confirmed, and
     * the bootloader rolls it back on the next reset. */
    esp_err_t e = esp_ota_mark_app_valid_cancel_rollback();
    if (e != ESP_OK) {
        STARK_LOGE(TAG, "self-confirm failed: %s", esp_err_to_name(e));
        return stark_err_from_esp(e);
    }
    (void)fw_update_self_confirm(&s_fw);
    s_state_view = fw_update_state(&s_fw);
    STARK_LOGI(TAG, "self-confirmed slot=%s", run->label);
    return STARK_OK;
}

stark_err_t stark_fwupdate_running_slot(uint32_t *offset, uint32_t *size)
{
    const esp_partition_t *p = esp_ota_get_running_partition();
    if (p == NULL || offset == NULL || size == NULL) {
        return p == NULL ? STARK_ERR_NOT_FOUND : STARK_ERR_INVALID_ARG;
    }
    *offset = p->address;
    *size = p->size;
    return STARK_OK;
}

fw_state_t stark_fwupdate_state(void)
{
    return s_state_view;
}

const char *stark_fwupdate_running_version(void)
{
    return esp_app_get_description()->version;
}

bool stark_fwupdate_host_connected(void)
{
    return stark_usb_msc_host_mounted();
}

void stark_fwupdate_progress(uint32_t *done, uint32_t *total)
{
    if (done != NULL) {
        *done = s_done_bytes;
    }
    if (total != NULL) {
        *total = s_total_bytes;
    }
}

stark_err_t stark_fwupdate_restart(void)
{
    if (s_state_view != FW_PENDING_VERIFY) {
        return STARK_ERR_STATE;
    }
    STARK_LOGI(TAG, "restarting into the applied image");
    esp_restart();
    return STARK_OK; /* not reached */
}

stark_err_t stark_fwupdate_arm(void)
{
    if (s_lock == NULL) {
        return STARK_ERR_STATE;
    }
    lock();
    stark_err_t err = fw_update_arm(&s_fw);
    if (err == STARK_OK) {
        err = stark_usb_msc_export();
        if (err == STARK_OK) {
            STARK_LOGI(TAG, "armed: stage volume exported");
        } else {
            (void)fw_update_disarm(&s_fw);
            STARK_LOGE(TAG, "stage volume failed: %s", stark_err_str(err));
        }
    }
    unlock();
    return err;
}

stark_err_t stark_fwupdate_disarm(void)
{
    if (s_lock == NULL) {
        return STARK_ERR_STATE;
    }
    lock();
    stark_err_t err = fw_update_disarm(&s_fw);
    if (err == STARK_OK) {
        stark_usb_msc_release();
        STARK_LOGI(TAG, "disarmed: stage volume released");
    }
    unlock();
    return err;
}

stark_err_t stark_fwupdate_decline(void)
{
    if (s_lock == NULL) {
        return STARK_ERR_STATE;
    }
    lock();
    stark_err_t err = fw_update_decline(&s_fw);
    if (err == STARK_OK) {
        stark_usb_msc_release();
    }
    unlock();
    return err;
}

stark_err_t stark_fwupdate_check(const char *path, stark_fwupdate_stop_fn stop,
                                 fw_verdict_t *verdict, fw_image_info_t *info)
{
    if (path == NULL || verdict == NULL || info == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    *verdict = FW_PENDING;
    if (s_lock == NULL) {
        return STARK_ERR_STATE;
    }
    lock();
    stark_err_t err = STARK_OK;
    fw_image_policy_t policy;
    const esp_partition_t *slot = NULL;
    uint8_t *buf = NULL;
    if (fw_update_state(&s_fw) != FW_RECEIVING) {
        err = STARK_ERR_STATE;
    } else if ((err = stark_usb_msc_mount()) != STARK_OK) {
        STARK_LOGE(TAG, "stage volume mount failed: %s", stark_err_str(err));
    } else if ((err = policy_for(&policy, &slot)) == STARK_OK) {
        buf = heap_caps_malloc(FW_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        err = buf == NULL ? STARK_ERR_NO_MEM : STARK_OK;
    }
    if (err == STARK_OK) {
        port_ctx_t c = {.path = path, .stop = stop, .slot = slot};
        fw_apply_port_t port = port_for(&c);
        err = fw_apply_check(&port, &policy, buf, FW_CHUNK, verdict, info);
    }
    heap_caps_free(buf);
    if (err == STARK_OK) {
        /* A verdict was reached: the machine records it (READY, or IDLE with the reason). */
        (void)fw_update_staged(&s_fw);
        (void)fw_update_verified(&s_fw, *verdict, info);
        if (*verdict == FW_OK) {
            STARK_LOGI(TAG, "verified %s %s size=%u", info->project, info->version,
                       (unsigned)info->size);
        } else {
            STARK_LOGW(TAG, "refused: %s (file %lu B, slot %lu B)", fw_verdict_str(*verdict),
                       (unsigned long)s_total_bytes, (unsigned long)policy.slot_size);
            stark_usb_msc_release();
        }
    } else {
        STARK_LOGE(TAG, "check failed: %s", stark_err_str(err));
    }
    unlock();
    return err;
}

stark_err_t stark_fwupdate_apply(const char *path, stark_fwupdate_stop_fn stop,
                                 fw_verdict_t *verdict)
{
    if (path == NULL || verdict == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    *verdict = FW_PENDING;
    if (s_lock == NULL) {
        return STARK_ERR_STATE;
    }
    lock();
    stark_err_t err = fw_update_confirm(&s_fw); /* READY -> APPLYING, or refused */
    if (err != STARK_OK) {
        unlock();
        return err;
    }
    fw_image_policy_t policy;
    const esp_partition_t *slot = NULL;
    uint8_t *buf = NULL;
    err = policy_for(&policy, &slot);
    if (err == STARK_OK) {
        buf = heap_caps_malloc(FW_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        err = buf == NULL ? STARK_ERR_NO_MEM : STARK_OK;
    }
    if (err == STARK_OK) {
        STARK_LOGI(TAG, "applying to slot=%s", slot->label);
        port_ctx_t c = {.path = path, .stop = stop, .slot = slot};
        fw_apply_port_t port = port_for(&c);
        err = fw_apply_write(&port, &policy, &s_fw.image, buf, FW_CHUNK, verdict);
    }
    heap_caps_free(buf);
    stark_usb_msc_release();
    (void)fw_update_applied(&s_fw, err == STARK_OK);
    if (err == STARK_OK) {
        STARK_LOGI(TAG, "applied slot=%s, pending until its first boot confirms it", slot->label);
    } else {
        STARK_LOGE(TAG, "apply failed: %s (%s)", stark_err_str(err), fw_verdict_str(*verdict));
    }
    unlock();
    return err;
}
