/*
 * ui_port_diag_stub.c — host UI test stub for akn_diag_log_memory(), used by
 * UI test binaries that do not link the Wi-Fi survey port (AKN-0007).
 */
#include <stddef.h>

void akn_diag_log_memory(const char *when)
{
    (void)when;
}
