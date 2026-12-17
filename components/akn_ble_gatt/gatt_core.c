/*
 * gatt_core.c — pure BLE GATT explorer core (AKN-0012, ADR-0062): UUID and
 * property formatting, the bounded service/characteristic model, list/value
 * lines and the IDLE->CONNECTING->DISCOVERING->READY->DISCONNECTED state
 * machine. No ESP-IDF headers, no radio calls, deterministic.
 */
#include "akn_ble_gatt.h"

#include <stdio.h>
#include <string.h>

/* ---- UUIDs ------------------------------------------------------------------------------- */

void akn_gatt_uuid_from_u16(akn_gatt_uuid_t *u, uint16_t value)
{
    if (u == NULL) {
        return;
    }
    memset(u, 0, sizeof(*u));
    u->len = 2u;
    u->bytes[0] = (uint8_t)((value >> 8) & 0xFFu);
    u->bytes[1] = (uint8_t)(value & 0xFFu);
}

void akn_gatt_uuid_from_u32(akn_gatt_uuid_t *u, uint32_t value)
{
    if (u == NULL) {
        return;
    }
    memset(u, 0, sizeof(*u));
    u->len = 4u;
    u->bytes[0] = (uint8_t)((value >> 24) & 0xFFu);
    u->bytes[1] = (uint8_t)((value >> 16) & 0xFFu);
    u->bytes[2] = (uint8_t)((value >> 8) & 0xFFu);
    u->bytes[3] = (uint8_t)(value & 0xFFu);
}

void akn_gatt_uuid_from_le128(akn_gatt_uuid_t *u, const uint8_t le[16])
{
    if (u == NULL || le == NULL) {
        return;
    }
    memset(u, 0, sizeof(*u));
    u->len = 16u;
    for (size_t i = 0u; i < 16u; i++) {
        u->bytes[i] = le[15u - i];
    }
}

bool akn_gatt_uuid_eq(const akn_gatt_uuid_t *a, const akn_gatt_uuid_t *b)
{
    if (a == NULL || b == NULL || a->len != b->len) {
        return false;
    }
    if (a->len != 2u && a->len != 4u && a->len != 16u) {
        return false;
    }
    return memcmp(a->bytes, b->bytes, a->len) == 0;
}

akn_err_t akn_gatt_uuid_str(const akn_gatt_uuid_t *u, char *out, size_t n)
{
    if (u == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    int wrote;
    if (u->len == 2u) {
        wrote = snprintf(out, n, "0x%02x%02x", (unsigned)u->bytes[0], (unsigned)u->bytes[1]);
    } else if (u->len == 4u) {
        wrote = snprintf(out, n, "0x%02x%02x%02x%02x", (unsigned)u->bytes[0],
                         (unsigned)u->bytes[1], (unsigned)u->bytes[2], (unsigned)u->bytes[3]);
    } else if (u->len == 16u) {
        wrote = snprintf(out, n,
                         "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-"
                         "%02x%02x%02x%02x%02x%02x",
                         (unsigned)u->bytes[0], (unsigned)u->bytes[1], (unsigned)u->bytes[2],
                         (unsigned)u->bytes[3], (unsigned)u->bytes[4], (unsigned)u->bytes[5],
                         (unsigned)u->bytes[6], (unsigned)u->bytes[7], (unsigned)u->bytes[8],
                         (unsigned)u->bytes[9], (unsigned)u->bytes[10], (unsigned)u->bytes[11],
                         (unsigned)u->bytes[12], (unsigned)u->bytes[13], (unsigned)u->bytes[14],
                         (unsigned)u->bytes[15]);
    } else {
        return AKN_ERR_INVALID_ARG;
    }
    if (wrote < 0 || (size_t)wrote + 1u > n) {
        out[0] = '\0';
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

/* ---- Properties -------------------------------------------------------------------------- */

static const char *const k_props[8] = {
    "BROADCAST", "READ", "WRITE_NO_RSP", "WRITE",
    "NOTIFY",    "INDICATE", "SIGNED_WRITE", "EXTENDED",
};

akn_err_t akn_gatt_props_str(uint8_t props, char *out, size_t n)
{
    if (out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    if (props == 0u) {
        if (n < 2u) {
            return AKN_ERR_INVALID_ARG;
        }
        out[0] = '-';
        out[1] = '\0';
        return AKN_OK;
    }
    size_t o = 0u;
    for (size_t i = 0u; i < 8u; i++) {
        if ((props & (uint8_t)(1u << i)) == 0u) {
            continue;
        }
        const char *token = k_props[i];
        size_t len = strlen(token);
        size_t need = o + (o > 0u ? 1u : 0u) + len;
        if (need + 1u > n) {
            out[0] = '\0';
            return AKN_ERR_INVALID_ARG;
        }
        if (o > 0u) {
            out[o++] = ' ';
        }
        memcpy(out + o, token, len);
        o += len;
    }
    out[o] = '\0';
    return AKN_OK;
}

bool akn_gatt_props_has_read(uint8_t props)
{
    return (props & AKN_GATT_PROP_READ) != 0u;
}

/* ---- Model ------------------------------------------------------------------------------- */

void akn_gatt_model_init(akn_gatt_model_t *m)
{
    if (m != NULL) {
        memset(m, 0, sizeof(*m));
    }
}

static bool uuid_len_valid(const akn_gatt_uuid_t *u)
{
    return u != NULL && (u->len == 2u || u->len == 4u || u->len == 16u);
}

akn_err_t akn_gatt_model_add_service(akn_gatt_model_t *m, const akn_gatt_uuid_t *uuid,
                                     uint16_t start_handle, uint16_t end_handle)
{
    if (m == NULL || !uuid_len_valid(uuid)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (start_handle == 0u || end_handle < start_handle) {
        return AKN_ERR_INVALID_ARG;
    }
    if (m->svc_count >= AKN_GATT_MAX_SERVICES) {
        return AKN_ERR_NO_MEM;
    }
    akn_gatt_service_t *s = &m->svc[m->svc_count];
    memset(s, 0, sizeof(*s));
    s->uuid = *uuid;
    s->start_handle = start_handle;
    s->end_handle = end_handle;
    s->chr_first = m->chr_count;
    s->chr_count = 0u;
    m->svc_count++;
    return AKN_OK;
}

akn_err_t akn_gatt_model_add_char(akn_gatt_model_t *m, uint16_t service_index,
                                  const akn_gatt_uuid_t *uuid, uint16_t def_handle,
                                  uint16_t val_handle, uint8_t properties)
{
    if (m == NULL || !uuid_len_valid(uuid)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (def_handle == 0u || val_handle == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (m->svc_count == 0u || service_index + 1u != m->svc_count) {
        return AKN_ERR_INVALID_ARG;
    }
    if (m->chr_count >= AKN_GATT_MAX_CHARS) {
        return AKN_ERR_NO_MEM;
    }
    akn_gatt_chr_t *c = &m->chr[m->chr_count];
    memset(c, 0, sizeof(*c));
    c->uuid = *uuid;
    c->def_handle = def_handle;
    c->val_handle = val_handle;
    c->properties = properties;
    m->chr_count++;
    m->svc[service_index].chr_count++;
    return AKN_OK;
}

const akn_gatt_service_t *akn_gatt_model_service(const akn_gatt_model_t *m, uint16_t index)
{
    if (m == NULL || index >= m->svc_count || index >= AKN_GATT_MAX_SERVICES) {
        return NULL;
    }
    return &m->svc[index];
}

const akn_gatt_chr_t *akn_gatt_model_chr(const akn_gatt_model_t *m, uint16_t index)
{
    if (m == NULL || index >= m->chr_count || index >= AKN_GATT_MAX_CHARS) {
        return NULL;
    }
    return &m->chr[index];
}

/* ---- Lines and values -------------------------------------------------------------------- */

akn_err_t akn_gatt_service_line(const akn_gatt_service_t *svc, uint16_t index, char *out,
                                size_t n)
{
    if (svc == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    char uuid[AKN_GATT_UUID_STR];
    AKN_CHECK_RET(akn_gatt_uuid_str(&svc->uuid, uuid, sizeof uuid));
    int wrote = snprintf(out, n, "S%u %s h=%04x-%04x n=%u", (unsigned)index, uuid,
                         (unsigned)svc->start_handle, (unsigned)svc->end_handle,
                         (unsigned)svc->chr_count);
    if (wrote < 0 || (size_t)wrote + 1u > n) {
        out[0] = '\0';
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

akn_err_t akn_gatt_char_line(const akn_gatt_chr_t *chr, char *out, size_t n)
{
    if (chr == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    char uuid[AKN_GATT_UUID_STR];
    char props[AKN_GATT_PROPS_STR];
    AKN_CHECK_RET(akn_gatt_uuid_str(&chr->uuid, uuid, sizeof uuid));
    AKN_CHECK_RET(akn_gatt_props_str(chr->properties, props, sizeof props));
    int wrote = snprintf(out, n, "%s h=%04x %s", uuid, (unsigned)chr->val_handle, props);
    if (wrote < 0 || (size_t)wrote + 1u > n) {
        out[0] = '\0';
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

akn_err_t akn_gatt_format_value(const uint8_t *data, size_t len, char *out, size_t n)
{
    static const char k_hex[] = "0123456789abcdef";
    if (out == NULL || n == 0u || (data == NULL && len > 0u) || len > AKN_GATT_VALUE_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    if (len == 0u) {
        if (n < 2u) {
            return AKN_ERR_INVALID_ARG;
        }
        out[0] = '-';
        out[1] = '\0';
        return AKN_OK;
    }
    if (len * 2u + 1u > n) {
        return AKN_ERR_INVALID_ARG;
    }
    for (size_t i = 0u; i < len; i++) {
        out[i * 2u] = k_hex[(data[i] >> 4) & 0x0Fu];
        out[i * 2u + 1u] = k_hex[data[i] & 0x0Fu];
    }
    out[len * 2u] = '\0';
    return AKN_OK;
}

/* ---- Connection state machine ------------------------------------------------------------ */

void akn_gatt_ctrl_init(akn_gatt_ctrl_t *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
        c->state = AKN_GATT_STATE_IDLE;
        c->reason = AKN_GATT_DISC_NONE;
    }
}

akn_err_t akn_gatt_ctrl_connect(akn_gatt_ctrl_t *c, uint32_t now_ms)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != AKN_GATT_STATE_IDLE && c->state != AKN_GATT_STATE_DISCONNECTED) {
        return AKN_ERR_STATE;
    }
    c->state = AKN_GATT_STATE_CONNECTING;
    c->reason = AKN_GATT_DISC_NONE;
    c->started_ms = now_ms;
    c->deadline_ms = now_ms + AKN_GATT_CONNECT_TIMEOUT_MS;
    return AKN_OK;
}

akn_err_t akn_gatt_ctrl_connected(akn_gatt_ctrl_t *c, uint32_t now_ms)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != AKN_GATT_STATE_CONNECTING) {
        return AKN_ERR_STATE;
    }
    c->state = AKN_GATT_STATE_DISCOVERING;
    c->started_ms = now_ms;
    c->deadline_ms = now_ms + AKN_GATT_DISCOVERY_TIMEOUT_MS;
    return AKN_OK;
}

akn_err_t akn_gatt_ctrl_discovered(akn_gatt_ctrl_t *c)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != AKN_GATT_STATE_DISCOVERING) {
        return AKN_ERR_STATE;
    }
    c->state = AKN_GATT_STATE_READY;
    return AKN_OK;
}

bool akn_gatt_ctrl_tick(akn_gatt_ctrl_t *c, uint32_t now_ms)
{
    if (c == NULL) {
        return false;
    }
    if (c->state != AKN_GATT_STATE_CONNECTING && c->state != AKN_GATT_STATE_DISCOVERING) {
        return false;
    }
    if ((int32_t)(now_ms - c->deadline_ms) < 0) {
        return false;
    }
    c->state = AKN_GATT_STATE_DISCONNECTED;
    c->reason = AKN_GATT_DISC_TIMEOUT;
    return true;
}

bool akn_gatt_ctrl_cancel(akn_gatt_ctrl_t *c)
{
    if (c == NULL) {
        return false;
    }
    if (c->state != AKN_GATT_STATE_CONNECTING && c->state != AKN_GATT_STATE_DISCOVERING &&
        c->state != AKN_GATT_STATE_READY) {
        return false;
    }
    c->state = AKN_GATT_STATE_DISCONNECTED;
    c->reason = AKN_GATT_DISC_USER;
    return true;
}

bool akn_gatt_ctrl_disconnected(akn_gatt_ctrl_t *c, akn_gatt_disconnect_reason_t reason)
{
    if (c == NULL) {
        return false;
    }
    if (c->state != AKN_GATT_STATE_CONNECTING && c->state != AKN_GATT_STATE_DISCOVERING &&
        c->state != AKN_GATT_STATE_READY) {
        return false;
    }
    c->state = AKN_GATT_STATE_DISCONNECTED;
    c->reason = reason == AKN_GATT_DISC_NONE ? AKN_GATT_DISC_ERROR : reason;
    return true;
}

const char *akn_gatt_state_str(akn_gatt_state_t state)
{
    switch (state) {
        case AKN_GATT_STATE_IDLE:
            return "idle";
        case AKN_GATT_STATE_CONNECTING:
            return "connecting";
        case AKN_GATT_STATE_DISCOVERING:
            return "discovering";
        case AKN_GATT_STATE_READY:
            return "ready";
        case AKN_GATT_STATE_DISCONNECTED:
            return "disconnected";
    }
    return "unknown";
}

const char *akn_gatt_disconnect_reason_str(akn_gatt_disconnect_reason_t reason)
{
    switch (reason) {
        case AKN_GATT_DISC_NONE:
            return "none";
        case AKN_GATT_DISC_USER:
            return "user";
        case AKN_GATT_DISC_TIMEOUT:
            return "timeout";
        case AKN_GATT_DISC_REMOTE:
            return "remote";
        case AKN_GATT_DISC_ERROR:
            return "error";
    }
    return "unknown";
}
