/*
 * gen_card_fixtures.c — writes one file of each card format using the firmware's own pure
 * writers (STARK-1403, ADR-0039), so tools/starkcard is held to the firmware: a writer that
 * changes a format without the tool following makes the fixture check (run_card_fixtures.cmake)
 * fail. Host build only. Usage: gen_card_fixtures <out-dir>.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hid_record.h"
#include "ir_raw.h"
#include "lf_log.h"
#include "nfc_dump.h"
#include "subghz_raw.h"
#include "ble_svc.h"
#include "survey.h"
#include "wifi_log.h"

static void die(const char *what)
{
    fprintf(stderr, "gen_card_fixtures: %s\n", what);
    exit(1);
}

static FILE *open_out(const char *dir, const char *name)
{
    char path[512];
    (void)snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        die(name);
    }
    return f;
}

/* Emits a line-by-line writer's whole output (lf_log_line / hid_record_line shape). */
#define EMIT_LINES(call, src, linebuf)                                                             \
    do {                                                                                           \
        uint32_t cursor = 0;                                                                       \
        for (;;) {                                                                                 \
            size_t len = 0;                                                                        \
            if (call((src), &cursor, (linebuf), sizeof(linebuf), &len) != STARK_OK) {              \
                die("writer");                                                                     \
            }                                                                                      \
            if (len == 0u) {                                                                       \
                break;                                                                             \
            }                                                                                      \
            (void)fwrite((linebuf), 1u, len, f);                                                   \
        }                                                                                          \
    } while (0)

static void gen_lf(const char *dir)
{
    FILE *f = open_out(dir, "lf_0001.txt");
    lf_tag_t tag;
    memset(&tag, 0, sizeof tag);
    tag.kind = LF_TAG_EM4100;
    tag.em.version = 0x05;
    tag.em.id = 0x1cafbedbu;
    tag.em.rate = 64;
    tag.em.frames = 33;
    lf_ow_dev_t dev;
    memset(&dev, 0, sizeof dev);
    const uint8_t rom[8] = {0x28, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0xa1};
    memcpy(dev.rom, rom, 8);
    dev.has_temp = true;
    dev.temp.c16 = 401; /* 25.0625 C */
    dev.temp.resolution = 12;
    const lf_log_src_t src = {&tag, &dev, 1u, 1};
    char line[LF_LOG_LINE];
    EMIT_LINES(lf_log_line, &src, line);
    (void)fclose(f);
}

static void gen_hid(const char *dir)
{
    FILE *f = open_out(dir, "hid_0001.txt");
    hid_record_src_t src;
    memset(&src, 0, sizeof src);
    src.script = "hello.txt";
    src.bytes = 41;
    src.file_hash = 0x0123abcdu;
    src.lines = 3;
    src.keys = 19;
    src.stream_hash = 0xdeadbeefu;
    src.outcome.end = HID_END_DONE;
    src.outcome.keys = 19;
    src.outcome.ms = 370;
    src.outcome.line = 3;
    char line[HID_RECORD_LINE];
    EMIT_LINES(hid_record_line, &src, line);
    (void)fclose(f);
}

static void gen_wifi(const char *dir)
{
    FILE *f = open_out(dir, "wifi_0001.txt");
    wifi_survey_t s;
    wifi_capture_t c;
    survey_init(&s);
    capture_init(&c);
    survey_set_channel(&s, 6);
    static const uint8_t bssid[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    dot11_frame_t fr;
    memset(&fr, 0, sizeof fr);
    fr.type = DOT11_TYPE_MGMT;
    fr.subtype = DOT11_MGMT_BEACON;
    fr.has_channel = true;
    fr.channel = 6;
    fr.addr3 = bssid;
    if (survey_add(&s, &fr, -42) != STARK_OK) {
        die("survey_add");
    }
    wifi_capture_rec_t r;
    memset(&r, 0, sizeof r);
    r.channel = 6;
    r.subtype = 8;
    r.rssi = -42;
    memcpy(r.bssid, bssid, 6);
    r.seq = 256;
    capture_push(&c, &r);
    ble_svc_t ble;
    memset(&ble, 0, sizeof ble);
    static const uint8_t addr[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    memcpy(ble.dev[0].addr, addr, 6);
    ble.dev[0].addr_type = 1;
    ble.dev[0].rssi_last = -80;
    memcpy(ble.dev[0].name, "Stark", 5);
    ble.dev[0].name_len = 5;
    ble.count = 1;
    ble.reports = 1;
    const wifi_log_src_t src = {&s, &c};
    char line[WIFI_LOG_LINE];
    EMIT_LINES(wifi_log_line, &src, line);
    uint32_t cursor = 0;
    for (;;) {
        size_t len = 0;
        if (ble_svc_line(&ble, &cursor, line, sizeof line, &len) != STARK_OK) {
            die("ble_svc_line");
        }
        if (len == 0u) {
            break;
        }
        (void)fwrite(line, 1u, len, f);
    }
    (void)fwrite("-- end --\n", 1u, 10u, f);
    (void)fclose(f);
}

static void gen_ir(const char *dir)
{
    FILE *f = open_out(dir, "ir_0001.ir");
    ir_signal_t s;
    memset(&s, 0, sizeof s);
    s.carrier_hz = 36000;
    s.frame = (ir_frame_t){.protocol = IR_PROTO_RC6, .address = 0x10, .command = 0x20, .toggle = 1};
    s.timings = (ir_timings_t){.n = 3, .us = {2666, 889, 444}};
    char text[2048];
    size_t len = ir_raw_format(&s, text, sizeof text);
    if (len == 0u) {
        die("ir_raw_format");
    }
    (void)fwrite(text, 1u, len, f);
    (void)fclose(f);
}

static void gen_rf(const char *dir)
{
    FILE *f = open_out(dir, "rf_0001.rf");
    subghz_sym_t sym[4] = {400, -1200, 1200, -400};
    subghz_raw_t raw = {433920000u, SUBGHZ_MOD_OOK, 4800u, sym, 4u};
    char buf[256];
    size_t cursor = 0;
    for (;;) {
        size_t len = 0;
        if (subghz_raw_format(&raw, &cursor, buf, sizeof buf, &len) != STARK_OK) {
            die("subghz_raw_format");
        }
        if (len == 0u) {
            break;
        }
        (void)fwrite(buf, 1u, len, f);
    }
    (void)fclose(f);
}

static void gen_nfc(const char *dir)
{
    FILE *f = open_out(dir, "nfc_0001.nfc");
    nfc_dump_t d;
    memset(&d, 0, sizeof d);
    static const uint8_t uid[7] = {0x04, 0x30, 0x3b, 0x46, 0x51, 0x5c, 0x67};
    memcpy(d.tag.uid, uid, 7);
    d.tag.uid_len = 7;
    d.tag.atqa = 0x0044;
    d.tag.sak = 0x00;
    d.tag.tech = NFC_TECH_NTAG213;
    d.n_pages = 4;
    for (unsigned i = 0; i < 4u * 4u; i++) {
        d.mem[i] = (uint8_t)(i + 1u);
    }
    char buf[NFC_DUMP_LINE_MAX];
    size_t cursor = 0;
    for (;;) {
        size_t len = nfc_dump_format(&d, &cursor, buf, sizeof buf);
        if (len == 0u) {
            break;
        }
        (void)fwrite(buf, 1u, len, f);
    }
    (void)fclose(f);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        die("usage: gen_card_fixtures <out-dir>");
    }
    gen_lf(argv[1]);
    gen_hid(argv[1]);
    gen_wifi(argv[1]);
    gen_ir(argv[1]);
    gen_rf(argv[1]);
    gen_nfc(argv[1]);
    printf("wrote 6 fixtures to %s\n", argv[1]);
    return 0;
}
