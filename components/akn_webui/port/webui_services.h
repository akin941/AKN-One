/*
 * webui_services.h — private read-only data hooks for the Web UI port
 * (TASKS.md AKN-0038, ADR-0086): dashboard diagnostics/storage summary, the
 * last saved survey file and whitelisted capture/log listing and download.
 * Implemented in webui_services.c (target-only) so webui_port.c can keep its
 * Wi-Fi/lwIP headers separate from the survey parser's headers.
 */
#pragma once

#include "web_http_core.h"

/* Static services table (never NULL). */
const web_http_services_t *webui_services_get(void);
