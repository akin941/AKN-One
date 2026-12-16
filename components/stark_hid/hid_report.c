/*
 * hid_report.c — boot-protocol keyboard reports (TASKS.md STARK-1201). See hid_report.h.
 */
#include "hid_report.h"

#include <string.h>

void hid_report_press(uint8_t mods, uint8_t usage, uint8_t out[HID_REPORT_BYTES])
{
    memset(out, 0, HID_REPORT_BYTES);
    out[0] = mods;
    out[2] = usage;
}

void hid_report_release(uint8_t out[HID_REPORT_BYTES])
{
    memset(out, 0, HID_REPORT_BYTES);
}
