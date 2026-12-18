/*
 * ble_gatt_port.c — NimBLE GATT client port for akn_ble_gatt (TASKS.md
 * AKN-0012 AC 1/2, ADR-0062). Target-only: the only file in this component
 * that calls NimBLE or the BT controller. Connects to one explicitly chosen
 * address (ble_gap_connect), discovers all primary services
 * (ble_gattc_disc_all_svcs) and each service's characteristics
 * (ble_gattc_disc_all_chrs), optionally performs one explicit read
 * (ble_gattc_read) and disconnects cleanly (ble_gap_terminate /
 * ble_gap_conn_cancel).
 *
 * No write, notify-subscribe or pairing call exists here. The stack is
 * brought up lazily on the first connect and never at boot; if the passive
 * observer transport (or the advertising port) already brought NimBLE up
 * for the session, this port reuses that host. The pure arbiter in
 * adv_policy.c keeps the passive scan from running while a connection is
 * active. Callbacks run in the NimBLE host task; shared state is copied
 * under a short critical section.
 */
#include "akn_ble_gatt_port.h"

#include <string.h>

#include "esp_bt.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* NimBLE's os_mbuf.h has an inline int->uint16_t narrowing that trips our
 * -Wconversion (an error under ESP-IDF's -Werror); see ble_transport.c. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_hs_id.h"
#include "host/ble_hs_mbuf.h"
#include "host/ble_uuid.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#pragma GCC diagnostic pop

#define BLE_GATT_SYNC_WAIT_MS 500u
#define BLE_GATT_SYNC_POLL_MS 10u

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static akn_gatt_model_t s_model;
static akn_gatt_port_state_t s_state;   /* under s_mux */
static akn_gatt_port_reason_t s_reason; /* under s_mux */
static uint16_t s_conn_handle;          /* under s_mux */
static bool s_cancel_req;               /* under s_mux: user cancel requested */
/* Connection-flood attempt seam (AKN-0024, ADR-0073). */
static bool s_ca_connecting;            /* under s_mux: ble_gap_connect in flight */
static bool s_ca_discard;               /* under s_mux: cancelled connect, discard event */
static bool s_ca_active;                /* under s_mux: attempt owns the connection slot */
static bool s_ca_link_up;               /* under s_mux: link came up, terminate pending */
static uint16_t s_ca_handle;            /* under s_mux */
static uint32_t s_ca_seq;               /* under s_mux */
static akn_gatt_conn_result_t s_ca_result; /* under s_mux */
static bool s_read_pending;             /* under s_mux */
static uint32_t s_read_seq;             /* under s_mux */
static bool s_read_ok;                  /* under s_mux */
static uint16_t s_read_handle;          /* under s_mux */
static uint8_t s_read_len;              /* under s_mux */
static uint8_t s_read_data[AKN_GATT_VALUE_MAX]; /* under s_mux */

static uint16_t s_disc_svc_idx; /* host task only */
static bool s_host_started;     /* this port called nimble_port_init/freertos_init */

static void host_task(void *param)
{
    (void)param;
    nimble_port_run();
}

static void on_sync(void)
{
    /* adv_start/connect check ble_hs_synced() themselves. */
}

static void on_reset(int reason)
{
    (void)reason;
    taskENTER_CRITICAL(&s_mux);
    s_conn_handle = 0u;
    s_read_pending = false;
    if (s_state == AKN_GATT_PORT_CONNECTING || s_state == AKN_GATT_PORT_DISCOVERING ||
        s_state == AKN_GATT_PORT_READY) {
        s_state = AKN_GATT_PORT_DISCONNECTED;
        s_reason = AKN_GATT_PORT_REASON_ERROR;
    }
    if (s_ca_active) {
        s_ca_connecting = false;
        s_ca_discard = false;
        s_ca_active = false;
        s_ca_link_up = false;
        s_ca_handle = 0u;
        s_ca_result = AKN_GATT_CONN_RESULT_FAILED;
        s_ca_seq++;
    } else if (s_ca_connecting) {
        s_ca_connecting = false;
        s_ca_discard = false;
    }
    taskEXIT_CRITICAL(&s_mux);
}

/* Ensure the NimBLE host is initialised and synced. Reuses the observer
 * transport's (or advertising port's) session when already enabled. */
static bool ensure_host(void)
{
    if (!s_host_started) {
        if (esp_bt_controller_get_status() != ESP_BT_CONTROLLER_STATUS_ENABLED) {
            if (nimble_port_init() != ESP_OK) {
                return false;
            }
            ble_hs_cfg.sync_cb = on_sync;
            ble_hs_cfg.reset_cb = on_reset;
            nimble_port_freertos_init(host_task);
            s_host_started = true;
        }
    }
    for (uint32_t waited = 0u; waited <= BLE_GATT_SYNC_WAIT_MS; waited += BLE_GATT_SYNC_POLL_MS) {
        if (ble_hs_synced() == 1) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(BLE_GATT_SYNC_POLL_MS));
    }
    return false;
}

/* Convert a NimBLE UUID into the core's canonical byte order. */
static void convert_uuid(const ble_uuid_any_t *src, akn_gatt_uuid_t *out)
{
    if (src->u.type == BLE_UUID_TYPE_16) {
        akn_gatt_uuid_from_u16(out, src->u16.value);
    } else if (src->u.type == BLE_UUID_TYPE_32) {
        akn_gatt_uuid_from_u32(out, src->u32.value);
    } else if (src->u.type == BLE_UUID_TYPE_128) {
        akn_gatt_uuid_from_le128(out, src->u128.value);
    }
}

static void fail_discovery(void)
{
    taskENTER_CRITICAL(&s_mux);
    if (s_state != AKN_GATT_PORT_DISCONNECTED) {
        s_state = AKN_GATT_PORT_DISCONNECTED;
        s_reason = AKN_GATT_PORT_REASON_ERROR;
    }
    taskEXIT_CRITICAL(&s_mux);
}

static void finish_discovery(void)
{
    taskENTER_CRITICAL(&s_mux);
    if (s_state != AKN_GATT_PORT_DISCONNECTED) {
        s_state = AKN_GATT_PORT_READY;
        s_reason = AKN_GATT_PORT_REASON_NONE;
    }
    taskEXIT_CRITICAL(&s_mux);
}

static int chr_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                  const struct ble_gatt_chr *chr, void *arg);
static void begin_char_discovery(uint16_t svc_idx);

static void next_service_or_finish(void)
{
    s_disc_svc_idx++;
    if (s_disc_svc_idx >= s_model.svc_count) {
        finish_discovery();
        return;
    }
    begin_char_discovery(s_disc_svc_idx);
}

static void begin_char_discovery(uint16_t svc_idx)
{
    s_disc_svc_idx = svc_idx;
    if (svc_idx >= s_model.svc_count) {
        finish_discovery();
        return;
    }
    const akn_gatt_service_t *svc = &s_model.svc[svc_idx];
    uint16_t conn;
    taskENTER_CRITICAL(&s_mux);
    conn = s_conn_handle;
    taskEXIT_CRITICAL(&s_mux);
    if (conn == 0u) {
        fail_discovery();
        return;
    }
    int rc = ble_gattc_disc_all_chrs(conn, svc->start_handle, svc->end_handle, chr_cb, NULL);
    if (rc != 0) {
        fail_discovery();
    }
}

static int svc_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                  const struct ble_gatt_svc *service, void *arg)
{
    (void)conn_handle;
    (void)arg;
    if (error != NULL && error->status != 0 && error->status != BLE_HS_EDONE) {
        fail_discovery();
        return 0;
    }
    if ((error != NULL && error->status == BLE_HS_EDONE) || service == NULL) {
        begin_char_discovery(0u);
        return 0;
    }
    akn_gatt_uuid_t uuid;
    convert_uuid(&service->uuid, &uuid);
    (void)akn_gatt_model_add_service(&s_model, &uuid, service->start_handle,
                                     service->end_handle);
    return 0;
}

static int chr_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                  const struct ble_gatt_chr *chr, void *arg)
{
    (void)conn_handle;
    (void)arg;
    if (error != NULL && error->status != 0 && error->status != BLE_HS_EDONE) {
        fail_discovery();
        return 0;
    }
    if (error != NULL && error->status == BLE_HS_EDONE) {
        next_service_or_finish();
        return 0;
    }
    if (chr != NULL) {
        akn_gatt_uuid_t uuid;
        convert_uuid(&chr->uuid, &uuid);
        (void)akn_gatt_model_add_char(&s_model, s_disc_svc_idx, &uuid, chr->def_handle,
                                      chr->val_handle, chr->properties);
        return 0;
    }
    next_service_or_finish();
    return 0;
}

static void finish_read(bool ok, uint16_t handle, const uint8_t *data, uint16_t len)
{
    if (len > AKN_GATT_VALUE_MAX) {
        len = AKN_GATT_VALUE_MAX;
    }
    taskENTER_CRITICAL(&s_mux);
    s_read_ok = ok;
    s_read_handle = handle;
    s_read_len = (uint8_t)(ok ? len : 0u);
    if (ok && len > 0u && data != NULL) {
        memcpy(s_read_data, data, len);
    } else {
        memset(s_read_data, 0, sizeof s_read_data);
    }
    s_read_pending = false;
    s_read_seq++;
    taskEXIT_CRITICAL(&s_mux);
}

static int read_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                   struct ble_gatt_attr *attr, void *arg)
{
    (void)conn_handle;
    (void)arg;
    uint16_t handle = (attr != NULL) ? attr->handle : 0u;
    if (error != NULL && error->status == 0 && attr != NULL && attr->om != NULL) {
        uint8_t buf[AKN_GATT_VALUE_MAX];
        uint16_t out_len = 0u;
        int rc = ble_hs_mbuf_to_flat(attr->om, buf, (uint16_t)sizeof buf, &out_len);
        if (rc == 0) {
            finish_read(true, handle, buf, out_len);
            return 0;
        }
    }
    finish_read(false, handle, NULL, 0u);
    return 0;
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    if (event->type == BLE_GAP_EVENT_CONNECT) {
        uint16_t h = event->connect.conn_handle;
        bool ca_attempt;
        taskENTER_CRITICAL(&s_mux);
        ca_attempt = s_ca_connecting;
        taskEXIT_CRITICAL(&s_mux);
        if (ca_attempt) {
            bool ok = (event->connect.status == 0);
            taskENTER_CRITICAL(&s_mux);
            bool discard = s_ca_discard;
            s_ca_discard = false;
            s_ca_connecting = false;
            s_ca_active = false;
            if (discard) {
                s_ca_link_up = false;
                s_ca_handle = 0u;
                taskEXIT_CRITICAL(&s_mux);
                if (ok) {
                    (void)ble_gap_terminate(h, BLE_ERR_REM_USER_CONN_TERM);
                }
                return 0;
            }
            if (ok) {
                s_ca_result = AKN_GATT_CONN_RESULT_CONNECTED;
                s_ca_link_up = true;
                s_ca_handle = h;
            } else {
                s_ca_result = (event->connect.status == BLE_HS_ETIMEOUT)
                                  ? AKN_GATT_CONN_RESULT_TIMEOUT
                                  : AKN_GATT_CONN_RESULT_FAILED;
                s_ca_link_up = false;
                s_ca_handle = 0u;
            }
            s_ca_seq++;
            taskEXIT_CRITICAL(&s_mux);
            if (ok) {
                /* Flood semantics: a link is established, then dropped at once. */
                (void)ble_gap_terminate(h, BLE_ERR_REM_USER_CONN_TERM);
            }
            return 0;
        }
        if (event->connect.status == 0) {
            bool connect_expected;
            taskENTER_CRITICAL(&s_mux);
            connect_expected = (s_state == AKN_GATT_PORT_CONNECTING);
            if (connect_expected) {
                s_conn_handle = h;
                s_state = AKN_GATT_PORT_DISCOVERING;
                s_reason = AKN_GATT_PORT_REASON_NONE;
            }
            taskEXIT_CRITICAL(&s_mux);
            if (!connect_expected) {
                /* Cancelled or reset while the link was completing. */
                (void)ble_gap_terminate(h, BLE_ERR_REM_USER_CONN_TERM);
                return 0;
            }
            int rc = ble_gattc_disc_all_svcs(h, svc_cb, NULL);
            if (rc != 0) {
                fail_discovery();
            }
        } else {
            taskENTER_CRITICAL(&s_mux);
            if (s_state != AKN_GATT_PORT_DISCONNECTED) {
                s_state = AKN_GATT_PORT_DISCONNECTED;
                s_reason = s_cancel_req ? AKN_GATT_PORT_REASON_USER
                                        : AKN_GATT_PORT_REASON_ERROR;
            }
            s_conn_handle = 0u;
            s_read_pending = false;
            taskEXIT_CRITICAL(&s_mux);
        }
        return 0;
    }
    if (event->type == BLE_GAP_EVENT_DISCONNECT) {
        bool ca_link;
        taskENTER_CRITICAL(&s_mux);
        ca_link = (s_ca_handle != 0u &&
                   event->disconnect.conn.conn_handle == s_ca_handle);
        if (ca_link) {
            s_ca_handle = 0u;
            s_ca_link_up = false;
        }
        taskEXIT_CRITICAL(&s_mux);
        if (ca_link) {
            return 0; /* our immediate flood disconnect; not a GATT flow change */
        }
        taskENTER_CRITICAL(&s_mux);
        s_conn_handle = 0u;
        s_read_pending = false;
        if (s_state != AKN_GATT_PORT_DISCONNECTED) {
            s_state = AKN_GATT_PORT_DISCONNECTED;
            s_reason = s_cancel_req ? AKN_GATT_PORT_REASON_USER
                                    : AKN_GATT_PORT_REASON_REMOTE;
        }
        s_cancel_req = false;
        taskEXIT_CRITICAL(&s_mux);
        return 0;
    }
    return 0;
}

akn_err_t akn_ble_gatt_port_connect(const uint8_t addr[6], uint8_t addr_type)
{
    if (addr == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!ensure_host()) {
        return AKN_ERR_STATE;
    }
    taskENTER_CRITICAL(&s_mux);
    bool active = (s_state == AKN_GATT_PORT_CONNECTING ||
                   s_state == AKN_GATT_PORT_DISCOVERING || s_state == AKN_GATT_PORT_READY ||
                   s_ca_active);
    if (active) {
        taskEXIT_CRITICAL(&s_mux);
        return AKN_ERR_BUSY;
    }
    akn_gatt_model_init(&s_model);
    s_disc_svc_idx = 0u;
    s_conn_handle = 0u;
    s_cancel_req = false;
    s_read_pending = false;
    s_read_seq = 0u;
    s_read_ok = false;
    s_read_handle = 0u;
    s_read_len = 0u;
    memset(s_read_data, 0, sizeof s_read_data);
    s_state = AKN_GATT_PORT_CONNECTING;
    s_reason = AKN_GATT_PORT_REASON_NONE;
    taskEXIT_CRITICAL(&s_mux);

    uint8_t own_addr_type = 0u;
    int rc = ble_hs_id_infer_auto(0, &own_addr_type);
    if (rc != 0) {
        taskENTER_CRITICAL(&s_mux);
        s_state = AKN_GATT_PORT_IDLE;
        s_reason = AKN_GATT_PORT_REASON_NONE;
        taskEXIT_CRITICAL(&s_mux);
        return AKN_ERR_IO;
    }

    ble_addr_t peer;
    memset(&peer, 0, sizeof peer);
    peer.type = addr_type;
    memcpy(peer.val, addr, 6);

    struct ble_gap_conn_params params;
    memset(&params, 0, sizeof params);
    params.scan_itvl = 0x0010;
    params.scan_window = 0x0010;
    params.itvl_min = BLE_GAP_INITIAL_CONN_ITVL_MIN;
    params.itvl_max = BLE_GAP_INITIAL_CONN_ITVL_MAX;
    params.latency = 0;
    params.supervision_timeout = 0x0100;
    params.min_ce_len = 0x0010;
    params.max_ce_len = 0x0300;

    rc = ble_gap_connect(own_addr_type, &peer, (int32_t)AKN_GATT_CONNECT_TIMEOUT_MS, &params,
                         gap_event, NULL);
    if (rc != 0) {
        taskENTER_CRITICAL(&s_mux);
        s_state = AKN_GATT_PORT_IDLE;
        s_reason = AKN_GATT_PORT_REASON_NONE;
        s_conn_handle = 0u;
        taskEXIT_CRITICAL(&s_mux);
        if (rc == BLE_HS_EALREADY || rc == BLE_HS_EBUSY) {
            return AKN_ERR_BUSY;
        }
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

void akn_ble_gatt_port_cancel(void)
{
    akn_gatt_port_state_t st;
    uint16_t handle;
    taskENTER_CRITICAL(&s_mux);
    st = s_state;
    handle = s_conn_handle;
    bool active = (st == AKN_GATT_PORT_CONNECTING || st == AKN_GATT_PORT_DISCOVERING ||
                   st == AKN_GATT_PORT_READY);
    if (active) {
        s_state = AKN_GATT_PORT_DISCONNECTED;
        s_reason = AKN_GATT_PORT_REASON_USER;
        s_conn_handle = 0u;
        s_read_pending = false;
        s_cancel_req = true;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (!active) {
        return;
    }
    if (st == AKN_GATT_PORT_CONNECTING) {
        (void)ble_gap_conn_cancel();
    }
    if (handle != 0u) {
        (void)ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
    }
}

akn_err_t akn_ble_gatt_port_read(uint16_t value_handle)
{
    if (value_handle == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    taskENTER_CRITICAL(&s_mux);
    uint16_t conn = s_conn_handle;
    bool ok = (s_state == AKN_GATT_PORT_READY && conn != 0u && !s_read_pending);
    if (ok) {
        s_read_pending = true;
        s_read_handle = value_handle;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (!ok) {
        return AKN_ERR_STATE;
    }
    int rc = ble_gattc_read(conn, value_handle, read_cb, NULL);
    if (rc != 0) {
        taskENTER_CRITICAL(&s_mux);
        s_read_pending = false;
        taskEXIT_CRITICAL(&s_mux);
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

void akn_ble_gatt_port_status_copy(akn_gatt_port_status_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    taskENTER_CRITICAL(&s_mux);
    out->state = s_state;
    out->reason = s_reason;
    out->read_pending = s_read_pending;
    out->read_seq = s_read_seq;
    out->read_ok = s_read_ok;
    out->read_handle = s_read_handle;
    out->read_len = s_read_len;
    memcpy(out->read_data, s_read_data, sizeof out->read_data);
    taskEXIT_CRITICAL(&s_mux);
}

bool akn_ble_gatt_port_model_copy(akn_gatt_model_t *out)
{
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    taskENTER_CRITICAL(&s_mux);
    bool ready = (s_state == AKN_GATT_PORT_READY);
    if (ready) {
        *out = s_model;
    }
    taskEXIT_CRITICAL(&s_mux);
    return ready;
}

akn_err_t akn_ble_gatt_port_conn_attempt(const uint8_t addr[6], uint8_t addr_type,
                                         uint32_t timeout_ms)
{
    if (addr == NULL || timeout_ms < AKN_GATT_CONN_ATTEMPT_MIN_TIMEOUT_MS ||
        timeout_ms > AKN_GATT_CONN_ATTEMPT_MAX_TIMEOUT_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!ensure_host()) {
        return AKN_ERR_STATE;
    }
    taskENTER_CRITICAL(&s_mux);
    bool active = (s_state == AKN_GATT_PORT_CONNECTING ||
                   s_state == AKN_GATT_PORT_DISCOVERING || s_state == AKN_GATT_PORT_READY ||
                   s_ca_active);
    if (active) {
        taskEXIT_CRITICAL(&s_mux);
        return AKN_ERR_BUSY;
    }
    s_ca_connecting = true;
    s_ca_discard = false;
    s_ca_active = true;
    s_ca_link_up = false;
    s_ca_handle = 0u;
    s_ca_result = AKN_GATT_CONN_RESULT_NONE;
    taskEXIT_CRITICAL(&s_mux);

    uint8_t own_addr_type = 0u;
    int rc = ble_hs_id_infer_auto(0, &own_addr_type);
    if (rc != 0) {
        taskENTER_CRITICAL(&s_mux);
        s_ca_connecting = false;
        s_ca_active = false;
        taskEXIT_CRITICAL(&s_mux);
        return AKN_ERR_IO;
    }

    ble_addr_t peer;
    memset(&peer, 0, sizeof peer);
    peer.type = addr_type;
    memcpy(peer.val, addr, 6);

    struct ble_gap_conn_params params;
    memset(&params, 0, sizeof params);
    params.scan_itvl = 0x0010;
    params.scan_window = 0x0010;
    params.itvl_min = BLE_GAP_INITIAL_CONN_ITVL_MIN;
    params.itvl_max = BLE_GAP_INITIAL_CONN_ITVL_MAX;
    params.latency = 0;
    params.supervision_timeout = 0x0100;
    params.min_ce_len = 0x0010;
    params.max_ce_len = 0x0300;

    rc = ble_gap_connect(own_addr_type, &peer, (int32_t)timeout_ms, &params, gap_event, NULL);
    if (rc != 0) {
        taskENTER_CRITICAL(&s_mux);
        s_ca_connecting = false;
        s_ca_active = false;
        s_ca_link_up = false;
        s_ca_handle = 0u;
        taskEXIT_CRITICAL(&s_mux);
        if (rc == BLE_HS_EALREADY || rc == BLE_HS_EBUSY) {
            return AKN_ERR_BUSY;
        }
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

void akn_ble_gatt_port_conn_cancel(void)
{
    bool was_connecting;
    bool was_link;
    uint16_t handle;
    taskENTER_CRITICAL(&s_mux);
    was_connecting = s_ca_connecting;
    was_link = s_ca_link_up;
    handle = s_ca_handle;
    bool any = s_ca_connecting || s_ca_active || s_ca_link_up;
    if (s_ca_connecting || s_ca_active || s_ca_link_up) {
        if (s_ca_connecting) {
            s_ca_discard = true; /* route the cancelled connect event to ignore */
        } else {
            s_ca_connecting = false;
        }
        s_ca_active = false;
        s_ca_link_up = false;
        s_ca_handle = 0u;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (!any) {
        return;
    }
    if (was_connecting) {
        (void)ble_gap_conn_cancel();
    }
    if (was_link && handle != 0u) {
        (void)ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
    }
}

void akn_ble_gatt_port_conn_status_copy(akn_gatt_conn_status_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    taskENTER_CRITICAL(&s_mux);
    out->active = s_ca_active;
    out->result_seq = s_ca_seq;
    out->result = s_ca_result;
    taskEXIT_CRITICAL(&s_mux);
}
