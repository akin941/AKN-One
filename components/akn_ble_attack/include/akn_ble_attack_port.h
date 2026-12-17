/*
 * akn_ble_attack_port.h — NimBLE radio-side API for akn_ble_attack
 * (TASKS.md AKN-0010 AC 2, ADR-0053). Target-only: declares the non-connectable
 * advertising start/stop that port/ble_attack_port.c implements over the
 * existing NimBLE stack. The pure builders and policy live in akn_ble_attack.h;
 * this header exposes only how to put a built payload on the air.
 *
 * The port never starts at boot. It is brought up lazily by the attack app
 * (AKN-0011) after the pure arbiter granted the radio, and stop is symmetric
 * with start. The emulator radio image substitutes a fake port.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_ble_attack.h"
#include "akn_err.h"

/*
 * Configure the legacy advertising data with ad[0..ad_len) (the composed AD
 * structures, 1..AKN_BLE_ADV_MAX octets) and start non-connectable,
 * non-discoverable undirected advertising at eff->itvl_units for
 * eff->duration_ms. eff must come from ble_adv_policy_apply(); the port
 * re-checks the interval, duration and payload bounds.
 *
 * Returns AKN_OK once advertising has started; AKN_ERR_INVALID_ARG for a bad
 * payload/effective parameter, AKN_ERR_BUSY when advertising is already
 * active, AKN_ERR_STATE when the host is not synced, AKN_ERR_IO when the
 * stack rejects the request.
 */
akn_err_t akn_ble_attack_adv_start(const ble_adv_effective_t *eff, const uint8_t *ad,
                                   size_t ad_len);

/*
 * Stop advertising. Symmetric with adv_start and safe when not active.
 */
void akn_ble_attack_adv_stop(void);

/* True while this port's advertising procedure is active. */
bool akn_ble_attack_adv_active(void);
