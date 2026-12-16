/*
 * usb_transport_hw.c — the native USB port as a HID keyboard (TASKS.md STARK-1204, ADR-0036).
 * See stark_usb_transport.h.
 *
 * NOTE: esp_tinyusb answers the device, configuration and string descriptor requests from the
 * tables passed at install; TinyUSB asks this file for the HID report descriptor. The host's
 * output report (the keyboard LEDs) is accepted and ignored: nothing reads data from the host.
 */
#include "stark_usb_transport.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tusb.h"

#define ITF_HID      0u
#define EP_HID_IN    0x81u
#define EP_HID_SIZE  8u
#define EP_HID_POLL  10u /* ms */
#define SEND_WAIT_MS 5u
#define CONFIG_LEN   (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN)
#define STRING_COUNT 3

static const uint8_t k_report_desc[] = {TUD_HID_REPORT_DESC_KEYBOARD()};

static const tusb_desc_device_t k_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0x00,
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = STARK_USB_VID,
    .idProduct = STARK_USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 0, /* none: the device carries no identifier */
    .bNumConfigurations = 1,
};

static const uint8_t k_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, CONFIG_LEN, 0, 100),
    TUD_HID_DESCRIPTOR(ITF_HID, 0, HID_ITF_PROTOCOL_KEYBOARD, sizeof(k_report_desc), EP_HID_IN,
                       EP_HID_SIZE, EP_HID_POLL),
};

static const char k_lang[] = {0x09, 0x04}; /* English (US) */
static const char *k_strings[STRING_COUNT] = {k_lang, "STARK ONE", "STARK ONE"};

static volatile bool s_installed;
static volatile stark_usb_host_t s_host;

static void on_event(tinyusb_event_t *event, void *arg)
{
    (void)arg;
    switch (event->id) {
        case TINYUSB_EVENT_ATTACHED:
        case TINYUSB_EVENT_RESUMED:
            s_host = STARK_USB_HOST_MOUNTED;
            break;
        case TINYUSB_EVENT_SUSPENDED:
            s_host = STARK_USB_HOST_SUSPENDED;
            break;
        case TINYUSB_EVENT_DETACHED:
        default:
            s_host = STARK_USB_HOST_NONE;
            break;
    }
}

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return k_report_desc;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                               uint8_t *buffer, uint16_t reqlen)
{
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                           uint8_t const *buffer, uint16_t bufsize)
{
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)bufsize;
}

stark_err_t stark_usb_transport_install(void)
{
    if (s_installed) {
        return STARK_ERR_BUSY;
    }
    tinyusb_config_t cfg = TINYUSB_DEFAULT_CONFIG(on_event, NULL);
    cfg.descriptor.device = &k_device;
    cfg.descriptor.string = k_strings;
    cfg.descriptor.string_count = STRING_COUNT;
    cfg.descriptor.full_speed_config = k_config;
    s_host = STARK_USB_HOST_NONE;
    if (tinyusb_driver_install(&cfg) != ESP_OK) {
        return STARK_ERR_IO;
    }
    s_installed = true;
    return STARK_OK;
}

void stark_usb_transport_uninstall(void)
{
    if (!s_installed) {
        return;
    }
    (void)tinyusb_driver_uninstall();
    s_installed = false;
    s_host = STARK_USB_HOST_NONE;
}

bool stark_usb_transport_installed(void)
{
    return s_installed;
}

stark_usb_host_t stark_usb_transport_host(void)
{
    return s_installed ? s_host : STARK_USB_HOST_NONE;
}

bool stark_usb_transport_send(const uint8_t report[STARK_USB_REPORT_BYTES])
{
    if (!s_installed || s_host != STARK_USB_HOST_MOUNTED || !tud_mounted() || tud_suspended()) {
        return false;
    }
    for (unsigned i = 0u; i < SEND_WAIT_MS && !tud_hid_ready(); i++) {
        vTaskDelay(1);
    }
    return tud_hid_ready() && tud_hid_report(0, report, STARK_USB_REPORT_BYTES);
}
