/*
 * cli_services.h — private read-only data hooks for the Serial CLI port
 * (TASKS.md AKN-0039, ADR-0087): info/uptime/heap/reset, storage summary,
 * the newest saved survey (shared parser), registered self-test rows,
 * whitelisted listing/streamed reading and reboot. Implemented in
 * cli_services.c (target-only) over the public akn_diag / akn_storage /
 * akn_board APIs; no radio call, no write, no file-content logging.
 */
#pragma once

#include "cli_core.h"

/* Static hooks table (never NULL). */
const cli_services_t *cli_services_get(void);
