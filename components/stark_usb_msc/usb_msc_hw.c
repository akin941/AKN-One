/*
 * usb_msc_hw.c — the fwstage volume as one USB MSC interface (TASKS.md STARK-1504, ADR-0042).
 * See stark_usb_msc.h.
 *
 * NOTE: esp_tinyusb's MSC storage does the block work: it maps the wear-levelled partition to one
 * LUN, answers READ10/WRITE10 from it, and moves the FAT mount between the host and the device
 * (`tinyusb_msc_set_storage_mount_point`). The wear-levelling sector is 512 B (sdkconfig.defaults,
 * ADR-0042 §4): the host sees 512-byte blocks, which every OS mounts, and the stack's endpoint
 * buffer, a static internal DMA buffer, stays at 512 B instead of 4 KB.
 */
#include "stark_usb_msc.h"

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
    .idVendor = STARK_USB_MSC_VID,
    .idProduct = STARK_USB_MSC_PID,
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
static const char *k_strings[STRING_COUNT] = {k_lang, "STARK ONE", "STARK ONE"};

static wl_handle_t s_wl = WL_INVALID_HANDLE;
static tinyusb_msc_storage_handle_t s_storage;
static bool s_usb;
static volatile bool s_host;

/* The stack's SCSI INQUIRY answer, through the linker's --wrap (CMakeLists.txt): the fields are
 * space-padded and not terminated. */
void __wrap_tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16],
                               uint8_t product_rev[4]);
void __wrap_tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16],
                               uint8_t product_rev[4])
{
    (void)lun;
    memcpy(vendor_id, "STARK   ", 8);
    memcpy(product_id, "STARK ONE stage ", 16);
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
static stark_err_t volume_open(void)
{
    const esp_partition_t *p = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, STARK_USB_MSC_PARTITION);
    if (p == NULL) {
        return STARK_ERR_NOT_FOUND;
    }
    if (wl_mount(p, &s_wl) != ESP_OK) {
        s_wl = WL_INVALID_HANDLE;
        return STARK_ERR_IO;
    }
    tinyusb_msc_storage_config_t cfg = {
        .medium.wl_handle = s_wl,
        .fat_fs =
            {
                .base_path = (char *)STARK_USB_MSC_BASE,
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
        return STARK_ERR_IO;
    }
    return STARK_OK;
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

stark_err_t stark_usb_msc_export(void)
{
    if (s_usb) {
        return STARK_OK;
    }
    if (s_storage == NULL) {
        stark_err_t err = volume_open();
        if (err != STARK_OK) {
            return err;
        }
    }
    if (tinyusb_msc_set_storage_mount_point(s_storage, TINYUSB_MSC_STORAGE_MOUNT_USB) != ESP_OK) {
        volume_close();
        return STARK_ERR_IO;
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
        return e == ESP_ERR_INVALID_STATE ? STARK_ERR_BUSY : STARK_ERR_IO;
    }
    s_usb = true;
    return STARK_OK;
}

stark_err_t stark_usb_msc_mount(void)
{
    if (s_storage == NULL) {
        return volume_open();
    }
    /* The host loses the medium first (its next TEST UNIT READY says "not present"), then the
     * device leaves the bus and mounts the volume. */
    if (tinyusb_msc_set_storage_mount_point(s_storage, TINYUSB_MSC_STORAGE_MOUNT_APP) != ESP_OK) {
        return STARK_ERR_IO;
    }
    usb_off();
    return STARK_OK;
}

void stark_usb_msc_release(void)
{
    usb_off();
    volume_close();
}

stark_usb_msc_owner_t stark_usb_msc_owner(void)
{
    if (s_storage == NULL) {
        return STARK_USB_MSC_OFF;
    }
    return s_usb ? STARK_USB_MSC_EXPORTED : STARK_USB_MSC_MOUNTED;
}

bool stark_usb_msc_host_mounted(void)
{
    return s_usb && s_host;
}
