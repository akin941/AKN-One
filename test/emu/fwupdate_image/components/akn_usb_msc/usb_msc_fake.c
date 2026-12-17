/*
 * usb_msc_fake.c — test substitute for components/akn_usb_msc (AKN-1506, ADR-0044): a modelled
 * host in place of a USB bus, so akn_fwupdate and the Firmware Update app run their whole path in
 * the emulator. fwupdate test image only (test/emu/fwupdate_image). Integration evidence only:
 * nothing here enumerates on a real bus, and its timing says nothing about a real copy.
 *
 * The fwstage volume is the production partition, flashed at build time with three files made
 * from this image's own binary (stage.py): good.bin, badhash.bin (the appended SHA-256 changed)
 * and other.bin (another project's name, cut short). An export is the moment the owner's computer
 * copies a file: the host mounts the volume, puts the file emu_fw_file picks in place as
 * firmware.bin (a rename: the volume has no room for a second full copy, and a copy would only
 * measure the emulator), and stays connected. emu_fw_file (a GDB poke, scripts/test_emu.py):
 *   0  good.bin     1  badhash.bin     2  other.bin     3  nothing (the host copies no file)
 * Logs `emu-msc: host staged <name>` / `emu-msc: host keeps firmware.bin` (the file was staged on
 * an earlier pass) / `emu-msc: host staged nothing`, `emu-msc: device mount`
 * and `emu-msc: release`.
 */
#include "akn_usb_msc.h"

#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_vfs_fat.h"
#include "wear_levelling.h"

#define HOST_BASE "/emuhost" /* the host's view of the volume */
#define STAGED    "firmware.bin"

volatile uint8_t emu_fw_file;

static const char *const k_files[] = {"good.bin", "badhash.bin", "other.bin"};

static akn_usb_msc_owner_t s_owner;
static wl_handle_t s_wl = WL_INVALID_HANDLE;
static const char *s_base;

static akn_err_t open_at(const char *base)
{
    const esp_vfs_fat_mount_config_t cfg = {.format_if_mount_failed = true, .max_files = 1};
    if (esp_vfs_fat_spiflash_mount_rw_wl(base, AKN_USB_MSC_PARTITION, &cfg, &s_wl) != ESP_OK) {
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

static void host_copies(void)
{
    char from[48];
    char to[48];
    (void)snprintf(to, sizeof to, "%s/%s", HOST_BASE, STAGED);
    if (emu_fw_file >= sizeof k_files / sizeof k_files[0]) {
        printf("emu-msc: host staged nothing\n");
        return;
    }
    (void)snprintf(from, sizeof from, "%s/%s", HOST_BASE, k_files[emu_fw_file]);
    struct stat st;
    if (stat(from, &st) != 0) {
        /* NOTE: the rename used it up on an earlier pass (AKN-1507's soak); the owner's copy
         * from then is still on the volume, as it would be on a real stick. */
        if (stat(to, &st) == 0) {
            printf("emu-msc: host keeps %s (%ld B)\n", STAGED, (long)st.st_size);
        } else {
            printf("emu-msc: host has no %s\n", k_files[emu_fw_file]);
        }
        return;
    }
    (void)unlink(to); /* the owner replaces an earlier copy */
    if (rename(from, to) != 0) {
        printf("emu-msc: host copy failed\n");
        return;
    }
    printf("emu-msc: host staged %s (%ld B)\n", k_files[emu_fw_file], (long)st.st_size);
}

akn_err_t akn_usb_msc_export(akn_usb_msc_volume_t volume)
{
    if (volume != AKN_USB_MSC_VOLUME_FWSTAGE) {
        return AKN_ERR_BUSY; /* only fwstage exists in this image */
    }
    close_volume();
    s_owner = AKN_USB_MSC_OFF;
    if (open_at(HOST_BASE) != AKN_OK) {
        return AKN_ERR_IO;
    }
    s_owner = AKN_USB_MSC_EXPORTED;
    host_copies();
    return AKN_OK;
}

akn_err_t akn_usb_msc_mount(void)
{
    close_volume();
    s_owner = AKN_USB_MSC_OFF;
    if (open_at(AKN_USB_MSC_BASE) != AKN_OK) {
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
