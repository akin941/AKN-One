/*
 * display_render.c — akn_display_render(): band rendering with two
 * ping-ponged DMA buffers (TASKS.md AKN-0016, ARCHITECTURE.md §6.5).
 * Target-only; the band arithmetic is display_bands.c (host-tested).
 *
 * Band i renders into buf[i % 2] while band i-1 is still on the wire. A
 * buffer is reused only after its previous transfer finished: the SPI
 * queue completes in submission order, so with both buffers in flight one
 * completion always frees the buffer the next band needs.
 *
 * Only the UI task renders (ARCHITECTURE §8); this is not re-entrant.
 */
#include "akn_display.h"
#include <stddef.h>
#include "display_bands.h"
#include "display_internal.h"
#include "akn_hal.h"
#include "akn_hal_esp.h"
#include "akn_log.h"

#define DISPLAY_FLUSH_TIMEOUT pdMS_TO_TICKS(1000)

/* akn_gfx stores native-endian RGB565; the ILI9341 wants it big-endian
 * on the wire and the 2.1.0 driver does not swap (AKN-0015). */
static void to_panel_order(uint16_t *px, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        px[i] = __builtin_bswap16(px[i]);
    }
}

static bool wait_one_transfer(void)
{
    return xSemaphoreTake(display_state.flush_done, DISPLAY_FLUSH_TIMEOUT) == pdTRUE;
}

static bool is_full_screen(const gfx_rect_t *bands, size_t n)
{
    return n > 0 && bands[0].x == 0 && bands[0].y == 0 && bands[0].w == DISPLAY_W &&
           bands[n - 1].y + bands[n - 1].h == DISPLAY_H;
}

akn_err_t akn_display_render(gfx_rect_t area, akn_render_fn fn, void *ctx)
{
    if (!display_state.ready) {
        return AKN_ERR_STATE;
    }
    if (fn == NULL) {
        return AKN_ERR_INVALID_ARG;
    }

    gfx_rect_t bands[DISPLAY_NUM_BANDS];
    size_t n = display_bands(area, DISPLAY_W, DISPLAY_H, DISPLAY_BAND_H, bands, DISPLAY_NUM_BANDS);
    uint64_t start_us = akn_hal_now_us();

    akn_err_t err = AKN_OK;
    int in_flight = 0;
    for (size_t i = 0; i < n; i++) {
        uint16_t *buf = display_state.buf[i % DISPLAY_NUM_BUFS];
        if (in_flight == DISPLAY_NUM_BUFS) {
            if (!wait_one_transfer()) { /* band i-2, the one holding buf */
                err = AKN_ERR_TIMEOUT;
                break;
            }
            in_flight--;
        }

        const gfx_rect_t *b = &bands[i];
        gfx_surface_t surface;
        gfx_surface_init(&surface, buf, b->w, b->h, b->x, b->y);
        fn(&surface, ctx);
        to_panel_order(buf, (size_t)b->w * (size_t)b->h);

        err = akn_err_from_esp(esp_lcd_panel_draw_bitmap(display_state.panel, b->x, b->y,
                                                           b->x + b->w, b->y + b->h, buf));
        if (err != AKN_OK) {
            break;
        }
        in_flight++;
    }

    /* Every buffer must be back before returning: the next call reuses them. */
    for (; in_flight > 0; in_flight--) {
        if (!wait_one_transfer() && err == AKN_OK) {
            err = AKN_ERR_TIMEOUT;
        }
    }

    if (err == AKN_OK && is_full_screen(bands, n)) {
        /* Informational only (ADR-0011): never a gate in simulation. */
        AKN_LOGI("display", "full refresh %u ms",
                   (unsigned)((akn_hal_now_us() - start_us) / 1000u));
    }
    return err;
}
