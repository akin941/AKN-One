/*
 * ble_transport.c — the production BLE transport (STARK-1006, ADR-0027/0029):
 * the only NimBLE caller. A passive observer scan into a bounded queue; the
 * service drains it. Receive-only — no advertise/connect/transmit path exists
 * (ADR-0027 §3). Opened lazily by the service, never at boot (ADR-0028), so the
 * unmodelled BT path is not exercised in the emulator; the radio test image
 * (ADR-0032) swaps this component for a fake. Target-only: its behaviour on air is a
 * physical HIL gate (ADR-0031 §7).
 */
#include "stark_ble_transport.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

/* NOTE: NimBLE's os_mbuf.h has an inline int->uint16_t narrowing that trips our
 * -Wconversion (an error under ESP-IDF's -Werror). It is vendor code we must
 * include; suppress the warning only across these headers, exactly as
 * cmake/stark_flags.cmake drops -Wundef for ESP-IDF's public headers. Our own
 * code below keeps -Wconversion. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "nimble/nimble_npl.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#pragma GCC diagnostic pop

/* One advertising report handed from the NimBLE host task to the service. */
typedef struct {
    uint8_t addr[6];
    uint8_t addr_type;
    int8_t rssi;
    uint8_t ad_len;
    uint8_t ad[STARK_BLE_AD_MAX];
} ble_rx_rec_t;

#define BLE_RX_QUEUE_LEN 16u

/*
 * NOTE: concurrency. The caller (the stark_ble service, via the app) only writes
 * s_want and posts s_reconcile; every scan start/cancel and every read or write of
 * s_synced / s_scanning happens in the NimBLE host task — in on_sync, on_reset, the
 * GAP callback and reconcile(), which NimBLE runs one at a time. So the scan state has
 * one writer and open/close cannot race a sync or a controller reset (ADR-0029).
 * The queue and the event live for the session, so a late GAP callback after close
 * always finds them (its report is simply not taken).
 */
static QueueHandle_t s_queue;
static bool s_inited;      /* nimble_port_init done once (host task runs for the session) */
static atomic_bool s_want; /* the caller wants reports (the scan should run) */
static bool s_synced;      /* host task only: the controller/host are in sync */
static bool s_scanning;    /* host task only: a ble_gap_disc is active */
static struct ble_npl_event s_reconcile;

static int gap_event(struct ble_gap_event *event, void *arg);

/* Host task: bring the scan in line with s_want. A failed ble_gap_disc leaves
 * s_scanning false, so the next sync or open tries again. */
static void reconcile(void)
{
    bool want = atomic_load(&s_want);
    if (want && s_synced && !s_scanning) {
        struct ble_gap_disc_params params;
        memset(&params, 0, sizeof params);
        params.passive = 1;           /* listen only — never send a scan request */
        params.filter_duplicates = 0; /* a survey wants repeats */
        s_scanning =
            ble_gap_disc(BLE_OWN_ADDR_PUBLIC, BLE_HS_FOREVER, &params, gap_event, NULL) == 0;
    } else if (!want && s_scanning) {
        (void)ble_gap_disc_cancel();
        s_scanning = false;
    }
}

static void reconcile_event(struct ble_npl_event *ev)
{
    (void)ev;
    reconcile();
}

/* NimBLE GAP callback (host-task context). Drops reports when the queue is full
 * — a survey tolerates loss and never blocks the stack — or when nobody wants them. */
static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    if (event->type == BLE_GAP_EVENT_DISC_COMPLETE) {
        s_scanning = false; /* the controller ended it; restart if still wanted */
        reconcile();
        return 0;
    }
    if (event->type != BLE_GAP_EVENT_DISC || !atomic_load(&s_want)) {
        return 0;
    }
    const struct ble_gap_disc_desc *d = &event->disc;
    ble_rx_rec_t rec;
    memset(&rec, 0, sizeof rec);
    memcpy(rec.addr, d->addr.val, 6);
    rec.addr_type = d->addr.type;
    rec.rssi = (int8_t)d->rssi;
    uint8_t n = d->length_data;
    if (n > STARK_BLE_AD_MAX) {
        n = STARK_BLE_AD_MAX;
    }
    rec.ad_len = n;
    if (n > 0u && d->data != NULL) {
        memcpy(rec.ad, d->data, n);
    }
    (void)xQueueSend(s_queue, &rec, 0);
    return 0;
}

/* NimBLE calls this once the controller/host are in sync (host task). */
static void on_sync(void)
{
    s_synced = true;
    reconcile();
}

/* The host lost sync with the controller (host task): any scan is gone; on_sync
 * follows once it is back, and reconciles. */
static void on_reset(int reason)
{
    (void)reason;
    s_synced = false;
    s_scanning = false;
}

static void host_task(void *param)
{
    (void)param;
    /* Runs for the rest of the session. The host and controller are brought up
     * once on the first open and never torn down: a passive observer has no
     * teardown worth the cost, and NimBLE's ble_hs_deinit pulls in the security
     * manager (ble_sm) that an observer-only build does not compile. open/close
     * just ask this task to start and cancel the scan (ADR-0029). */
    nimble_port_run();
}

stark_err_t stark_ble_transport_open(void)
{
    if (s_queue == NULL) {
        s_queue = xQueueCreate(BLE_RX_QUEUE_LEN, sizeof(ble_rx_rec_t));
        if (s_queue == NULL) {
            return STARK_ERR_NO_MEM;
        }
    }
    if (!s_inited) {
        if (nimble_port_init() != ESP_OK) {
            return STARK_ERR_IO;
        }
        ble_npl_event_init(&s_reconcile, reconcile_event, NULL);
        ble_hs_cfg.sync_cb = on_sync;
        ble_hs_cfg.reset_cb = on_reset;
        nimble_port_freertos_init(host_task);
        s_inited = true;
    }
    xQueueReset(s_queue); /* no report from an earlier session */
    atomic_store(&s_want, true);
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_reconcile);
    return STARK_OK;
}

void stark_ble_transport_close(void)
{
    atomic_store(&s_want, false);
    if (s_inited) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_reconcile);
    }
    if (s_queue != NULL) {
        xQueueReset(s_queue);
    }
}

bool stark_ble_transport_rx(uint8_t *ad_buf, size_t cap, size_t *ad_len, uint8_t addr_out[6],
                            uint8_t *addr_type, int8_t *rssi, uint32_t timeout_ms)
{
    if (!atomic_load(&s_want) || s_queue == NULL || cap == 0u || ad_buf == NULL || ad_len == NULL ||
        addr_out == NULL || addr_type == NULL || rssi == NULL) {
        return false;
    }
    ble_rx_rec_t rec;
    if (xQueueReceive(s_queue, &rec, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return false;
    }
    size_t n = rec.ad_len;
    if (n > cap) {
        n = cap;
    }
    memcpy(ad_buf, rec.ad, n);
    memcpy(addr_out, rec.addr, 6);
    *ad_len = n;
    *addr_type = rec.addr_type;
    *rssi = rec.rssi;
    return true;
}
