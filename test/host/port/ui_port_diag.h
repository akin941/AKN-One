/*
 * ui_port_diag.h — host UI test port: set what the fake akn_diag reports.
 */
#pragma once

#include <stddef.h>
#include "akn_diag.h"

void ui_port_diag_set(const akn_diag_snapshot_t *snap, const akn_diag_task_t *tasks, size_t n);
