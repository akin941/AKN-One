/*
 * medium_flash_fat.c — the internal-flash storage backend: the "storage"
 * wear-levelled FAT partition behind the storage VFS mount point
 * (akn_storage_medium.h, TASKS.md AKN-0002/0003, ADR-0050, ADR-0051).
 *
 * The partition is dedicated to user storage (ADR-0050): unlike a user's
 * microSD card, which is never formatted (ADR-0018 §6), a blank or corrupt
 * internal-flash partition is formatted on mount so the first boot after
 * flashing has a usable volume. A failure to mount or format is returned as
 * an error, never a crash.
 *
 * NOTE: the volume is FAT rather than SPIFFS (ADR-0051) so the very same
 * partition can be handed to akn_usb_msc and mount on a PC as a removable
 * drive. It is wear-levelled with 512-byte sectors (ADR-0042 §4), matching
 * the MSC stack's sector size.
 */
#include "medium_backends.h"
#include <stdbool.h>
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_vfs_fat.h"
#include "sdkconfig.h"
#include "wear_levelling.h"

#define FLASH_PARTITION_LABEL "storage"

static wl_handle_t s_wl = WL_INVALID_HANDLE;
static const char *s_mount_point;

/* FAT and wear-levelling log mount/format errors themselves; akn_storage
 * reports each state change once instead, like the SD backend. */
static void quiet_vendor_logs(void)
{
    esp_log_level_set("vfs_fat", ESP_LOG_NONE);
    esp_log_level_set("wear_levelling", ESP_LOG_NONE);
}

const char *medium_flash_name(void)
{
    return "flash-fat";
}

akn_err_t medium_flash_mount(const char *mount_point, size_t max_files)
{
    if (mount_point == NULL || max_files == 0) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_wl != WL_INVALID_HANDLE) {
        return AKN_ERR_STATE;
    }
    quiet_vendor_logs();
    /* A missing partition is a table error, not a transient I/O fault. */
    if (esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT,
                                 FLASH_PARTITION_LABEL) == NULL) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    esp_vfs_fat_mount_config_t conf = {
        /* NOTE: blank on first boot and ours alone (ADR-0050); a damaged
         * partition is reformatted rather than refusing to mount forever. */
        .format_if_mount_failed = true,
        .max_files = (int)max_files,
        .allocation_unit_size = 0,
    };
    if (esp_vfs_fat_spiflash_mount_rw_wl(mount_point, FLASH_PARTITION_LABEL, &conf, &s_wl) !=
        ESP_OK) {
        s_wl = WL_INVALID_HANDLE;
        return AKN_ERR_IO;
    }
    s_mount_point = mount_point;
    return AKN_OK;
}

void medium_flash_unmount(void)
{
    if (s_wl == WL_INVALID_HANDLE) {
        return;
    }
    (void)esp_vfs_fat_spiflash_unmount_rw_wl(s_mount_point, s_wl);
    s_wl = WL_INVALID_HANDLE;
    s_mount_point = NULL;
}

akn_err_t medium_flash_probe(void)
{
    /* Internal flash cannot be pulled: a mounted volume stays mounted. */
    return s_wl != WL_INVALID_HANDLE ? AKN_OK : AKN_ERR_STATE;
}

akn_err_t medium_flash_present(void)
{
    if (s_wl != WL_INVALID_HANDLE) {
        return AKN_ERR_STATE;
    }
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, FLASH_PARTITION_LABEL);
    return part != NULL ? AKN_OK : AKN_ERR_NOT_FOUND;
}

akn_err_t medium_flash_space(akn_medium_space_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_wl == WL_INVALID_HANDLE) {
        return AKN_ERR_STATE;
    }
    uint64_t total = 0;
    uint64_t free_bytes = 0;
    if (esp_vfs_fat_info(s_mount_point, &total, &free_bytes) != ESP_OK) {
        return AKN_ERR_IO;
    }
    out->total_bytes = total;
    out->free_bytes = free_bytes;
    return AKN_OK;
}
