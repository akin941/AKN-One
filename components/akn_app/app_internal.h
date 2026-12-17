/*
 * app_internal.h — private to akn_app: the registry accessor and the pure
 * catalog functions (app_catalog.c, host-tested).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_app.h"

/*
 * Stable sort of the first min(n, max) apps into out, returning that count:
 * fixed V1 categories in the order WiFi, Bluetooth, NFC/RFID, Infrared,
 * Network, System, Tools, Developer; unknown categories after those in
 * registry first-appearance order (AKN-0107, AKN-0020, AKN-0026). Apps
 * within a category by the fixed id priority table (deauth, beacon, ...;
 * Developer is alphabetical), unknown ids after known ones by title (NULL
 * sorts as ""); equal keys keep registry order. The launcher passes max = n.
 */
size_t app_catalog_sort(const akn_app_t *const *apps, size_t n, const akn_app_t **out,
                        size_t max);

/* One top-level launcher row: a category and how many of its apps are available (AKN-0026). */
typedef struct {
    const char *category;
    size_t app_count;
} app_catalog_category_t;

/*
 * The two-level launcher's top rows for apps already sorted by
 * app_catalog_sort(), in category order: one entry per category with at
 * least one available app. available[i] is whether sorted[i] is available
 * (NULL: all are); a category whose apps are all unavailable is left out
 * and counts only its available apps. A NULL category is "". Writes at most
 * max categories and returns how many were written.
 */
size_t app_catalog_categories(const akn_app_t *const *sorted, size_t n, const bool *available,
                              app_catalog_category_t *out, size_t max);

/*
 * The apps of one category in priority order (sorted by app_catalog_sort()),
 * written to out up to max; returns how many were written. A NULL category
 * means "". The launcher fills a menu from this when a category is opened.
 */
size_t app_catalog_in_category(const akn_app_t *const *sorted, size_t n, const char *category,
                               const akn_app_t **out, size_t max);

/* ---- lifecycle internals (AKN-0108) ---------------------------------- */

/*
 * Pure: whether a AKN_APP_REQ_FAIL for launch generation `fault_gen`
 * concerns the app running now (generation `current_gen`); a report from an
 * app that already stopped, or with no app running, is stale.
 */
bool app_fault_accept(uint32_t fault_gen, uint32_t current_gen, bool app_running);

/* The manager's view for app_worker.c: is an app running right now? */
bool app_manager_running(void);

/* Joins the running app's worker, if it has one, before its on_stop
 * (app_worker.c; the host UI test port provides a no-worker stand-in). */
void app_worker_join(const char *app_id);

/* The app whose id equals `id`, or NULL (also for a NULL id). */
const akn_app_t *app_catalog_find(const akn_app_t *const *apps, size_t n, const char *id);
