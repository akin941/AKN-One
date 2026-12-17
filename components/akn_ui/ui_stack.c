/*
 * ui_stack.c — screen stack, damage coalescing, event routing and the UI
 * loop (TASKS.md AKN-0017, ARCHITECTURE.md §6.7, §7).
 *
 * Only the UI task runs this code: it is the event bus's one consumer, so
 * event handlers, push/pop and rendering never race. No allocation.
 */
#include "akn_ui.h"
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"
#include "akn_buzzer.h"
#include "akn_display.h"
#include "akn_hal.h"
#include "akn_input.h"
#include "akn_log.h"
#include "ui_internal.h"
#include "akn_theme.h"

#define UI_STACK_DEPTH 8

_Static_assert(CONFIG_AKN_UI_TARGET_FPS >= 1, "AKN_UI_TARGET_FPS must be at least 1");

#define UI_FRAME_BUDGET_US (1000000u / (uint32_t)CONFIG_AKN_UI_TARGET_FPS)

static akn_screen_t *s_stack[UI_STACK_DEPTH];
static size_t s_depth;
static gfx_rect_t s_status_damage;
static bool s_ready;

/* Frame statistics: written only by the UI task, readable from any task. */
static atomic_uint_least32_t s_frames;
static atomic_uint_least32_t s_renders;
static atomic_uint_least32_t s_overruns;
static atomic_uint_least32_t s_render_errors;
static atomic_uint_least32_t s_last_frame_us;
static atomic_uint_least32_t s_max_frame_us;

/* ---- rectangles ------------------------------------------------------ */

static bool rect_empty(gfx_rect_t r)
{
    return r.w <= 0 || r.h <= 0;
}

static int32_t min32(int32_t a, int32_t b)
{
    return a < b ? a : b;
}

static int32_t max32(int32_t a, int32_t b)
{
    return a > b ? a : b;
}

static gfx_rect_t rect_make(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (x0 >= x1 || y0 >= y1) {
        return (gfx_rect_t){0, 0, 0, 0};
    }
    return (gfx_rect_t){(int16_t)x0, (int16_t)y0, (int16_t)min32(x1 - x0, INT16_MAX),
                        (int16_t)min32(y1 - y0, INT16_MAX)};
}

static gfx_rect_t rect_intersect(gfx_rect_t a, gfx_rect_t b)
{
    return rect_make(max32(a.x, b.x), max32(a.y, b.y),
                     min32((int32_t)a.x + a.w, (int32_t)b.x + b.w),
                     min32((int32_t)a.y + a.h, (int32_t)b.y + b.h));
}

static gfx_rect_t screen_rect(void)
{
    return (gfx_rect_t){0, 0, akn_display_width(), akn_display_height()};
}

gfx_rect_t akn_ui_content_rect(void)
{
    return (gfx_rect_t){0, AKN_THEME_STATUSBAR_H, akn_display_width(),
                        (int16_t)(akn_display_height() - AKN_THEME_STATUSBAR_H)};
}

int16_t akn_ui_text_cols(int16_t cell_w, bool list)
{
    if (cell_w <= 0) {
        return 0;
    }
    int32_t w = (int32_t)akn_display_width() - 2 * AKN_THEME_TEXT_X -
                (list ? AKN_THEME_SCROLLBAR_W : 0);
    return (int16_t)(w > 0 ? w / cell_w : 0);
}

/* ---- stack ------------------------------------------------------------ */

static akn_screen_t *top(void)
{
    return s_depth > 0 ? s_stack[s_depth - 1] : NULL;
}

/* A screen that just became the top one: redraw all of it, title included. */
static void redraw_all(akn_screen_t *s)
{
    ui_damage_clear(&s->damage);
    ui_damage_add(&s->damage, akn_ui_content_rect());
    s_status_damage = ui_statusbar_rect();
}

void akn_ui_invalidate(akn_screen_t *s, gfx_rect_t area)
{
    if (s != NULL) {
        ui_damage_add(&s->damage, area);
    }
}

void akn_ui_status_set_storage(akn_ui_storage_icon_t icon)
{
    if (!ui_statusbar_set_storage((int)icon)) {
        return;
    }
    gfx_rect_t r = ui_statusbar_storage_rect();
    if (rect_empty(s_status_damage)) {
        s_status_damage = r;
    } else { /* already pending: cover both */
        s_status_damage =
            rect_make(min32(s_status_damage.x, r.x), min32(s_status_damage.y, r.y),
                      max32((int32_t)s_status_damage.x + s_status_damage.w, (int32_t)r.x + r.w),
                      max32((int32_t)s_status_damage.y + s_status_damage.h, (int32_t)r.y + r.h));
    }
}

akn_err_t akn_ui_push(akn_screen_t *screen)
{
    if (!s_ready) {
        return AKN_ERR_STATE;
    }
    if (screen == NULL || screen->on_render == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_depth == UI_STACK_DEPTH) {
        return AKN_ERR_NO_MEM;
    }
    if (screen->overlay && s_depth == 0) {
        return AKN_ERR_STATE; /* an overlay needs a screen beneath it */
    }
    if (screen->overlay && top()->overlay) {
        return AKN_ERR_BUSY; /* one overlay level only */
    }
    s_stack[s_depth++] = screen;
    if (screen->on_enter != NULL) {
        screen->on_enter(screen);
    }
    redraw_all(screen);
    AKN_LOGD("ui", "push \"%s\" depth=%u", screen->name, (unsigned)s_depth);
    return AKN_OK;
}

akn_err_t akn_ui_pop(void)
{
    if (!s_ready || s_depth <= 1) {
        return AKN_ERR_STATE; /* never pop the root */
    }
    akn_screen_t *leaving = s_stack[--s_depth];
    s_stack[s_depth] = NULL;
    if (leaving->on_exit != NULL) {
        leaving->on_exit(leaving);
    }
    redraw_all(top());
    AKN_LOGD("ui", "pop \"%s\" depth=%u", leaving->name, (unsigned)s_depth);
    return AKN_OK;
}

akn_err_t akn_ui_pop_to_root(void)
{
    if (!s_ready) {
        return AKN_ERR_STATE;
    }
    unsigned popped = 0;
    while (s_depth > 1) {
        (void)akn_ui_pop(); /* each screen's normal exit: on_stop, dialog CANCEL */
        popped++;
    }
    if (popped > 0) {
        AKN_LOGI("ui", "home depth=%u", popped);
    } else {
        AKN_LOGI("ui", "home at root");
        akn_buzzer_reject();
    }
    return AKN_OK;
}

/* ---- events ----------------------------------------------------------- */

static akn_ui_key_filter_fn s_key_filter;
static akn_ui_frame_fn s_frame;

void akn_ui_set_hooks(akn_ui_key_filter_fn key_filter, akn_ui_frame_fn frame)
{
    s_key_filter = key_filter;
    s_frame = frame;
}

static void on_bus_event(const akn_event_t *e, void *ctx)
{
    (void)ctx;
    akn_screen_t *t = top();
    if (t == NULL) {
        return;
    }
    if (e->type == AKN_EVT_KEY && s_key_filter != NULL && s_key_filter(e)) {
        return; /* consumed before any screen or global chord sees it (ADR-0038 §3) */
    }
    /* Global navigation first, before any screen can consume it
     * (ARCHITECTURE §6.7): OK+BACK is reserved for a future soft reset, and
     * a BACK held long goes home from anywhere (AKN-0106). */
    if (e->type == AKN_EVT_KEY && e->key.action == AKN_KEY_CHORD) {
        AKN_LOGI("ui", "chord reserved");
        return;
    }
    if (e->type == AKN_EVT_KEY && e->key.key == AKN_KEY_BACK &&
        e->key.action == AKN_KEY_LONG) {
        (void)akn_ui_pop_to_root();
        return;
    }
    if (t->on_event != NULL && t->on_event(t, e)) {
        return;
    }
    /* Global navigation (ARCHITECTURE §6.7): an unconsumed BACK leaves the
     * screen; at the root it is a no-op with a short low buzz. */
    if (e->type == AKN_EVT_KEY && e->key.key == AKN_KEY_BACK &&
        e->key.action == AKN_KEY_SHORT && akn_ui_pop() != AKN_OK) {
        AKN_LOGD("ui", "back at root");
        akn_buzzer_reject();
    }
}

akn_err_t akn_ui_init(void)
{
    if (s_ready) {
        return AKN_ERR_STATE;
    }
    AKN_CHECK_RET(akn_event_subscribe(UINT32_MAX, on_bus_event, NULL));
    s_ready = true;
    return AKN_OK;
}

/* ---- rendering -------------------------------------------------------- */

static void render_band(gfx_surface_t *s, void *ctx)
{
    akn_screen_t *screen = ctx;
    /* Under an overlay, the screen beneath owns the title and is drawn first. */
    akn_screen_t *beneath = screen->overlay && s_depth >= 2 ? s_stack[s_depth - 2] : NULL;
    ui_statusbar_draw(s, beneath != NULL ? beneath->name : screen->name); /* clipped away
                                                                           * unless this band
                                                                           * holds it */

    /* Screens draw below the status bar only. */
    gfx_rect_t full_clip = s->clip;
    s->clip = rect_intersect(full_clip, akn_ui_content_rect());
    if (!rect_empty(s->clip)) {
        if (beneath != NULL) {
            beneath->on_render(beneath, s);
        }
        screen->on_render(screen, s);
    }
    s->clip = full_clip;
}

static void count(atomic_uint_least32_t *c)
{
    atomic_store_explicit(c, atomic_load_explicit(c, memory_order_relaxed) + 1u,
                          memory_order_relaxed);
}

static void note_frame(uint32_t us)
{
    count(&s_frames);
    atomic_store_explicit(&s_last_frame_us, us, memory_order_relaxed);
    if (us > atomic_load_explicit(&s_max_frame_us, memory_order_relaxed)) {
        atomic_store_explicit(&s_max_frame_us, us, memory_order_relaxed);
    }
    if (us > UI_FRAME_BUDGET_US) {
        count(&s_overruns);
        AKN_LOGD("ui", "overrun %u us", (unsigned)us);
    }
}

void akn_ui_tick(void)
{
    if (!s_ready) {
        return;
    }
    uint64_t start_us = akn_hal_now_us();
    if (s_frame != NULL) {
        s_frame();
    }
    (void)akn_event_dispatch(UINT32_MAX);

    akn_screen_t *screen = top();
    if (screen == NULL) {
        return;
    }
    ui_damage_t frame = screen->damage;
    ui_damage_add(&frame, s_status_damage);
    if (ui_damage_empty(&frame)) {
        return;
    }
    /* Cleared first, so on_render may already invalidate the next frame. */
    ui_damage_clear(&screen->damage);
    s_status_damage = (gfx_rect_t){0, 0, 0, 0};

    for (uint8_t i = 0; i < frame.n; i++) {
        gfx_rect_t area = rect_intersect(frame.r[i], screen_rect());
        if (rect_empty(area)) {
            continue;
        }
        AKN_LOGD("ui", "render %d,%d %dx%d", area.x, area.y, area.w, area.h);
        count(&s_renders);
        akn_err_t err = akn_display_render(area, render_band, screen);
        if (err != AKN_OK) {
            count(&s_render_errors);
            AKN_LOGE("ui", "render failed: %s", akn_err_str(err));
        }
    }
    uint64_t spent_us = akn_hal_now_us() - start_us;
    note_frame(spent_us > UINT32_MAX ? UINT32_MAX : (uint32_t)spent_us);
}

akn_err_t akn_ui_stats(akn_ui_stats_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = (akn_ui_stats_t){
        .frames = atomic_load_explicit(&s_frames, memory_order_relaxed),
        .renders = atomic_load_explicit(&s_renders, memory_order_relaxed),
        .overruns = atomic_load_explicit(&s_overruns, memory_order_relaxed),
        .render_errors = atomic_load_explicit(&s_render_errors, memory_order_relaxed),
        .last_frame_us = atomic_load_explicit(&s_last_frame_us, memory_order_relaxed),
        .max_frame_us = atomic_load_explicit(&s_max_frame_us, memory_order_relaxed),
    };
    return AKN_OK;
}

void akn_ui_task(void *arg)
{
    (void)arg;
    const uint32_t frame_ms = 1000u / CONFIG_AKN_UI_TARGET_FPS;
    for (;;) {
        uint64_t start_us = akn_hal_now_us();
        akn_ui_tick();
        uint32_t spent_ms = (uint32_t)((akn_hal_now_us() - start_us) / 1000u);
        /* Sleep for the rest of the frame unless an event arrives first. */
        (void)akn_event_wait(spent_ms < frame_ms ? frame_ms - spent_ms : 0);
    }
}
