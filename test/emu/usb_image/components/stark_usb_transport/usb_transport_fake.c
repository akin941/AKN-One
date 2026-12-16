/*
 * usb_transport_fake.c — test substitute for components/stark_usb_transport (STARK-1204,
 * ADR-0037): a modelled host in place of a USB bus, so stark_hid and the app run in the
 * emulator. USB test image only (test/emu/usb_image). Integration evidence only: nothing here
 * enumerates on a real bus, and its timing and memory figures say nothing about the real stack.
 *
 * emu_usb_scene (a GDB poke, scripts/test_emu.py) picks the host:
 *   0  a host that configures the device HOST_MOUNT_MS after install
 *   1  no host: the device is never configured
 *   2  the host unplugs after emu_usb_after reports
 *   3  the host suspends the bus after emu_usb_after reports
 *   4  the stack does not come up (install fails)
 *
 * The host decodes every press report through its own US table (independent of stark_hid's key
 * map) into a stream: a printable character with or without Shift, '\n' for Enter, '\t' for
 * Tab, and 0x01, modifiers, usage for anything else. Uninstall logs
 *   emu-usb: uninstall reports=<n> keys=<n> hash=0x<FNV-1a of the stream> last=up|held
 * and never the stream itself. `last=up` means the final report released every key.
 */
#include "stark_usb_transport.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tusb.h"

volatile uint8_t emu_usb_scene;
volatile uint16_t emu_usb_after;

enum { SCENE_HOST, SCENE_NO_HOST, SCENE_UNPLUG, SCENE_SUSPEND, SCENE_INSTALL_FAILS };

#define HOST_MOUNT_MS 300u
#define FNV_OFFSET    2166136261u
#define FNV_PRIME     16777619u
#define MOD_SHIFT     0x02u

static bool s_installed;
static TickType_t s_installed_at;
static stark_usb_host_t s_host;
static bool s_mount_logged;
static bool s_gone; /* unplugged or suspended by the scene */
static uint32_t s_reports;
static uint32_t s_keys;
static uint32_t s_hash;
static bool s_last_up;

/* The host's US table: usage -> (unshifted, shifted) legend; 0 where none. */
static void legend(uint8_t usage, char *plain, char *shifted)
{
    static const char k_digits[] = "1234567890";
    static const char k_digits_shift[] = "!@#$%^&*()";
    static const char k_punct[] = " -=[]\\#;'`,./";       /* 0x2C .. 0x38 */
    static const char k_punct_shift[] = " _+{}|~:\"~<>?"; /* the same keys shifted */
    *plain = '\0';
    *shifted = '\0';
    if (usage >= 0x04u && usage <= 0x1Du) {
        *plain = (char)('a' + (usage - 0x04u));
        *shifted = (char)('A' + (usage - 0x04u));
    } else if (usage >= 0x1Eu && usage <= 0x27u) {
        *plain = k_digits[usage - 0x1Eu];
        *shifted = k_digits_shift[usage - 0x1Eu];
    } else if (usage >= 0x2Cu && usage <= 0x38u && usage != 0x32u) { /* 0x32: non-US # */
        *plain = k_punct[usage - 0x2Cu];
        *shifted = k_punct_shift[usage - 0x2Cu];
        if (usage == 0x2Cu) {
            *shifted = '\0'; /* Shift+Space is not a character of its own */
        }
    }
}

static void hash_byte(uint8_t b)
{
    s_hash = (s_hash ^ b) * FNV_PRIME;
}

static void decode(uint8_t mods, uint8_t usage)
{
    char plain = '\0';
    char shifted = '\0';
    legend(usage, &plain, &shifted);
    if (mods == 0u && plain != '\0') {
        hash_byte((uint8_t)plain);
    } else if (mods == MOD_SHIFT && shifted != '\0') {
        hash_byte((uint8_t)shifted);
    } else if (mods == 0u && usage == 0x28u) {
        hash_byte((uint8_t)'\n');
    } else if (mods == 0u && usage == 0x2Bu) {
        hash_byte((uint8_t)'\t');
    } else {
        hash_byte(0x01u);
        hash_byte(mods);
        hash_byte(usage);
    }
}

stark_err_t stark_usb_transport_install(void)
{
    if (s_installed) {
        return STARK_ERR_BUSY;
    }
    if (emu_usb_scene == SCENE_INSTALL_FAILS) {
        printf("emu-usb: install refused (scene 4)\n");
        return STARK_ERR_IO;
    }
    s_installed = true;
    s_installed_at = xTaskGetTickCount();
    s_host = STARK_USB_HOST_NONE;
    s_mount_logged = false;
    s_gone = false;
    s_reports = 0u;
    s_keys = 0u;
    s_hash = FNV_OFFSET;
    s_last_up = true;
    printf("emu-usb: install (scene %u)\n", (unsigned)emu_usb_scene);
    return STARK_OK;
}

void stark_usb_transport_uninstall(void)
{
    if (!s_installed) {
        return;
    }
    printf("emu-usb: uninstall reports=%lu keys=%lu hash=0x%08lx last=%s\n",
           (unsigned long)s_reports, (unsigned long)s_keys, (unsigned long)s_hash,
           s_last_up ? "up" : "held");
    s_installed = false;
    s_host = STARK_USB_HOST_NONE;
}

bool stark_usb_transport_installed(void)
{
    return s_installed;
}

stark_usb_host_t stark_usb_transport_host(void)
{
    if (!s_installed) {
        return STARK_USB_HOST_NONE;
    }
    if (!s_gone && emu_usb_scene != SCENE_NO_HOST &&
        (xTaskGetTickCount() - s_installed_at) >= pdMS_TO_TICKS(HOST_MOUNT_MS)) {
        s_host = STARK_USB_HOST_MOUNTED;
        if (!s_mount_logged) {
            s_mount_logged = true;
            printf("emu-usb: host mounted\n");
        }
    }
    return s_host;
}

bool stark_usb_transport_send(const uint8_t report[STARK_USB_REPORT_BYTES])
{
    if (stark_usb_transport_host() != STARK_USB_HOST_MOUNTED) {
        return false;
    }
    bool scene_ends = (emu_usb_scene == SCENE_UNPLUG || emu_usb_scene == SCENE_SUSPEND);
    if (scene_ends && s_reports >= emu_usb_after) {
        s_gone = true;
        s_host = (emu_usb_scene == SCENE_UNPLUG) ? STARK_USB_HOST_NONE : STARK_USB_HOST_SUSPENDED;
        printf("emu-usb: host %s after %lu reports\n",
               emu_usb_scene == SCENE_UNPLUG ? "unplugged" : "suspended", (unsigned long)s_reports);
        return false;
    }
    static const uint8_t k_zero[STARK_USB_REPORT_BYTES] = {0};
    s_reports++;
    s_last_up = (memcmp(report, k_zero, STARK_USB_REPORT_BYTES) == 0);
    if (report[2] != 0u || report[0] != 0u) {
        s_keys++;
        decode(report[0], report[2]);
    }
    return true;
}

/* ---- the HID class driver's callbacks -------------------------------------------------------
 * NOTE: the production transport defines these for tinyusb's HID class driver. This image links
 * that driver too (the Firmware Update app arms the staging volume through stark_usb_msc and
 * esp_tinyusb, STARK-1505), so the fake supplies inert copies; esp-emu models no USB OTG device,
 * so the stack never runs here and they are never called. */

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return NULL;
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
