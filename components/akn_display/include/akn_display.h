/*
 * akn_display.h — L3, owns the panel (ARCHITECTURE.md §6.5): the ILI9341
 * by default, or the breadboard kit's ST7789 (Kconfig AKN_DISPLAY_PANEL).
 *
 * Panel bring-up (AKN-0015) and the band render API every screen draws
 * through (AKN-0016). No ESP-IDF types in this header.
 */
#pragma once

#include <stdint.h>
#include "akn_err.h"
#include "akn_gfx.h"

/*
 * Attaches the panel to the SPI bus akn_board_init() created (so call
 * that first), resets and initialises it in the Kconfig orientation
 * (320x240 landscape by default), turns the backlight on (LEDC channel 1)
 * and allocates the two DMA band buffers (all display allocation happens
 * here). Logs `display: init <W>x<H> band=<lines> bufs=2x<bytes>`
 * (`display: init 320x240 band=40 bufs=2x25600` by default). Errors are
 * translated to akn_err_t; the caller treats a failure as boot-critical
 * (akn_panic()). AKN_ERR_STATE if already initialised.
 */
akn_err_t akn_display_init(void);

/* Logical size after rotation, from the panel choice: 320 x 240 by default, 240 x 240 on the
 * ST7789. */
int16_t akn_display_width(void);
int16_t akn_display_height(void);

/* 0..100 %, clamped. AKN_ERR_STATE before init. */
akn_err_t akn_display_set_backlight(uint8_t pct);

/*
 * Render callback: called once per band with a surface whose origin and
 * clip cover exactly the part of the requested area inside that band. The
 * callee draws in logical screen coordinates; anything outside is clipped.
 */
typedef void (*akn_render_fn)(gfx_surface_t *surface, void *ctx);

/*
 * Redraws `area` (clipped to the screen; empty or off-screen = no-op): walks
 * only the bands it intersects, calls fn once per band into one of two DMA
 * buffers — the next band renders while the previous one transfers — and
 * returns once every transfer has finished, so only the pixels in `area`
 * change. A full-screen render logs `display: full refresh <N> ms`
 * (informational). UI task only; not re-entrant. AKN_ERR_STATE before
 * init, AKN_ERR_INVALID_ARG for a NULL fn, AKN_ERR_TIMEOUT if a
 * transfer never completes.
 */
akn_err_t akn_display_render(gfx_rect_t area, akn_render_fn fn, void *ctx);
