/*
 * selftest_target.h — the composition root's self-test wiring (TASKS.md AKN-0707): fills the
 * environment of selftest_env.h from the real services, registers the ten checks with
 * akn_diag and installs the report export (to the active storage volume: card or internal-flash FAT). Target-only; the logic it wires is host-tested in
 * selftest_checks.c and selftest_export.c.
 */
#pragma once

#include "akn_err.h"

/* After akn_diag_init() (the runner is bound there) and the services the checks read.
 * Never boot-critical: without it the Self-Test app lists no checks. */
akn_err_t selftest_target_init(void);
