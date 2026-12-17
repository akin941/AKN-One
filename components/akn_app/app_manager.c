/*
 * app_manager.c — app lifecycle and the launcher (TASKS.md AKN-0019,
 * AKN-0026, ARCHITECTURE.md §6.8). Runs on the UI task, like every screen
 * callback.
 *
 * The launcher is two levels (ADR-0070): the root menu lists the categories
 * in fixed order with each category's available app count ("WiFi (5)");
 * choosing one pushes that category's app list, in priority order, whose
 * title is the category name. BACK pops the category list back to the
 * categories with the selection kept, and an app leaves back to its category
 * with the selection on that app. Its tables are sized by the registry and
 * allocated at init (ARCHITECTURE §8), so adding an app never touches this
 * file.
 */
#include "akn_app.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app_internal.h"
#include "akn_event.h"
#include "akn_log.h"
#include "ui_dialog.h"
#include "ui_menu.h"

#define LAUNCHER_TITLE "AKN ONE"
#define CATEGORY_LABEL_MAX 24

static const akn_app_t *const *s_apps; /* the registry, from akn_app_init() */
static size_t s_app_count;
static const akn_app_t **s_sorted;
static size_t s_count;
static bool *s_available; /* scratch per sorted app, refilled from caps */

/* Top-level category menu: one row per category with an available app. */
static ui_menu_item_t *s_cat_items;
static app_catalog_category_t *s_cats;
static char (*s_cat_labels)[CATEGORY_LABEL_MAX];
static size_t s_cat_count;
static ui_menu_t s_launcher;
static bool s_launcher_inited;

/* Category submenu: the selected category's apps, in priority order. */
static ui_menu_item_t *s_sub_items;
static const akn_app_t **s_sub_apps;
static size_t s_sub_count;
static ui_menu_t s_submenu;
static bool s_sub_on; /* the submenu is on the stack */

static bool s_ready;
static uint32_t s_caps; /* effective capabilities (AKN-0502) */

/* The running app, if any, and the on_exit its screen had before launch. */
static const akn_app_t *s_current;
static void *s_state;
static void (*s_app_on_exit)(akn_screen_t *self);

/* Fault containment (AKN-0108): every launch gets a new generation; a
 * fault report carries the one it was raised in, so a late report from an
 * app that already stopped can be told apart. Written on the UI task, read
 * from any task (akn_app_fail() may run on the worker). */
static atomic_uint_least32_t s_generation;
static atomic_int s_fault_err;
static char s_fault_msg[48]; /* the "App stopped" alert's message (copied by the dialog) */

bool app_manager_running(void)
{
    return s_current != NULL;
}

static void log_registry(const akn_app_t *const *apps, size_t n)
{
    char ids[160];
    size_t len = 0;
    ids[0] = '\0';
    for (size_t i = 0; i < n && len < sizeof ids; i++) {
        int w = snprintf(ids + len, sizeof ids - len, "%s%s", i > 0 ? "," : "", apps[i]->id);
        len += w > 0 ? (size_t)w : 0;
    }
    AKN_LOGI("app", "registry n=%u%s%s%s", (unsigned)n, n > 0 ? " " : "", ids,
             len >= sizeof ids ? "..." : "");
}

static void on_submenu_exit(akn_screen_t *screen)
{
    (void)screen;
    s_sub_on = false;
}

/* akn_ui pops the app screen (BACK, or akn_app_stop_current()). */
static void on_app_screen_exit(akn_screen_t *screen)
{
    void (*app_exit)(akn_screen_t *) = s_app_on_exit;
    const akn_app_t *app = s_current;
    void *state = s_state;

    screen->on_exit = app_exit; /* the screen is the app's again */
    s_current = NULL;
    s_state = NULL;
    s_app_on_exit = NULL;

    if (app_exit != NULL) {
        app_exit(screen);
    }
    if (app != NULL) {
        app_worker_join(app->id); /* the join contract: the worker is gone before on_stop */
        if (app->on_stop != NULL) {
            app->on_stop(state);
        }
        AKN_LOGI("app", "stop %s", app->id);
        /* capability changes it sat out (akn_app_set_caps) */
        ui_menu_refresh(s_sub_on ? &s_submenu : &s_launcher);
    }
}

void akn_app_fail(akn_err_t err)
{
    atomic_store(&s_fault_err, (int)err);
    akn_event_t e = {.type = AKN_EVT_APP_REQUEST};
    e.app.id = AKN_APP_REQ_FAIL;
    e.app.arg = (int32_t)atomic_load(&s_generation);
    (void)akn_event_publish(&e);
}

/* On the UI task: a fault report from the running app unwinds to the
 * launcher and says so; anything stale is ignored. */
static void on_app_request(const akn_event_t *e, void *ctx)
{
    (void)ctx;
    if (e->app.id != AKN_APP_REQ_FAIL) {
        return; /* NOTIFY is for the app's own screen */
    }
    uint32_t gen = (uint32_t)e->app.arg;
    if (!app_fault_accept(gen, atomic_load(&s_generation), s_current != NULL)) {
        AKN_LOGD("app", "stale fault report ignored");
        return;
    }
    const akn_app_t *app = s_current;
    akn_err_t err = (akn_err_t)atomic_load(&s_fault_err);
    AKN_LOGE("app", "fault %s: %s", app->id, akn_err_str(err));
    (void)akn_ui_pop_to_root(); /* worker joined, on_stop, `app: stop` */
    (void)snprintf(s_fault_msg, sizeof s_fault_msg, "%s: %s", app->title, akn_err_str(err));
    (void)akn_ui_dialog_alert("App stopped", s_fault_msg, NULL, NULL);
}

static void launch_fail(const char *id, akn_err_t err)
{
    AKN_LOGE("app", "start %s failed: %s", id, akn_err_str(err));
}

static void on_launcher_activate(size_t index, void *ctx);

/*
 * Rebuild the top-level rows from the current capabilities: a category is
 * shown only while at least one of its apps is available, and its count
 * counts available apps. The selected category keeps its selection (or the
 * first enabled row is used when it disappeared).
 */
static void update_categories(void)
{
    if (s_count > 0 && (s_cat_items == NULL || s_cats == NULL || s_cat_labels == NULL)) {
        return; /* allocation at init failed; init returned NO_MEM */
    }
    const char *selected = NULL;
    if (s_launcher_inited && ui_menu_model_has_selection(&s_launcher.model)) {
        size_t old = ui_menu_model_selected(&s_launcher.model);
        if (old < s_cat_count) {
            selected = s_cats[old].category;
        }
    }
    size_t old_count = s_cat_count;
    for (size_t i = 0; i < s_count; i++) {
        s_available[i] = akn_app_available(s_sorted[i]);
    }
    s_cat_count = app_catalog_categories(s_sorted, s_count, s_available, s_cats, s_count);
    for (size_t i = 0; i < s_cat_count; i++) {
        (void)snprintf(s_cat_labels[i], CATEGORY_LABEL_MAX, "%s (%u)", s_cats[i].category,
                       (unsigned)s_cats[i].app_count);
        s_cat_items[i] = (ui_menu_item_t){.label = s_cat_labels[i]};
    }
    bool count_changed = s_cat_count != old_count;
    if (!s_launcher_inited) {
        ui_menu_init(&s_launcher, LAUNCHER_TITLE, s_cat_items, s_cat_count, on_launcher_activate,
                     NULL);
        s_launcher_inited = true;
    } else if (count_changed) {
        ui_menu_init(&s_launcher, LAUNCHER_TITLE, s_cat_items, s_cat_count, on_launcher_activate,
                     NULL);
        if (selected != NULL) {
            for (size_t i = 0; i < s_cat_count; i++) {
                if (strcmp(s_cats[i].category, selected) == 0) {
                    (void)ui_menu_select(&s_launcher, i);
                    break;
                }
            }
        }
    }
}

/* Update the open category's dimmed rows after a capability change. */
static void update_submenu(void)
{
    for (size_t i = 0; i < s_sub_count; i++) {
        s_sub_items[i].disabled = !akn_app_available(s_sub_apps[i]);
    }
}

void akn_app_set_caps(uint32_t caps)
{
    if (caps == s_caps) {
        return;
    }
    s_caps = caps;
    AKN_LOGI("app", "caps 0x%08x", (unsigned)caps);
    update_submenu();
    update_categories();
    /* NOTE: with an app open the launcher is not on screen. Its selection is left alone
     * until the app leaves (on_app_screen_exit), so a reader that drops out and comes back
     * while its app is open does not move the cursor off that app's row. */
    if (s_ready && s_current == NULL) {
        ui_menu_refresh(s_sub_on ? &s_submenu : &s_launcher);
    }
}

bool akn_app_available(const akn_app_t *app)
{
    return app != NULL && (app->caps_required & ~s_caps) == 0;
}

akn_err_t akn_app_launch(const char *id)
{
    if (!s_ready) {
        return AKN_ERR_STATE;
    }
    const akn_app_t *app = akn_app_find(id);
    if (app == NULL) {
        launch_fail(id != NULL ? id : "(null)", AKN_ERR_NOT_FOUND);
        return AKN_ERR_NOT_FOUND;
    }
    if (s_current != NULL) {
        return AKN_ERR_BUSY;
    }
    if (!akn_app_available(app)) {
        AKN_LOGW("app", "%s needs caps 0x%08x", app->id, (unsigned)app->caps_required);
        return AKN_ERR_NOT_SUPPORTED;
    }

    void *state = NULL;
    akn_err_t err = app->on_start != NULL ? app->on_start(&state) : AKN_OK;
    if (err != AKN_OK) {
        launch_fail(app->id, err); /* the launcher stays on screen */
        return err;
    }
    akn_screen_t *screen = app->screen != NULL ? app->screen(state) : NULL;
    if (screen == NULL) {
        err = AKN_ERR_STATE;
    } else {
        atomic_store(&s_generation, atomic_load(&s_generation) + 1u);
        s_current = app;
        s_state = state;
        s_app_on_exit = screen->on_exit;
        screen->on_exit = on_app_screen_exit;
        err = akn_ui_push(screen);
        if (err != AKN_OK) {
            screen->on_exit = s_app_on_exit;
            s_current = NULL;
            s_state = NULL;
            s_app_on_exit = NULL;
        }
    }
    if (err != AKN_OK) {
        if (app->on_stop != NULL) {
            app->on_stop(state);
        }
        launch_fail(app->id, err);
        return err;
    }
    AKN_LOGI("app", "start %s", app->id);
    return AKN_OK;
}

void akn_app_stop_current(void)
{
    if (s_current != NULL) {
        (void)akn_ui_pop();
    }
}

static void on_sub_activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index < s_sub_count) {
        (void)akn_app_launch(s_sub_apps[index]->id); /* failures are logged inside */
    }
}

/* OK on a category row: push that category's app list. */
static void on_launcher_activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index >= s_cat_count) {
        return;
    }
    const char *category = s_cats[index].category;
    s_sub_count = app_catalog_in_category(s_sorted, s_count, category, s_sub_apps, s_count);
    for (size_t i = 0; i < s_sub_count; i++) {
        const akn_app_t *app = s_sub_apps[i];
        s_sub_items[i] = (ui_menu_item_t){.label = app->title,
                                          .icon = app->icon,
                                          .disabled = !akn_app_available(app)};
    }
    ui_menu_init(&s_submenu, category, s_sub_items, s_sub_count, on_sub_activate, NULL);
    s_submenu.screen.on_exit = on_submenu_exit;
    if (akn_ui_push(&s_submenu.screen) == AKN_OK) {
        s_sub_on = true;
    }
}

const akn_app_t *akn_app_find(const char *id)
{
    return app_catalog_find(s_apps, s_app_count, id);
}

size_t akn_app_list(const akn_app_t **out, size_t max)
{
    for (size_t i = 0; out != NULL && i < s_count && i < max; i++) {
        out[i] = s_sorted[i];
    }
    return s_count;
}

akn_err_t akn_app_init(const akn_app_t *const *apps, size_t n)
{
    if (s_ready) {
        return AKN_ERR_STATE;
    }
    if (apps == NULL && n > 0) {
        return AKN_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < n; i++) {
        if (apps[i] == NULL || apps[i]->id == NULL) {
            return AKN_ERR_INVALID_ARG;
        }
    }
    AKN_CHECK_RET(
        akn_event_subscribe(AKN_EVT_MASK(AKN_EVT_APP_REQUEST), on_app_request, NULL));
    s_apps = apps;
    s_app_count = n;
    log_registry(apps, n);

    if (n > 0) {
        /* NOLINTNEXTLINE(bugprone-sizeof-expression): an array of pointers, sized as one */
        s_sorted = (const akn_app_t **)calloc(n, sizeof *s_sorted);
        s_available = calloc(n, sizeof *s_available);
        s_cat_items = calloc(n, sizeof *s_cat_items);
        s_cats = calloc(n, sizeof *s_cats);
        s_cat_labels = calloc(n, sizeof *s_cat_labels);
        s_sub_items = calloc(n, sizeof *s_sub_items);
        /* NOLINTNEXTLINE(bugprone-sizeof-expression): an array of pointers, sized as one */
        s_sub_apps = (const akn_app_t **)calloc(n, sizeof *s_sub_apps);
        if (s_sorted == NULL || s_available == NULL || s_cat_items == NULL || s_cats == NULL ||
            s_cat_labels == NULL || s_sub_items == NULL || s_sub_apps == NULL) {
            free((void *)s_sorted);
            free(s_available);
            free(s_cat_items);
            free(s_cats);
            free(s_cat_labels);
            free(s_sub_items);
            free((void *)s_sub_apps);
            s_sorted = NULL;
            s_available = NULL;
            s_cat_items = NULL;
            s_cats = NULL;
            s_cat_labels = NULL;
            s_sub_items = NULL;
            s_sub_apps = NULL;
            return AKN_ERR_NO_MEM;
        }
    }
    s_count = app_catalog_sort(apps, n, s_sorted, n);
    update_categories();
    s_ready = true;
    akn_err_t err = akn_ui_push(&s_launcher.screen);
    if (err != AKN_OK) {
        s_ready = false;
    }
    return err;
}
