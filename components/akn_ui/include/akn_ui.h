/*
 * akn_ui.h — L4, the screen stack and the UI loop (ARCHITECTURE.md §6.7,
 * TASKS.md AKN-0017).
 *
 * Retained-mode-lite: a screen keeps its own state and declares damage;
 * each tick coalesces the damage and issues one akn_display_render().
 * Everything here runs on the UI task, the event bus's one consumer.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "akn_err.h"
#include "akn_event.h"
#include "akn_gfx.h"
#include "ui_damage.h"

typedef struct akn_screen {
    const char *name; /* shown in the status bar while this screen is on top */
    void (*on_enter)(struct akn_screen *self);                         /* optional */
    void (*on_exit)(struct akn_screen *self);                          /* optional */
    bool (*on_event)(struct akn_screen *self, const akn_event_t *e); /* true = consumed */
    void (*on_render)(struct akn_screen *self, gfx_surface_t *s);      /* required */
    void *state;
    ui_damage_t damage; /* dirty areas (ui_damage.h); empty = nothing to redraw */
    bool overlay;       /* drawn over the screen beneath it (a dialog, AKN-0105) */
} akn_screen_t;

/*
 * Subscribes the UI to every event type on the global bus (so call
 * akn_event_init() and akn_display_init() first). AKN_ERR_STATE if
 * already initialised.
 */
akn_err_t akn_ui_init(void);

/*
 * Pushes `screen` (on_render required) and calls its on_enter; the whole
 * screen, status bar included, is redrawn on the next tick. Depth is 8:
 * AKN_ERR_NO_MEM when full, AKN_ERR_INVALID_ARG for a NULL screen or
 * on_render, AKN_ERR_STATE before init.
 *
 * An overlay screen (screen->overlay) is drawn over the screen beneath it:
 * each band renders the beneath screen first, then the overlay, both
 * clipped to the content area; the status bar keeps the beneath screen's
 * title; events go to the overlay only. An overlay is never pushed onto
 * another overlay (AKN_ERR_BUSY) nor as the root (AKN_ERR_STATE).
 */
akn_err_t akn_ui_push(akn_screen_t *screen);

/*
 * Pops the top screen (calling its on_exit) and fully redraws the one
 * below. Never pops the root: AKN_ERR_STATE with one screen or none.
 */
akn_err_t akn_ui_pop(void);

/*
 * Pops every screen above the root, top-down, each through the normal pop
 * path (so a running app's on_stop runs and an open dialog reports
 * CANCEL), then redraws the root. Logs `ui: home depth=<n>` (screens
 * popped); already at the root, it logs `ui: home at root` and gives the
 * reject buzz. A BACK held long (AKN_KEY_LONG) calls it from anywhere,
 * before the top screen sees the key (AKN-0106). AKN_ERR_STATE before
 * init.
 */
akn_err_t akn_ui_pop_to_root(void);

/* The area below the status bar: where a screen draws (AKN-0103). */
gfx_rect_t akn_ui_content_rect(void);

/*
 * The cells of a `cell_w`-pixel-wide monospace font (8 for gfx_font_mono16, 6 for mono10) one
 * line of content holds between the text insets (AKN_THEME_TEXT_X on both sides); with `list`,
 * a list menu row's, which also leaves room for the scroll bar. 37 list / 38 cells of mono16 on
 * a 320-px panel, 27 / 28 on a 240-px one (AKN-1602): a screen whose value would not fit picks
 * a shorter wording from it, so the 320-px layout keeps the long one.
 */
int16_t akn_ui_text_cols(int16_t cell_w, bool list);

/* Adds `area` (logical coordinates) to s->damage (ui_damage_add()); empty
 * areas are ignored. */
void akn_ui_invalidate(akn_screen_t *s, gfx_rect_t area);

/*
 * One UI frame: dispatch every queued event (OK+BACK chord: reserved, logged
 * `ui: chord reserved`; BACK long: akn_ui_pop_to_root(); anything else
 * goes to the top screen's on_event, and an unconsumed BACK short press
 * pops — at the root a no-op with a reject buzz), then, if the top screen or the status bar has
 * damage, clear it and render each rectangle of it once (non-overlapping, so no pixel is drawn
 * twice). Allocates nothing.
 */
void akn_ui_tick(void);

/* The status bar's storage indicator (AKN-0202): an 8 x 10 card glyph at
 * the right end of the bar. The composition root maps storage states onto
 * it; akn_ui knows nothing about storage. */
typedef enum {
    AKN_UI_STORAGE_NONE = 0, /* nothing drawn (no card slot; the V0.1 bar) */
    AKN_UI_STORAGE_ABSENT,   /* dim outline: no card */
    AKN_UI_STORAGE_MOUNTED,  /* filled: card in use */
    AKN_UI_STORAGE_ERROR,    /* filled, error colour: lost or unusable card */
    AKN_UI_STORAGE_EJECTED,  /* bright outline: safe to remove */
} akn_ui_storage_icon_t;

/* UI task only. Repaints just the glyph's rectangle when it changes. */
void akn_ui_status_set_storage(akn_ui_storage_icon_t icon);

/* Frame statistics (TASKS.md AKN-0101). A frame is a tick that rendered;
 * an overrun is one whose dispatch-plus-render time exceeded
 * 1 000 000 / CONFIG_AKN_UI_TARGET_FPS µs. Informational in simulation,
 * gated only on hardware (ADR-0011). */
typedef struct {
    uint32_t frames;        /* ticks that rendered */
    uint32_t renders;       /* akn_display_render() calls */
    uint32_t overruns;      /* frames over the budget */
    uint32_t render_errors; /* failed akn_display_render() calls */
    uint32_t last_frame_us; /* duration of the latest frame */
    uint32_t max_frame_us;  /* longest frame so far */
} akn_ui_stats_t;

/*
 * Copies the counters. Callable from any task: the UI task is their only
 * writer and each one is atomic, so every field is consistent on its own
 * (a snapshot may straddle one frame). AKN_ERR_INVALID_ARG for NULL.
 */
akn_err_t akn_ui_stats(akn_ui_stats_t *out);

/*
 * The UI task body (ARCHITECTURE §7: created by main, priority 5, 6 kB,
 * core 1). Never returns: sleeps on akn_event_wait() for the rest of
 * each frame (CONFIG_AKN_UI_TARGET_FPS, 30), then ticks — with no events
 * and no damage it only wakes, it never renders.
 */
void akn_ui_task(void *arg);

/*
 * Hooks for the composition root (ADR-0038), so akn_ui depends on no service. `key_filter` sees
 * every key event first, before the global chords and the top screen: returning true consumes it
 * (the power service eats the key that wakes a dark screen). `frame` runs once per UI frame, on
 * the UI task, before the events are dispatched. Either may be NULL. UI task only.
 */
typedef bool (*akn_ui_key_filter_fn)(const akn_event_t *e);
typedef void (*akn_ui_frame_fn)(void);
void akn_ui_set_hooks(akn_ui_key_filter_fn key_filter, akn_ui_frame_fn frame);
