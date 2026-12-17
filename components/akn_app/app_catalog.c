/*
 * app_catalog.c — pure registry helpers (TASKS.md AKN-0019): launcher
 * order and lookup. Host-tested; no ESP-IDF.
 */
#include <string.h>
#include "app_internal.h"

static int cmp_str(const char *a, const char *b)
{
    return strcmp(a != NULL ? a : "", b != NULL ? b : "");
}

/* The launcher's fixed category order (AKN-0020): product features first,
 * baseline test/example apps last. Unknown categories follow, in registry
 * first-appearance order (AKN-0107). */
static const char *const k_category_order[] = {
    "WiFi", "Bluetooth", "NFC/RFID", "Infrared", "Network", "System", "Tools", "Developer",
};

static size_t fixed_rank(const char *category)
{
    const char *cat = category != NULL ? category : "";
    for (size_t i = 0; i < sizeof k_category_order / sizeof k_category_order[0]; i++) {
        if (strcmp(cat, k_category_order[i]) == 0) {
            return i;
        }
    }
    return sizeof k_category_order / sizeof k_category_order[0];
}

/* A category's rank: fixed for the V1 categories; anything else one past
 * the fixed list, in registry first-appearance order. */
static size_t rank(const akn_app_t *const *apps, size_t n, const char *category)
{
    const size_t fixed_count = sizeof k_category_order / sizeof k_category_order[0];
    size_t fixed = fixed_rank(category);
    if (fixed < fixed_count) {
        return fixed;
    }
    const char *want = category != NULL ? category : "";
    size_t next = fixed_count;
    for (size_t i = 0; i < n; i++) {
        const char *cat = apps[i]->category != NULL ? apps[i]->category : "";
        if (fixed_rank(cat) < fixed_count) {
            continue;
        }
        bool seen = false;
        for (size_t j = 0; j < i; j++) {
            const char *prev = apps[j]->category != NULL ? apps[j]->category : "";
            if (fixed_rank(prev) >= fixed_count && strcmp(prev, cat) == 0) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            if (strcmp(cat, want) == 0) {
                return next;
            }
            next++;
        }
    }
    return next;
}

size_t app_catalog_sort(const akn_app_t *const *apps, size_t n, const akn_app_t **out,
                        size_t max)
{
    if (apps == NULL || out == NULL) {
        return 0;
    }
    size_t count = n < max ? n : max;
    /* Insertion sort by (category rank, title): stable, and n is a handful. */
    for (size_t i = 0; i < count; i++) {
        const akn_app_t *app = apps[i];
        size_t r = rank(apps, n, app->category);
        size_t j = i;
        while (j > 0) {
            size_t rp = rank(apps, n, out[j - 1]->category);
            if (rp < r || (rp == r && cmp_str(out[j - 1]->title, app->title) <= 0)) {
                break;
            }
            out[j] = out[j - 1];
            j--;
        }
        out[j] = app;
    }
    return count;
}

size_t app_catalog_layout(const akn_app_t *const *sorted, size_t n, app_catalog_row_t *out,
                          size_t max)
{
    if (sorted == NULL || out == NULL) {
        return 0;
    }
    size_t rows = 0;
    for (size_t i = 0; i < n && rows < max; i++) {
        const char *cat = sorted[i]->category != NULL ? sorted[i]->category : "";
        if (i == 0 || cmp_str(sorted[i - 1]->category, cat) != 0) {
            out[rows++] = (app_catalog_row_t){.header = cat, .app = NULL};
            if (rows == max) {
                break;
            }
        }
        out[rows++] = (app_catalog_row_t){.header = NULL, .app = sorted[i]};
    }
    return rows;
}

const akn_app_t *app_catalog_find(const akn_app_t *const *apps, size_t n, const char *id)
{
    if (apps == NULL || id == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < n; i++) {
        if (apps[i]->id != NULL && strcmp(apps[i]->id, id) == 0) {
            return apps[i];
        }
    }
    return NULL;
}
