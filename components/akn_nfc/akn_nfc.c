/*
 * akn_nfc.c — the NFC service's target port (akn_nfc.h): binds the pure
 * PN532 driver (or, when no PN532 answers, the RC522 driver, AKN-1603) to
 * akn_nfc_transport and FreeRTOS time, and runs the NFC task. Every reader
 * command after init is issued by that task, so the driver is never shared;
 * the pure poll state machine and reader decide what it does (AKN-0403).
 * Target-only.
 */
#include "akn_nfc.h"
#include <stdatomic.h>
#include "esp_attr.h"
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nfc_frontend.h"
#include "nfc_ident.h"
#include "nfc_poll.h"
#include "nfc_reader.h"
#include "nfc_writer.h"
#include "pn532.h"
#include "rc522.h"
#include "sdkconfig.h"
#include "akn_event.h"
#include "akn_log.h"
#include "akn_nfc_transport.h"

#define NFC_CORE 0 /* the UI task runs on core 1 */

static EXT_RAM_BSS_ATTR pn532_t s_pn532;
static rc522_t s_rc522;
static nfc_frontend_t s_fe; /* the PN532's, or the RC522's once one was found instead */
static bool s_rc522_active;
static _Atomic int s_module = AKN_NFC_NOT_FITTED;
static atomic_bool s_want_poll;

static StackType_t s_stack[CONFIG_AKN_NFC_TASK_STACK / sizeof(StackType_t)];
static StaticTask_t s_tcb;
static TaskHandle_t s_task;
static StaticSemaphore_t s_lock_buf;
static SemaphoreHandle_t s_lock; /* guards s_snap and s_has_tag */
static EXT_RAM_BSS_ATTR akn_nfc_read_t s_snap;
static bool s_has_tag;
static EXT_RAM_BSS_ATTR akn_nfc_read_t s_work; /* the NFC task's own read */
static nfc_poll_t s_poll;
static nfc_idle_t s_idle;
static akn_err_t s_idle_err = AKN_OK; /* the last failed detection, logged once */
static bool s_field;
static atomic_bool s_write_pending; /* the request below belongs to the task while set */
static nfc_tag_t s_write_tag;
static EXT_RAM_BSS_ATTR uint8_t s_write_msg[NFC_NDEF_MAX];
static size_t s_write_len;
static _Atomic int s_write_err = AKN_OK;
static atomic_bool s_dump_pending; /* *s_dump_out belongs to the task while set */
static nfc_dump_t *s_dump_out;
static _Atomic int s_dump_err = AKN_OK;
static atomic_bool s_mf_dump_pending; /* AKN-0013, ADR-0054: *s_mf_dump_out belongs to the task */
static mifare_dump_t *s_mf_dump_out;
static nfc_tag_t s_mf_dump_tag;
static _Atomic int s_mf_dump_err = AKN_OK;
static atomic_bool s_mf_write_pending; /* s_mf_write_* belong to the task while set */
static nfc_tag_t s_mf_write_tag;
static uint8_t s_mf_write_block;
static uint8_t s_mf_write_data[MIFARE_BLOCK_BYTES];
static bool s_mf_write_armed;
static _Atomic int s_mf_write_err = AKN_OK;
static atomic_bool s_mf_read_pending; /* s_mf_read_* belong to the task while set */
static nfc_tag_t s_mf_read_tag;
static uint8_t s_mf_read_block;
static uint8_t *s_mf_read_out;
static _Atomic int s_mf_read_err = AKN_OK;

static akn_err_t io_write(void *ctx, const uint8_t *buf, size_t len)
{
    (void)ctx;
    return akn_nfc_transport_write(buf, len, CONFIG_AKN_NFC_I2C_TIMEOUT_MS);
}

static akn_err_t io_read(void *ctx, uint8_t *buf, size_t len)
{
    (void)ctx;
    return akn_nfc_transport_read(buf, len, CONFIG_AKN_NFC_I2C_TIMEOUT_MS);
}

static uint32_t io_now(void *ctx)
{
    (void)ctx;
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void io_delay(void *ctx, uint32_t ms)
{
    (void)ctx;
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

static const pn532_io_t k_io = {io_write, io_read, io_now, io_delay, NULL};

static akn_err_t rc_write(void *ctx, uint8_t reg, const uint8_t *buf, size_t len)
{
    (void)ctx;
    return akn_nfc_transport_spi_write(reg, buf, len);
}

static akn_err_t rc_read(void *ctx, uint8_t reg, uint8_t *buf, size_t len)
{
    (void)ctx;
    return akn_nfc_transport_spi_read(reg, buf, len);
}

static const rc522_io_t k_rc522_io = {rc_write, rc_read, io_now, io_delay, NULL};

static void publish(int32_t what)
{
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_NFC;
    e.system.arg = what;
    (void)akn_event_publish(&e);
}

static void set_tag(const akn_nfc_read_t *r)
{
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    if (r != NULL) {
        s_snap = *r;
    }
    s_has_tag = r != NULL;
    (void)xSemaphoreGive(s_lock);
}

static void log_tag(const akn_nfc_read_t *r)
{
    char uid[2 * NFC_UID_MAX + 1];
    for (unsigned i = 0; i < r->tag.uid_len; i++) {
        snprintf(uid + 2 * i, 3, "%02X", r->tag.uid[i]);
    }
    uid[2 * r->tag.uid_len] = '\0';
    AKN_LOGI("nfc", "tag %s uid=%s atqa=%04X sak=%02X", nfc_tech_name(r->tag.tech), uid,
               (unsigned)r->tag.atqa, (unsigned)r->tag.sak);
    if (r->read_err != AKN_OK) {
        AKN_LOGW("nfc", "read stopped: %s", akn_err_str(r->read_err));
    } else if (r->ndef_present) {
        AKN_LOGI("nfc", "ndef %u B", (unsigned)r->ndef_len);
    } else if (nfc_tech_is_type2(r->tag.tech)) {
        AKN_LOGI("nfc", "no ndef");
    }
}

/* The field follows s_want_poll; turning it off forgets the tag. */
static void apply_field(void)
{
    bool want = atomic_load(&s_want_poll);
    if (want == s_field || akn_nfc_module() != AKN_NFC_READY) {
        return;
    }
    if (s_fe.field(s_fe.ctx, want) != AKN_OK) {
        return; /* the next poll's error counts towards a module loss */
    }
    s_field = want;
    AKN_LOGI("nfc", "field %s", want ? "on" : "off");
    if (!want) {
        nfc_poll_init(&s_poll);
        set_tag(NULL);
    }
}

static void poll_once(uint32_t now)
{
    if (s_poll.state == NFC_POLL_RECOVERING) {
        if (!nfc_poll_recover_due(&s_poll, now)) {
            return;
        }
        nfc_chip_t chip;
        akn_err_t err = s_fe.detect(s_fe.ctx, &chip);
        if (nfc_poll_recovered(&s_poll, err, now) == NFC_POLL_BACK) {
            atomic_store(&s_module, AKN_NFC_READY);
            s_field = false; /* detection leaves it off; apply_field() turns it on again */
            AKN_LOGI("nfc", "module back");
            publish(AKN_NFC_EVT_MODULE);
        }
        return;
    }
    bool found = false;
    nfc_tag_t tag;
    akn_err_t err = nfc_reader_poll(&s_fe, &found, &tag);
    switch (nfc_poll_result(&s_poll, err, found, &tag, now)) {
        case NFC_POLL_TAG:
            nfc_reader_read(&s_fe, &tag, &s_work);
            set_tag(&s_work);
            log_tag(&s_work);
            publish(AKN_NFC_EVT_TAG);
            return;
        case NFC_POLL_LEFT:
            set_tag(NULL);
            AKN_LOGI("nfc", "tag left");
            publish(AKN_NFC_EVT_LEFT);
            break;
        case NFC_POLL_LOST:
            set_tag(NULL);
            atomic_store(&s_module, AKN_NFC_LOST);
            AKN_LOGW("nfc", "module lost");
            publish(AKN_NFC_EVT_MODULE);
            return;
        case NFC_POLL_NONE:
        case NFC_POLL_BACK:
        default:
            break;
    }
    if (found) {
        nfc_reader_release(&s_fe);
    }
}

/* A confirmed write, then the tag read again so the snapshot shows the result. */
static void write_once(uint32_t now)
{
    uint16_t pages = 0;
    akn_err_t err = nfc_writer_write(&s_fe, &s_write_tag, s_write_msg, s_write_len, &pages);
    atomic_store(&s_write_err, err);
    if (err == AKN_OK) {
        AKN_LOGI("nfc", "write ok %u pages", (unsigned)pages);
    } else {
        AKN_LOGW("nfc", "write failed: %s (%u pages written)", akn_err_str(err),
                   (unsigned)pages);
    }
    atomic_store(&s_write_pending, false);
    publish(err == AKN_OK ? AKN_NFC_EVT_WRITE_DONE : AKN_NFC_EVT_WRITE_FAILED);
    nfc_poll_init(&s_poll); /* the next poll reads whatever is there now */
    poll_once(now);
}

/* A dump of the present tag into the caller's buffer. */
static void dump_once(void)
{
    nfc_tag_t tag;
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    bool has = s_has_tag;
    tag = s_snap.tag;
    (void)xSemaphoreGive(s_lock);
    akn_err_t err = has ? nfc_reader_dump(&s_fe, &tag, s_dump_out) : AKN_ERR_NOT_FOUND;
    atomic_store(&s_dump_err, err);
    if (err == AKN_OK) {
        AKN_LOGI("nfc", "dump %u pages", (unsigned)s_dump_out->n_pages);
    } else {
        AKN_LOGW("nfc", "dump failed: %s", akn_err_str(err));
    }
    atomic_store(&s_dump_pending, false);
    publish(err == AKN_OK ? AKN_NFC_EVT_DUMP_DONE : AKN_NFC_EVT_DUMP_FAILED);
}

/* Selects the expected Classical tag again (same UID) for a MIFARE operation. */
static akn_err_t mifare_prepare(const nfc_tag_t *expect)
{
    if (!s_rc522_active) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    bool found = false;
    nfc_tag_t now;
    memset(&now, 0, sizeof now);
    AKN_CHECK_RET(rc522_activate(&s_rc522, &found, &now));
    if (!found) {
        return AKN_ERR_NOT_FOUND;
    }
    if (now.uid_len != expect->uid_len ||
        memcmp(now.uid, expect->uid, expect->uid_len) != 0) {
        return AKN_ERR_STATE;
    }
    return AKN_OK;
}

/* Dictionary dump of the selected Classic tag into the caller's buffer. */
static void mf_dump_once(void)
{
    akn_err_t err = mifare_prepare(&s_mf_dump_tag);
    if (err == AKN_OK) {
        err = mifare_dump_card(&s_rc522, &s_mf_dump_tag, s_mf_dump_out);
        if (err == AKN_OK) {
            /* No RTC on the board: metadata timestamp is monotonic uptime. */
            s_mf_dump_out->uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
        }
        s_fe.release(s_fe.ctx);
    }
    atomic_store(&s_mf_dump_err, err);
    if (err == AKN_OK) {
        AKN_LOGI("nfc", "mifare dump %u blocks, %u sectors authed, %u failed",
                   (unsigned)s_mf_dump_out->blocks_read,
                   (unsigned)s_mf_dump_out->sectors_authed,
                   (unsigned)s_mf_dump_out->sectors_failed);
    } else {
        AKN_LOGW("nfc", "mifare dump failed: %s", akn_err_str(err));
    }
    atomic_store(&s_mf_dump_pending, false);
    publish(err == AKN_OK ? AKN_NFC_EVT_MIFARE_DONE : AKN_NFC_EVT_MIFARE_FAILED);
}

/* One dictionary-authenticated block read on the selected Classic tag. */
static void mf_read_once(void)
{
    akn_err_t err = mifare_prepare(&s_mf_read_tag);
    if (err == AKN_OK) {
        mifare_session_t s;
        mifare_session_init(&s, &s_mf_read_tag);
        err = mifare_read_block(&s_rc522, &s, s_mf_read_block, s_mf_read_out);
        rc522_deauthenticate(&s_rc522);
        s_fe.release(s_fe.ctx);
    }
    atomic_store(&s_mf_read_err, err);
    if (err == AKN_OK) {
        AKN_LOGI("nfc", "mifare read block %u ok", (unsigned)s_mf_read_block);
    } else {
        AKN_LOGW("nfc", "mifare read block %u failed: %s", (unsigned)s_mf_read_block,
                   akn_err_str(err));
    }
    atomic_store(&s_mf_read_pending, false);
    publish(err == AKN_OK ? AKN_NFC_EVT_MIFARE_DONE : AKN_NFC_EVT_MIFARE_FAILED);
}

/* One dictionary-authenticated block write on the selected Classic tag. */
static void mf_write_once(void)
{
    akn_err_t err = mifare_prepare(&s_mf_write_tag);
    if (err == AKN_OK) {
        mifare_session_t s;
        mifare_session_init(&s, &s_mf_write_tag);
        err = mifare_write_block(&s_rc522, &s, s_mf_write_block, s_mf_write_data,
                                 s_mf_write_armed);
        rc522_deauthenticate(&s_rc522);
        s_fe.release(s_fe.ctx);
    }
    atomic_store(&s_mf_write_err, err);
    if (err == AKN_OK) {
        AKN_LOGI("nfc", "mifare write block %u ok", (unsigned)s_mf_write_block);
    } else {
        AKN_LOGW("nfc", "mifare write block %u failed: %s", (unsigned)s_mf_write_block,
                   akn_err_str(err));
    }
    atomic_store(&s_mf_write_pending, false);
    publish(err == AKN_OK ? AKN_NFC_EVT_MIFARE_DONE : AKN_NFC_EVT_MIFARE_FAILED);
}

static void log_found(const nfc_chip_t *chip)
{
    if (s_rc522_active) {
        AKN_LOGI("nfc", "rc522 version=0x%02X", (unsigned)chip->ver);
    } else {
        AKN_LOGI("nfc", "pn532 fw %u.%u", (unsigned)chip->ver, (unsigned)chip->rev);
    }
}

/* Does the reader answer? The PN532 by an address ACK, the RC522 (SPI has no ACK) by
 * its VersionReg. */
static bool reader_answers(void)
{
    if (s_rc522_active) {
        return rc522_present(&s_rc522) == AKN_OK;
    }
    return akn_nfc_transport_present(CONFIG_AKN_NFC_I2C_TIMEOUT_MS) == AKN_OK;
}

/* No app polls: follow the reader, field off (AKN-0504). */
static void idle_once(void)
{
    bool ready = akn_nfc_module() == AKN_NFC_READY;
    bool answered = reader_answers();
    switch (nfc_idle_step(&s_idle, answered, ready)) {
        case NFC_IDLE_LOST:
            atomic_store(&s_module, AKN_NFC_LOST);
            AKN_LOGW("nfc", "module lost");
            publish(AKN_NFC_EVT_MODULE);
            break;
        case NFC_IDLE_DETECT: {
            nfc_chip_t chip;
            akn_err_t err = s_fe.detect(s_fe.ctx, &chip);
            if (err == AKN_OK) {
                s_idle_err = AKN_OK;
                s_field = false; /* detection leaves it off */
                nfc_poll_init(&s_poll);
                atomic_store(&s_module, AKN_NFC_READY);
                log_found(&chip);
                publish(AKN_NFC_EVT_MODULE);
            } else if (err != s_idle_err) {
                s_idle_err = err; /* something answers, and it is not a reader we can use */
                if (s_rc522_active) {
                    AKN_LOGW("nfc", "rc522 is not usable: %s", akn_err_str(err));
                } else {
                    AKN_LOGW("nfc", "device at 0x24 is not usable: %s", akn_err_str(err));
                }
            }
            break;
        }
        case NFC_IDLE_NONE:
        default:
            if (!answered) {
                s_idle_err = AKN_OK;
            }
            break;
    }
}

static void nfc_task(void *arg)
{
    (void)arg;
    for (;;) {
        /* NOTE: wake on the poll period whenever polling is wanted, not only
         * while the field is on — after a recovery the field is off until
         * apply_field() turns it on again, and waiting forever would stop
         * polling for good (caught by storage/v04-nfc-app). */
        bool polling = atomic_load(&s_want_poll) || s_field || s_poll.state == NFC_POLL_RECOVERING;
        (void)ulTaskNotifyTake(
            pdTRUE, pdMS_TO_TICKS(polling ? CONFIG_AKN_NFC_POLL_MS : CONFIG_AKN_NFC_IDLE_MS));
        if (s_poll.state != NFC_POLL_RECOVERING) {
            apply_field();
        }
        if (!atomic_load(&s_want_poll)) {
            if (s_poll.state == NFC_POLL_RECOVERING) {
                nfc_poll_init(&s_poll); /* stopped while lost: try again at the next start */
            }
            if (akn_nfc_module() != AKN_NFC_READY) {
                s_field = false; /* nothing there to hold a field on */
            }
            if (!s_field) {
                idle_once();
            }
            continue;
        }
        uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
        bool ready = s_field && s_poll.state != NFC_POLL_RECOVERING;
        if (atomic_load(&s_write_pending) && ready) {
            write_once(now);
        } else if (atomic_load(&s_dump_pending) && ready) {
            dump_once();
        } else if (atomic_load(&s_mf_dump_pending) && ready) {
            mf_dump_once();
        } else if (atomic_load(&s_mf_write_pending) && ready) {
            mf_write_once();
        } else if (atomic_load(&s_mf_read_pending) && ready) {
            mf_read_once();
        } else {
            poll_once(now);
        }
    }
}

static akn_err_t want_poll(bool on)
{
    if (s_task == NULL) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    atomic_store(&s_want_poll, on);
    xTaskNotifyGive(s_task);
    return AKN_OK;
}

akn_err_t akn_nfc_start(void)
{
    if (akn_nfc_module() == AKN_NFC_NOT_FITTED || akn_nfc_module() == AKN_NFC_ABSENT) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    return want_poll(true);
}

akn_err_t akn_nfc_stop(void)
{
    return want_poll(false);
}

static bool any_pending(void)
{
    return atomic_load(&s_write_pending) || atomic_load(&s_dump_pending) ||
           atomic_load(&s_mf_dump_pending) || atomic_load(&s_mf_write_pending) ||
           atomic_load(&s_mf_read_pending);
}

akn_err_t akn_nfc_write_ndef(const uint8_t *uid, uint8_t uid_len, const uint8_t *msg,
                                 size_t len)
{
    if (uid == NULL || uid_len == 0 || uid_len > NFC_UID_MAX || (len > 0 && msg == NULL) ||
        len > NFC_NDEF_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_task == NULL || !atomic_load(&s_want_poll)) {
        return AKN_ERR_STATE;
    }
    if (any_pending()) {
        return AKN_ERR_BUSY;
    }
    memset(&s_write_tag, 0, sizeof s_write_tag);
    memcpy(s_write_tag.uid, uid, uid_len);
    s_write_tag.uid_len = uid_len;
    if (len > 0) {
        memcpy(s_write_msg, msg, len);
    }
    s_write_len = len;
    atomic_store(&s_write_pending, true);
    xTaskNotifyGive(s_task);
    return AKN_OK;
}

akn_err_t akn_nfc_write_result(void)
{
    return (akn_err_t)atomic_load(&s_write_err);
}

akn_err_t akn_nfc_request_dump(nfc_dump_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_task == NULL || !atomic_load(&s_want_poll)) {
        return AKN_ERR_STATE;
    }
    if (any_pending()) {
        return AKN_ERR_BUSY;
    }
    s_dump_out = out;
    atomic_store(&s_dump_pending, true);
    xTaskNotifyGive(s_task);
    return AKN_OK;
}

akn_err_t akn_nfc_dump_result(void)
{
    return (akn_err_t)atomic_load(&s_dump_err);
}

static akn_err_t take_tag(nfc_tag_t *tag)
{
    if (s_lock == NULL) {
        return AKN_ERR_NOT_FOUND;
    }
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    bool has = s_has_tag;
    if (has) {
        *tag = s_snap.tag;
    }
    (void)xSemaphoreGive(s_lock);
    return has ? AKN_OK : AKN_ERR_STATE;
}

bool akn_nfc_mifare_supported(void)
{
    return s_rc522_active && akn_nfc_module() == AKN_NFC_READY;
}

akn_err_t akn_nfc_request_mifare_dump(mifare_dump_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_task == NULL || !atomic_load(&s_want_poll)) {
        return AKN_ERR_STATE;
    }
    if (!akn_nfc_mifare_supported()) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (any_pending()) {
        return AKN_ERR_BUSY;
    }
    nfc_tag_t tag;
    AKN_CHECK_RET(take_tag(&tag));
    if (!mifare_tech_is_classic(tag.tech)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    s_mf_dump_tag = tag;
    s_mf_dump_out = out;
    atomic_store(&s_mf_dump_pending, true);
    xTaskNotifyGive(s_task);
    return AKN_OK;
}

akn_err_t akn_nfc_mifare_dump_result(void)
{
    return (akn_err_t)atomic_load(&s_mf_dump_err);
}

akn_err_t akn_nfc_mifare_write_block(uint8_t block, const uint8_t data[MIFARE_BLOCK_BYTES],
                                     bool trailer_armed)
{
    if (data == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_task == NULL || !atomic_load(&s_want_poll)) {
        return AKN_ERR_STATE;
    }
    if (!akn_nfc_mifare_supported()) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (any_pending()) {
        return AKN_ERR_BUSY;
    }
    nfc_tag_t tag;
    AKN_CHECK_RET(take_tag(&tag));
    if (!mifare_tech_is_classic(tag.tech)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (!mifare_block_valid(tag.tech, block)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (mifare_block_is_trailer(tag.tech, block) && !trailer_armed) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    s_mf_write_tag = tag;
    s_mf_write_block = block;
    memcpy(s_mf_write_data, data, MIFARE_BLOCK_BYTES);
    s_mf_write_armed = trailer_armed;
    atomic_store(&s_mf_write_pending, true);
    xTaskNotifyGive(s_task);
    return AKN_OK;
}

akn_err_t akn_nfc_mifare_write_result(void)
{
    return (akn_err_t)atomic_load(&s_mf_write_err);
}

akn_err_t akn_nfc_mifare_read_block(uint8_t block, uint8_t out[MIFARE_BLOCK_BYTES])
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_task == NULL || !atomic_load(&s_want_poll)) {
        return AKN_ERR_STATE;
    }
    if (!akn_nfc_mifare_supported()) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (any_pending()) {
        return AKN_ERR_BUSY;
    }
    nfc_tag_t tag;
    AKN_CHECK_RET(take_tag(&tag));
    if (!mifare_tech_is_classic(tag.tech)) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (!mifare_block_valid(tag.tech, block)) {
        return AKN_ERR_INVALID_ARG;
    }
    s_mf_read_tag = tag;
    s_mf_read_block = block;
    s_mf_read_out = out;
    atomic_store(&s_mf_read_pending, true);
    xTaskNotifyGive(s_task);
    return AKN_OK;
}

akn_err_t akn_nfc_mifare_read_result(void)
{
    return (akn_err_t)atomic_load(&s_mf_read_err);
}

akn_err_t akn_nfc_take(akn_nfc_read_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_lock == NULL) {
        return AKN_ERR_NOT_FOUND;
    }
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
    bool has = s_has_tag;
    if (has) {
        *out = s_snap;
    }
    (void)xSemaphoreGive(s_lock);
    return has ? AKN_OK : AKN_ERR_NOT_FOUND;
}

/*
 * The RC522 on SPI2, tried only when no PN532 answers (ADR-0045). True when one is ready;
 * quiet when the board has no RC522 wired, so a PN532 board logs exactly as before.
 */
static bool try_rc522(void)
{
    if (akn_nfc_transport_spi_open() != AKN_OK) {
        return false;
    }
    rc522_bind(&s_rc522, &k_rc522_io);
    uint8_t version = 0;
    akn_err_t err = rc522_detect(&s_rc522, &version);
    if (err != AKN_OK) {
        if (err == AKN_ERR_NOT_SUPPORTED) {
            AKN_LOGW("nfc", "unexpected rc522 version 0x%02X", (unsigned)version);
        } else {
            AKN_LOGI("nfc", "no rc522 (%s)", akn_err_str(err));
        }
        akn_nfc_transport_spi_close();
        return false;
    }
    nfc_frontend_rc522(&s_fe, &s_rc522);
    s_rc522_active = true;
    atomic_store(&s_module, AKN_NFC_READY);
    AKN_LOGI("nfc", "rc522 version=0x%02X", (unsigned)version);
    return true;
}

static akn_err_t start_task(void)
{
    nfc_poll_init(&s_poll);
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    }
    /* The task runs with or without a reader: it notices one arriving (AKN-0504). */
    s_task = xTaskCreateStaticPinnedToCore(nfc_task, "akn_nfc",
                                           (uint32_t)(sizeof s_stack / sizeof s_stack[0]), NULL,
                                           CONFIG_AKN_NFC_TASK_PRIO, s_stack, &s_tcb, NFC_CORE);
    return s_task != NULL ? AKN_OK : AKN_ERR_NO_MEM;
}

akn_err_t akn_nfc_init(void)
{
    akn_err_t err = akn_nfc_transport_open();
    if (err == AKN_ERR_NOT_SUPPORTED) {
        if (try_rc522()) {
            return start_task();
        }
        atomic_store(&s_module, AKN_NFC_NOT_FITTED);
        AKN_LOGI("nfc", "not fitted");
        return AKN_OK;
    }
    if (err != AKN_OK) {
        if (try_rc522()) {
            return start_task();
        }
        atomic_store(&s_module, AKN_NFC_ABSENT);
        AKN_LOGW("nfc", "no module (%s)", akn_err_str(err));
        return AKN_OK;
    }
    pn532_bind(&s_pn532, &k_io);
    nfc_frontend_pn532(&s_fe, &s_pn532);
    nfc_chip_t chip;
    err = s_fe.detect(s_fe.ctx, &chip);
    if (err == AKN_OK) {
        atomic_store(&s_module, AKN_NFC_READY);
        log_found(&chip);
    } else if (err == AKN_ERR_NOT_SUPPORTED) {
        atomic_store(&s_module, AKN_NFC_ABSENT);
        s_idle_err = err;
        AKN_LOGW("nfc", "unexpected chip 0x%02x", (unsigned)chip.ic);
    } else if (err != AKN_ERR_NOT_FOUND || !try_rc522()) {
        atomic_store(&s_module, AKN_NFC_ABSENT);
        AKN_LOGI("nfc", "no module (%s)", akn_err_str(err));
    }
    return start_task();
}

akn_nfc_module_t akn_nfc_module(void)
{
    return (akn_nfc_module_t)atomic_load(&s_module);
}
