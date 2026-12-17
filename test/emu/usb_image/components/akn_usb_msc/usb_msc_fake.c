/*
 * usb_msc_fake.c — test substitute for components/akn_usb_msc in the USB test image (ADR-0037,
 * AKN-0003/ADR-0051): a modelled volume host in place of a USB bus, so the Storage app's USB
 * export path (storage service -> MSC -> release -> remount) runs in the emulator. Integration
 * evidence only: nothing here enumerates on a real bus, and its timing says nothing about a
 * real copy.
 *
 * One volume at a time, like production: FWSTAGE (`fwstage` partition) or STORAGE (`storage`
 * partition). Export mounts the partition at HOST_BASE, the host's view; device mount opens the
 * staging volume at AKN_USB_MSC_BASE. Logs `emu-msc: export <partition>`, `emu-msc: device
 * mount` and `emu-msc: release`.
 */
#include "akn_usb_msc.h"

#include <stdio.h>

#include "esp_vfs_fat.h"
#include "wear_levelling.h"

#define HOST_BASE "/emuhost" /* the host's view of the volume */

static akn_usb_msc_owner_t s_owner;
static akn_usb_msc_volume_t s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
static wl_handle_t s_wl = WL_INVALID_HANDLE;
static const char *s_base;

static const char *label_of(akn_usb_msc_volume_t volume)
{
    return volume == AKN_USB_MSC_VOLUME_STORAGE ? AKN_USB_MSC_STORAGE_PARTITION
                                                : AKN_USB_MSC_PARTITION;
}

static akn_err_t open_at(const char *base, const char *label)
{
    const esp_vfs_fat_mount_config_t cfg = {.format_if_mount_failed = true, .max_files = 1};
    if (esp_vfs_fat_spiflash_mount_rw_wl(base, label, &cfg, &s_wl) != ESP_OK) {
        s_wl = WL_INVALID_HANDLE;
        return AKN_ERR_IO;
    }
    s_base = base;
    return AKN_OK;
}

static void close_volume(void)
{
    if (s_base != NULL) {
        (void)esp_vfs_fat_spiflash_unmount_rw_wl(s_base, s_wl);
        s_base = NULL;
        s_wl = WL_INVALID_HANDLE;
    }
}

akn_err_t akn_usb_msc_export(akn_usb_msc_volume_t volume)
{
    if (volume != AKN_USB_MSC_VOLUME_FWSTAGE && volume != AKN_USB_MSC_VOLUME_STORAGE) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_owner != AKN_USB_MSC_OFF && s_volume != volume) {
        return AKN_ERR_BUSY;
    }
    if (s_owner == AKN_USB_MSC_EXPORTED) {
        return AKN_OK;
    }
    close_volume();
    s_owner = AKN_USB_MSC_OFF;
    s_volume = volume;
    if (open_at(HOST_BASE, label_of(volume)) != AKN_OK) {
        s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
        return AKN_ERR_IO;
    }
    s_owner = AKN_USB_MSC_EXPORTED;
    printf("emu-msc: export %s\n", label_of(volume));
    return AKN_OK;
}

akn_err_t akn_usb_msc_mount(void)
{
    if (s_owner == AKN_USB_MSC_MOUNTED) {
        return AKN_OK;
    }
    close_volume();
    s_owner = AKN_USB_MSC_OFF;
    s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
    if (open_at(AKN_USB_MSC_BASE, AKN_USB_MSC_PARTITION) != AKN_OK) {
        return AKN_ERR_IO;
    }
    s_owner = AKN_USB_MSC_MOUNTED;
    printf("emu-msc: device mount\n");
    return AKN_OK;
}

void akn_usb_msc_release(void)
{
    close_volume();
    s_owner = AKN_USB_MSC_OFF;
    s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
    printf("emu-msc: release\n");
}

akn_usb_msc_owner_t akn_usb_msc_owner(void)
{
    return s_owner;
}

bool akn_usb_msc_host_mounted(void)
{
    return s_owner == AKN_USB_MSC_EXPORTED;
}
