/*
 * stark_lf.h — the LF lab module's service (TASKS.md STARK-1104…1106, ADR-0034, ADR-0035): the one
 * owner of the module's lease, for both the 125 kHz reader and the 1-Wire bus. STARK-1104 gives it
 * the module's presence; the read and bus sessions come with STARK-1105.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "lf_session.h"
#include "stark_err.h"

/* After a module change (called by the composition root on STARK_SYS_MODULE, on the UI task):
 * claims a present LF module, opens its transport and confirms LF125 / ONEWIRE, or lets a
 * departed one go. Synchronous; allocates nothing and starts no task. */
void stark_lf_refresh(void);

/* True while the module is held. */
bool stark_lf_present(void);

/*
 * One 125 kHz read (STARK-1105): the carrier on, edges collected and decoded, the carrier off.
 * Blocks for up to timeout_ms: call it from an app worker, never the UI task. STARK_ERR_STATE
 * without the module, STARK_ERR_BUSY while another session runs, otherwise lf_session_read()'s
 * result. Logs the kind, frames, edges and time, never an ID.
 */
stark_err_t stark_lf_read(uint32_t timeout_ms, lf_tag_t *out);

/*
 * One 1-Wire scan (STARK-1105): every device on the bus, and every thermometer's temperature.
 * Blocks for about a second per thermometer: an app worker only. STARK_ERR_STATE without the
 * module or with its line held low, STARK_ERR_BUSY while another session runs, otherwise
 * lf_ow_scan()'s result. Logs the counts, never a ROM code.
 */
stark_err_t stark_lf_ow_scan(lf_ow_dev_t *out, size_t max, size_t *n);
