/*
 * usb_msc_hw.c — the fwstage volume as one USB MSC interface (TASKS.md AKN-1504, ADR-0042).
 * See akn_usb_msc.h.
 *
 * NOTE: esp_tinyusb's MSC storage does the block work: it maps the wear-levelled partition to one
 * LUN, answers READ10/WRITE10 from it, and moves the FAT mount between the host and the device
 * (`tinyusb_msc_set_storage_mount_point`). The wear-levelling sector is 512 B (sdkconfig.defaults,
 * ADR-0042 §4): the host sees 512-byte blocks, which every OS mounts, and the stack's endpoint
 * buffer, a static internal DMA buffer, stays at 512 B instead of 4 KB.
 */
#include "akn_usb_msc.h"

#include <string.h>

#include "esp_partition.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tinyusb_msc.h"
#include "tusb.h"
#include "wear_levelling.h"

#define ITF_MSC      0u
#define EP_MSC_OUT   0x01u
#define EP_MSC_IN    0x81u
#define EP_MSC_SIZE  64u /* full speed bulk */
#define CONFIG_LEN   (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)
#define STRING_COUNT 3
#define MAX_FILES    1

static const tusb_desc_device_t k_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0x00,
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = AKN_USB_MSC_VID,
    .idProduct = AKN_USB_MSC_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 0, /* none: the device carries no identifier */
    .bNumConfigurations = 1,
};

static const uint8_t k_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, CONFIG_LEN, 0, 100),
    TUD_MSC_DESCRIPTOR(ITF_MSC, 0, EP_MSC_OUT, EP_MSC_IN, EP_MSC_SIZE),
};

static const char k_lang[] = {0x09, 0x04}; /* English (US) */
static const char *k_strings[STRING_COUNT] = {k_lang, "AKN ONE", "AKN ONE"};

static wl_handle_t s_wl = WL_INVALID_HANDLE;
static tinyusb_msc_storage_handle_t s_storage;
static akn_usb_msc_volume_t s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
static bool s_usb;
static volatile bool s_host;

static const char *volume_label(akn_usb_msc_volume_t volume)
{
    return volume == AKN_USB_MSC_VOLUME_STORAGE ? AKN_USB_MSC_STORAGE_PARTITION
                                                : AKN_USB_MSC_PARTITION;
}

static const char *volume_base(akn_usb_msc_volume_t volume)
{
    return volume == AKN_USB_MSC_VOLUME_STORAGE ? AKN_USB_MSC_STORAGE_BASE : AKN_USB_MSC_BASE;
}

/* The stack's SCSI INQUIRY answer, through the linker's --wrap (CMakeLists.txt): the fields are
 * space-padded and not terminated. */
void __wrap_tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16],
                               uint8_t product_rev[4]);
void __wrap_tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16],
                               uint8_t product_rev[4])
{
    (void)lun;
    memcpy(vendor_id, "AKN     ", 8);
    memcpy(product_id,
           s_volume == AKN_USB_MSC_VOLUME_STORAGE ? "AKN ONE storage " : "AKN ONE stage   ", 16);
    memcpy(product_rev, "1.0 ", 4);
}

static void on_event(tinyusb_event_t *event, void *arg)
{
    (void)arg;
    s_host = event->id == TINYUSB_EVENT_ATTACHED || event->id == TINYUSB_EVENT_RESUMED;
}

static void usb_off(void)
{
    if (s_usb) {
        (void)tinyusb_driver_uninstall();
        s_usb = false;
    }
    s_host = false;
}

/* Opens the wear-levelled partition as one MSC storage, mounted for the device: a volume with no
 * FAT is formatted here, so the host always sees a ready volume. */
static akn_err_t volume_open(akn_usb_msc_volume_t volume)
{
    const esp_partition_t *p = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, volume_label(volume));
    if (p == NULL) {
        return AKN_ERR_NOT_FOUND;
    }
    if (wl_mount(p, &s_wl) != ESP_OK) {
        s_wl = WL_INVALID_HANDLE;
        return AKN_ERR_IO;
    }
    tinyusb_msc_storage_config_t cfg = {
        .medium.wl_handle = s_wl,
        .fat_fs =
            {
                .base_path = (char *)volume_base(volume),
                .config = {.format_if_mount_failed = true, .max_files = MAX_FILES},
                .do_not_format = false,
                .format_flags = 0,
            },
        .mount_point = TINYUSB_MSC_STORAGE_MOUNT_APP,
    };
    if (tinyusb_msc_new_storage_spiflash(&cfg, &s_storage) != ESP_OK) {
        s_storage = NULL;
        (void)wl_unmount(s_wl);
        s_wl = WL_INVALID_HANDLE;
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

static void volume_close(void)
{
    if (s_storage != NULL) {
        (void)tinyusb_msc_delete_storage(s_storage); /* unmounts the device's FAT if mounted */
        s_storage = NULL;
    }
    if (s_wl != WL_INVALID_HANDLE) {
        (void)wl_unmount(s_wl);
        s_wl = WL_INVALID_HANDLE;
    }
}

akn_err_t akn_usb_msc_export(akn_usb_msc_volume_t volume)
{
    if (volume != AKN_USB_MSC_VOLUME_FWSTAGE && volume != AKN_USB_MSC_VOLUME_STORAGE) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_usb) {
        return s_volume == volume ? AKN_OK : AKN_ERR_BUSY;
    }
    if (s_storage != NULL && s_volume != volume) {
        return AKN_ERR_BUSY; /* the other volume is still held by the device side */
    }
    if (s_storage == NULL) {
        s_volume = volume;
        akn_err_t err = volume_open(volume);
        if (err != AKN_OK) {
            s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
            return err;
        }
    }
    if (tinyusb_msc_set_storage_mount_point(s_storage, TINYUSB_MSC_STORAGE_MOUNT_USB) != ESP_OK) {
        volume_close();
        s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
        return AKN_ERR_IO;
    }
    tinyusb_config_t cfg = TINYUSB_DEFAULT_CONFIG(on_event, NULL);
    cfg.descriptor.device = &k_device;
    cfg.descriptor.string = k_strings;
    cfg.descriptor.string_count = STRING_COUNT;
    cfg.descriptor.full_speed_config = k_config;
    s_host = false;
    esp_err_t e = tinyusb_driver_install(&cfg);
    if (e != ESP_OK) {
        volume_close();
        s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
        return e == ESP_ERR_INVALID_STATE ? AKN_ERR_BUSY : AKN_ERR_IO;
    }
    s_usb = true;
    return AKN_OK;
}

akn_err_t akn_usb_msc_mount(void)
{
    if (s_storage == NULL) {
        s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
        akn_err_t err = volume_open(AKN_USB_MSC_VOLUME_FWSTAGE);
        if (err != AKN_OK) {
            s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
        }
        return err;
    }
    /* The host loses the medium first (its next TEST UNIT READY says "not present"), then the
     * device leaves the bus and mounts the volume. */
    if (tinyusb_msc_set_storage_mount_point(s_storage, TINYUSB_MSC_STORAGE_MOUNT_APP) != ESP_OK) {
        return AKN_ERR_IO;
    }
    usb_off();
    return AKN_OK;
}

void akn_usb_msc_release(void)
{
    usb_off();
    volume_close();
    s_volume = AKN_USB_MSC_VOLUME_FWSTAGE;
}

akn_usb_msc_owner_t akn_usb_msc_owner(void)
{
    if (s_storage == NULL) {
        return AKN_USB_MSC_OFF;
    }
    return s_usb ? AKN_USB_MSC_EXPORTED : AKN_USB_MSC_MOUNTED;
}

bool akn_usb_msc_host_mounted(void)
{
    return s_usb && s_host;
}
