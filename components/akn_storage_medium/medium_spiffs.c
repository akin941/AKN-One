/*
 * medium_spiffs.c — the internal-flash storage backend: the "storage" SPIFFS
 * partition behind the storage VFS mount point (akn_storage_medium.h,
 * TASKS.md AKN-0002, ADR-0050).
 *
 * The partition is dedicated to user storage (ADR-0050): unlike a user's
 * microSD card, which is never formatted (ADR-0018 §6), a blank or corrupt
 * internal-flash partition is formatted on mount so the first boot after
 * flashing has a usable volume. A failure to mount or format is returned as
 * an error, never a crash. SPIFFS has no directory entries: the upper file
 * layer tolerates ENOTSUP from mkdir (storage_file.c) and the five storage
 * folders exist implicitly in the object paths.
 */
#include "medium_backends.h"
#include <stdbool.h>
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_spiffs.h"
#include "sdkconfig.h"

#define FLASH_PARTITION_LABEL "storage"

static bool s_mounted;

/* SPIFFS logs mount/format errors itself; akn_storage reports each state
 * change once instead, like the SD backend. */
static void quiet_vendor_logs(void)
{
    esp_log_level_set("SPIFFS", ESP_LOG_NONE);
}

const char *medium_flash_name(void)
{
    return "spiffs";
}

akn_err_t medium_flash_mount(const char *mount_point, size_t max_files)
{
    if (mount_point == NULL || max_files == 0) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_mounted) {
        return AKN_ERR_STATE;
    }
    quiet_vendor_logs();
    esp_vfs_spiffs_conf_t conf = {
        .base_path = mount_point,
        .partition_label = FLASH_PARTITION_LABEL,
        .max_files = max_files,
        /* NOTE: blank on first boot and ours alone (ADR-0050); a damaged
         * partition is reformatted rather than refusing to mount forever. */
        .format_if_mount_failed = true,
    };
    esp_err_t err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) {
        /* A missing partition is a table error, not a transient I/O fault. */
        return err == ESP_ERR_NOT_FOUND ? AKN_ERR_NOT_SUPPORTED : AKN_ERR_IO;
    }
    s_mounted = true;
    return AKN_OK;
}

void medium_flash_unmount(void)
{
    if (!s_mounted) {
        return;
    }
    (void)esp_vfs_spiffs_unregister(FLASH_PARTITION_LABEL);
    s_mounted = false;
}

akn_err_t medium_flash_probe(void)
{
    /* Internal flash cannot be pulled: a mounted volume stays mounted. */
    return s_mounted ? AKN_OK : AKN_ERR_STATE;
}

akn_err_t medium_flash_present(void)
{
    if (s_mounted) {
        return AKN_ERR_STATE;
    }
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, FLASH_PARTITION_LABEL);
    return part != NULL ? AKN_OK : AKN_ERR_NOT_FOUND;
}

akn_err_t medium_flash_space(akn_medium_space_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_mounted) {
        return AKN_ERR_STATE;
    }
    size_t total = 0;
    size_t used = 0;
    if (esp_spiffs_info(FLASH_PARTITION_LABEL, &total, &used) != ESP_OK) {
        return AKN_ERR_IO;
    }
    out->total_bytes = total;
    out->free_bytes = used <= total ? total - used : 0;
    return AKN_OK;
}
