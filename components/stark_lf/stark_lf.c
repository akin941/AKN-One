/*
 * stark_lf.c — binds lf_mod (the owner decision) to stark_module and stark_lf_transport
 * (stark_lf.h, STARK-1104). Target and emulator; the decision itself is host-tested.
 */
#include "stark_lf.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lf_mod.h"
#include "stark_lf_transport.h"
#include "stark_log.h"
#include "stark_module.h"

static lf_mod_t s_mod;
static bool s_inited;

/* One session at a time, and the module's owner decision never runs under one: a refresh that
 * finds a session running is left pending and run when the session ends (ADR-0035 §2). */
static StaticSemaphore_t s_lock_buf;
static SemaphoreHandle_t s_lock;
static volatile bool s_refresh_pending;

/* The read's scratch edges (32 KB): in PSRAM (linker.lf); the stark_lf code that touches it never
 * starts a flash operation (ADR-0031 §4). */
static lf_sym_t s_edges[LF_SESSION_BUF_EDGES];

static size_t io_list(void *ctx, stark_module_entry_t *out, size_t max)
{
    (void)ctx;
    return stark_module_list(out, max);
}

static stark_err_t io_claim(void *ctx, uint8_t slot, stark_module_lease_t *out)
{
    (void)ctx;
    return stark_module_claim(slot, STARK_CAP_MOD_SPI | STARK_CAP_MOD_IRQ, "lf", out);
}

static void io_release(void *ctx, const stark_module_lease_t *lease)
{
    (void)ctx;
    stark_module_release(lease);
}

static bool io_lease_valid(void *ctx, const stark_module_lease_t *lease)
{
    (void)ctx;
    return stark_module_lease_valid(lease);
}

static stark_err_t io_open(void *ctx, const stark_module_lease_t *lease)
{
    (void)ctx;
    return stark_lf_transport_open(lease);
}

static void io_close(void *ctx)
{
    (void)ctx;
    stark_lf_transport_close();
}

static bool io_line_idle_high(void *ctx)
{
    (void)ctx;
    return stark_lf_transport_line_idle_high();
}

static void io_confirm(void *ctx, uint32_t caps, bool present)
{
    (void)ctx;
    stark_module_confirm(caps, present);
}

static void io_log(void *ctx, lf_mod_log_t what, unsigned a, unsigned b)
{
    (void)ctx;
    switch (what) {
        case LF_MOD_LOG_READY:
            STARK_LOGI("lf", "module ready slot %u 1-wire %s", a, b != 0u ? "idle" : "held low");
            break;
        case LF_MOD_LOG_LOST:
            STARK_LOGI("lf", "module lost slot %u", a);
            break;
        case LF_MOD_LOG_FAIL:
            STARK_LOGI("lf", "module not usable slot %u: %s", a, stark_err_str((stark_err_t)b));
            break;
        default:
            break;
    }
}

static const lf_mod_io_t k_io = {
    io_list,  io_claim,          io_release, io_lease_valid, io_open,
    io_close, io_line_idle_high, io_confirm, io_log,         NULL,
};

static void ensure_init(void)
{
    if (!s_inited) {
        lf_mod_init(&s_mod, &k_io);
        s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
        s_inited = true;
    }
}

void stark_lf_refresh(void)
{
    ensure_init();
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        s_refresh_pending = true; /* run by the session when it ends */
        return;
    }
    (void)lf_mod_refresh(&s_mod);
    (void)xSemaphoreGive(s_lock);
}

/* Takes the session lock; STARK_ERR_BUSY while another session holds it. */
static stark_err_t session_begin(void)
{
    ensure_init();
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return STARK_ERR_BUSY;
    }
    if (!lf_mod_held(&s_mod)) {
        (void)xSemaphoreGive(s_lock);
        return STARK_ERR_STATE;
    }
    return STARK_OK;
}

static void session_end(void)
{
    if (s_refresh_pending) {
        s_refresh_pending = false;
        (void)lf_mod_refresh(&s_mod);
    }
    (void)xSemaphoreGive(s_lock);
}

static uint32_t now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static stark_err_t rd_start(void *ctx)
{
    (void)ctx;
    return stark_lf_transport_reader_start();
}

static size_t rd_take(void *ctx, lf_sym_t *out, size_t max, uint32_t timeout_ms)
{
    (void)ctx;
    return stark_lf_transport_reader_take(out, max, timeout_ms);
}

static void rd_stop(void *ctx)
{
    (void)ctx;
    stark_lf_transport_reader_stop();
}

static const lf_reader_io_t k_reader = {rd_start, rd_take, rd_stop, now_ms, NULL};

stark_err_t stark_lf_read(uint32_t timeout_ms, lf_tag_t *out)
{
    if (out == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    stark_err_t err = session_begin();
    if (err != STARK_OK) {
        return err;
    }
    err = lf_session_read(&k_reader, s_edges, LF_SESSION_BUF_EDGES, timeout_ms, out);
    if (err == STARK_OK && out->kind == LF_TAG_EM4100) {
        STARK_LOGI("lf", "read em4100 rf/%u frames=%u edges=%lu ms=%lu", (unsigned)out->em.rate,
                   (unsigned)out->em.frames, (unsigned long)out->edges,
                   (unsigned long)out->elapsed_ms);
    } else if (err == STARK_OK) {
        STARK_LOGI("lf", "read hid bits=%u frames=%u edges=%lu ms=%lu", (unsigned)out->hid.bits,
                   (unsigned)out->hid.frames, (unsigned long)out->edges,
                   (unsigned long)out->elapsed_ms);
    } else {
        STARK_LOGI("lf", "read none (%s) edges=%lu ms=%lu", stark_err_str(err),
                   (unsigned long)out->edges, (unsigned long)out->elapsed_ms);
    }
    session_end();
    return err;
}

static bool ow_reset(void *ctx)
{
    (void)ctx;
    return stark_lf_transport_ow_reset();
}

static bool ow_read(void *ctx)
{
    (void)ctx;
    return stark_lf_transport_ow_read_bit();
}

/* NOTE: the transport's one bit writer is reached only through this adapter, and the adapter only
 * through stark_onewire, whose command table decides what goes on the wire (ADR-0034 §4). */
static void ow_write(void *ctx, bool bit)
{
    (void)ctx;
    stark_lf_transport_ow_write_bit(bit);
}

static void ow_delay(void *ctx, uint32_t ms)
{
    (void)ctx;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static const ow_bus_t k_bus = {ow_reset, ow_read, ow_write, NULL};

stark_err_t stark_lf_ow_scan(lf_ow_dev_t *out, size_t max, size_t *n)
{
    if (out == NULL || n == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    *n = 0;
    stark_err_t err = session_begin();
    if (err != STARK_OK) {
        return err;
    }
    if (!stark_lf_transport_line_idle_high()) {
        STARK_LOGI("lf", "1-wire line held low");
        session_end();
        return STARK_ERR_STATE;
    }
    err = lf_ow_scan(&k_bus, ow_delay, NULL, out, max, n);
    unsigned thermos = 0;
    unsigned failed = 0;
    for (size_t i = 0; i < *n; i++) {
        thermos += out[i].has_temp ? 1u : 0u;
        failed += out[i].temp_failed ? 1u : 0u;
    }
    STARK_LOGI("lf", "1-wire n=%u thermometers=%u failed=%u (%s)", (unsigned)*n, thermos, failed,
               stark_err_str(err));
    session_end();
    return err;
}

bool stark_lf_present(void)
{
    return s_inited && lf_mod_held(&s_mod);
}
