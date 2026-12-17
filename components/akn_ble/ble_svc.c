/*
 * ble_svc.c — the pure BLE analysis step (AKN-1006, ADR-0027/0029). Fold one
 * advertising report into a bounded device list, reading the local name from
 * the AD payload with the AKN-1002 walker. Pure; only public advertised
 * fields are kept (SECURITY_SCOPE §2).
 */
#include "ble_svc.h"

#include <stdio.h>
#include <string.h>

#include "ble_adv.h"

void ble_svc_init(ble_svc_t *s)
{
    if (s != NULL) {
        memset(s, 0, sizeof(*s));
    }
}

/* Find the device with this address, or NULL. */
static ble_device_t *find_device(ble_svc_t *s, const uint8_t addr[6])
{
    for (uint16_t i = 0; i < s->count; i++) {
        if (memcmp(s->dev[i].addr, addr, 6) == 0) {
            return &s->dev[i];
        }
    }
    return NULL;
}

/* Copy the local name (complete preferred, else shortened) from the AD payload. */
static void read_name(ble_device_t *d, const uint8_t *ad, size_t ad_len)
{
    const uint8_t *val = NULL;
    uint8_t val_len = 0u;
    if (!ble_adv_find_ad(ad, ad_len, BLE_AD_NAME_COMPLETE, &val, &val_len)) {
        if (!ble_adv_find_ad(ad, ad_len, BLE_AD_NAME_SHORT, &val, &val_len)) {
            return;
        }
    }
    if (val_len > BLE_SVC_NAME_MAX) {
        val_len = BLE_SVC_NAME_MAX;
    }
    memcpy(d->name, val, val_len);
    d->name_len = val_len;
}

akn_err_t ble_svc_on_report_at(ble_svc_t *s, const uint8_t addr[6], uint8_t addr_type,
                                int8_t rssi, const uint8_t *ad, size_t ad_len, uint32_t now_ms)
{
    if (s == NULL || addr == NULL || (ad == NULL && ad_len != 0u)) {
        return AKN_ERR_INVALID_ARG;
    }
    s->reports++;

    ble_device_t *d = find_device(s, addr);
    if (d == NULL) {
        if (s->count >= BLE_SVC_MAX_DEVICES) {
            return AKN_OK; /* table full: counted the report, drop the new address */
        }
        d = &s->dev[s->count];
        memset(d, 0, sizeof(*d));
        memcpy(d->addr, addr, 6);
        d->addr_type = addr_type;
        s->count++;
    }
    d->rssi_last = rssi;
    d->last_seen_ms = now_ms;
    d->seen_count++;
    if (ad_len > 0u) {
        size_t keep = ad_len > BLE_SVC_AD_MAX ? BLE_SVC_AD_MAX : ad_len;
        memcpy(d->ad, ad, keep);
        d->ad_len = (uint8_t)keep;
    }
    if (d->name_len == 0u && ad_len > 0u) {
        read_name(d, ad, ad_len);
    }
    return AKN_OK;
}

akn_err_t ble_svc_on_report(ble_svc_t *s, const uint8_t addr[6], uint8_t addr_type, int8_t rssi,
                              const uint8_t *ad, size_t ad_len)
{
    return ble_svc_on_report_at(s, addr, addr_type, rssi, ad, ad_len, 0u);
}

void ble_svc_addr_str(const uint8_t addr[6], char *out, size_t n)
{
    if (addr == NULL || out == NULL || n < BLE_SVC_ADDR_STR) {
        return;
    }
    (void)snprintf(out, n, "%02x:%02x:%02x:%02x:%02x:%02x", addr[5], addr[4], addr[3], addr[2],
                   addr[1], addr[0]);
}

void ble_svc_name_str(const ble_device_t *d, char *out, size_t n)
{
    if (d == NULL || out == NULL || n < BLE_SVC_NAME_MAX + 1u) {
        return;
    }
    size_t len = d->name_len < BLE_SVC_NAME_MAX ? d->name_len : BLE_SVC_NAME_MAX;
    if (len == 0u) {
        (void)snprintf(out, n, "-");
        return;
    }
    for (size_t i = 0; i < len; i++) {
        uint8_t c = d->name[i];
        out[i] = (char)((c >= (uint8_t)'!' && c <= (uint8_t)'~') ? c : (uint8_t)'.');
    }
    out[len] = '\0';
}

akn_err_t ble_svc_line(const ble_svc_t *s, uint32_t *cursor, char *out, size_t n, size_t *len)
{
    if (s == NULL || cursor == NULL || out == NULL || len == NULL || n < BLE_SVC_LINE) {
        return AKN_ERR_INVALID_ARG;
    }
    uint16_t count = s->count < BLE_SVC_MAX_DEVICES ? s->count : (uint16_t)BLE_SVC_MAX_DEVICES;
    uint32_t at = *cursor;
    int wrote;
    *len = 0;
    out[0] = '\0';
    if (at > count) {
        return AKN_OK; /* past the last line */
    }
    if (at == 0u) {
        wrote = snprintf(out, n, "ble devices=%u reports=%lu", count, (unsigned long)s->reports);
    } else {
        const ble_device_t *d = &s->dev[at - 1u];
        char addr[BLE_SVC_ADDR_STR];
        char name[BLE_SVC_NAME_MAX + 1u];
        ble_svc_addr_str(d->addr, addr, sizeof addr);
        ble_svc_name_str(d, name, sizeof name);
        wrote = snprintf(out, n, "dev=%s type=%u rssi=%d name=%s", addr, d->addr_type, d->rssi_last,
                         name);
    }
    if (wrote < 0 || (size_t)wrote + 2u > n) {
        out[0] = '\0';
        return AKN_ERR_INVALID_ARG;
    }
    out[wrote] = '\n';
    out[wrote + 1] = '\0';
    *len = (size_t)wrote + 1u;
    *cursor = at + 1u;
    return AKN_OK;
}
