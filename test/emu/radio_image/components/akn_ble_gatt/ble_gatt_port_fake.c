/*
 * ble_gatt_port_fake.c — test substitute for the NimBLE GATT client port in
 * components/akn_ble_gatt (AKN-0012, ADR-0062). The same connect / cancel /
 * read / status / model API without a BT controller, so the radio test image
 * links the GATT port with a fake seam and a scenario can drive a full
 * connect -> services -> characteristics -> read -> disconnect flow.
 *
 * Progress is deterministic in polls of the port status (the app polls once
 * per 20 ms tick): CONNECTING -> DISCOVERING -> READY with a canned two-service
 * model. Reads return three bytes (0x41 0x4B 0x4E). Integration evidence only:
 * it does not model RF, NimBLE, timing or a real peer.
 */
#include "akn_ble_gatt_port.h"

#include <stdio.h>
#include <string.h>

static akn_gatt_model_t s_model;
static akn_gatt_port_state_t s_state;
static akn_gatt_port_reason_t s_reason;
static unsigned s_polls;
static bool s_connected;

static bool s_read_pending;
static uint32_t s_read_seq;
static bool s_read_ok;
static uint16_t s_read_handle;
static uint8_t s_read_len;
static uint8_t s_read_data[AKN_GATT_VALUE_MAX];

/* Connection-flood attempt seam (AKN-0024, ADR-0073). */
static bool s_ca_active;
static unsigned s_ca_polls;
static uint32_t s_ca_seq;
static akn_gatt_conn_result_t s_ca_result;

static void build_model(void)
{
    akn_gatt_model_init(&s_model);
    akn_gatt_uuid_t u;

    akn_gatt_uuid_from_u16(&u, 0x1800u);
    (void)akn_gatt_model_add_service(&s_model, &u, 0x0001u, 0x0009u);
    akn_gatt_uuid_from_u16(&u, 0x2A00u);
    (void)akn_gatt_model_add_char(&s_model, 0u, &u, 0x0003u, 0x0004u, AKN_GATT_PROP_READ);
    akn_gatt_uuid_from_u16(&u, 0x2A01u);
    (void)akn_gatt_model_add_char(&s_model, 0u, &u, 0x0005u, 0x0006u, AKN_GATT_PROP_READ);

    akn_gatt_uuid_from_u16(&u, 0x180Fu);
    (void)akn_gatt_model_add_service(&s_model, &u, 0x000Au, 0x000Fu);
    akn_gatt_uuid_from_u16(&u, 0x2A19u);
    (void)akn_gatt_model_add_char(&s_model, 1u, &u, 0x000Bu, 0x000Cu,
                                  AKN_GATT_PROP_READ | AKN_GATT_PROP_NOTIFY);
}

akn_err_t akn_ble_gatt_port_connect(const uint8_t addr[6], uint8_t addr_type)
{
    if (addr == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state == AKN_GATT_PORT_CONNECTING || s_state == AKN_GATT_PORT_DISCOVERING ||
        s_state == AKN_GATT_PORT_READY) {
        return AKN_ERR_BUSY;
    }
    s_state = AKN_GATT_PORT_CONNECTING;
    s_reason = AKN_GATT_PORT_REASON_NONE;
    s_polls = 0u;
    s_read_pending = false;
    s_read_seq = 0u;
    s_read_ok = false;
    s_read_len = 0u;
    memset(s_read_data, 0, sizeof s_read_data);
    printf("emu-ble-gatt: connect type=%u\n", (unsigned)addr_type);
    return AKN_OK;
}

void akn_ble_gatt_port_cancel(void)
{
    if (s_state == AKN_GATT_PORT_CONNECTING || s_state == AKN_GATT_PORT_DISCOVERING ||
        s_state == AKN_GATT_PORT_READY) {
        s_state = AKN_GATT_PORT_DISCONNECTED;
        s_reason = AKN_GATT_PORT_REASON_USER;
        s_read_pending = false;
        printf("emu-ble-gatt: disconnect reason=user\n");
    }
}

akn_err_t akn_ble_gatt_port_read(uint16_t value_handle)
{
    if (value_handle == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state != AKN_GATT_PORT_READY || s_read_pending) {
        return AKN_ERR_STATE;
    }
    s_read_pending = true;
    s_read_handle = value_handle;
    s_read_ok = true;
    s_read_len = 3u;
    s_read_data[0] = 0x41u;
    s_read_data[1] = 0x4Bu;
    s_read_data[2] = 0x4Eu;
    s_read_pending = false;
    s_read_seq++;
    printf("emu-ble-gatt: read handle=%u len=%u\n", (unsigned)value_handle,
           (unsigned)s_read_len);
    return AKN_OK;
}

void akn_ble_gatt_port_status_copy(akn_gatt_port_status_t *out)
{
    if (out == NULL) {
        return;
    }
    if (s_state == AKN_GATT_PORT_CONNECTING) {
        s_polls++;
        if (s_polls >= 2u) {
            s_state = AKN_GATT_PORT_DISCOVERING;
            printf("emu-ble-gatt: link up\n");
        }
    } else if (s_state == AKN_GATT_PORT_DISCOVERING) {
        s_polls++;
        if (s_polls >= 4u) {
            build_model();
            s_state = AKN_GATT_PORT_READY;
            s_reason = AKN_GATT_PORT_REASON_NONE;
            printf("emu-ble-gatt: ready services=%u chrs=%u\n",
                   (unsigned)s_model.svc_count, (unsigned)s_model.chr_count);
        }
    }
    memset(out, 0, sizeof(*out));
    out->state = s_state;
    out->reason = s_reason;
    out->read_pending = s_read_pending;
    out->read_seq = s_read_seq;
    out->read_ok = s_read_ok;
    out->read_handle = s_read_handle;
    out->read_len = s_read_len;
    memcpy(out->read_data, s_read_data, sizeof out->read_data);
    (void)s_connected;
}

bool akn_ble_gatt_port_model_copy(akn_gatt_model_t *out)
{
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (s_state != AKN_GATT_PORT_READY) {
        return false;
    }
    *out = s_model;
    return true;
}

akn_err_t akn_ble_gatt_port_conn_attempt(const uint8_t addr[6], uint8_t addr_type,
                                         uint32_t timeout_ms)
{
    if (addr == NULL || timeout_ms < AKN_GATT_CONN_ATTEMPT_MIN_TIMEOUT_MS ||
        timeout_ms > AKN_GATT_CONN_ATTEMPT_MAX_TIMEOUT_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_ca_active) {
        return AKN_ERR_BUSY;
    }
    s_ca_active = true;
    s_ca_polls = 0u;
    s_ca_result = AKN_GATT_CONN_RESULT_NONE;
    printf("emu-ble-gatt: conn attempt type=%u timeout=%lu\n", (unsigned)addr_type,
           (unsigned long)timeout_ms);
    return AKN_OK;
}

void akn_ble_gatt_port_conn_cancel(void)
{
    if (s_ca_active) {
        s_ca_active = false;
        s_ca_result = AKN_GATT_CONN_RESULT_NONE;
        printf("emu-ble-gatt: conn cancel\n");
    }
}

void akn_ble_gatt_port_conn_status_copy(akn_gatt_conn_status_t *out)
{
    if (out == NULL) {
        return;
    }
    if (s_ca_active) {
        s_ca_polls++;
        if (s_ca_polls >= 1u) {
            s_ca_active = false;
            s_ca_result = AKN_GATT_CONN_RESULT_CONNECTED;
            s_ca_seq++;
            printf("emu-ble-gatt: conn result connected\n");
        }
    }
    memset(out, 0, sizeof(*out));
    out->active = s_ca_active;
    out->result_seq = s_ca_seq;
    out->result = s_ca_result;
}
