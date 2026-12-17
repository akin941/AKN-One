/*
 * module_bridge.h — module state → the launcher (AKN-0502). The composition
 * root connects akn_module and akn_app; neither knows the other.
 */
#pragma once

#include "akn_err.h"

/* Subscribes; call before akn_module_init(). */
akn_err_t module_bridge_init(void);

/* Lists IR and the NFC reader and gives their state; after akn_module_init(). */
void module_bridge_start(void);
