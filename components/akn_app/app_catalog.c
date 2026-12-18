/*
 * app_catalog.c — pure registry helpers (TASKS.md AKN-0019, AKN-0026):
 * two-level launcher categories, within-category priority and lookup.
 * Host-tested; no ESP-IDF.
 */
#include <string.h>
#include "app_internal.h"

static int cmp_str(const char *a, const char *b)
{
    return strcmp(a != NULL ? a : "", b != NULL ? b : "");
}

/* The launcher's fixed category order (AKN-0020, AKN-0026): product
 * features first, baseline test/example apps last. Unknown categories
 * follow, in registry first-appearance order (AKN-0107). */
static const char *const k_category_order[] = {
    "WiFi", "Bluetooth", "NFC/RFID", "Infrared", "Network", "System", "Tools", "Developer",
};

/* Within-category priority by app id (AKN-0026), most-used attacks first.
 * Developer apps are alphabetical (not listed). Ids are globally unique, so
 * one flat table works; an unlisted id follows the listed ones by title. */
static const char *const k_app_priority[] = {
    /* WiFi */ "deauth", "beacon", "eviltwin", "pmkid", "wifi", "wps",
    /* Bluetooth */ "ble",
    /* NFC/RFID */ "nfc", "lf",
    /* Infrared */ "ir",
    /* Network */ "nettool", "arpspoof", "dnsdhcp", "webui", "node",
    /* System */ "storage", "settings", "diagnostics", "modules", "hid", "fwupdate", "selftest",
    "about",
    /* Tools */ "crypto", "subghz", "uart", "i2c", "spi", "gpio",
};

static const size_t k_category_count = sizeof k_category_order / sizeof k_category_order[0];
static const size_t k_priority_count = sizeof k_app_priority / sizeof k_app_priority[0];

static size_t fixed_rank(const char *category)
{
    const char *cat = category != NULL ? category : "";
    for (size_t i = 0; i < k_category_count; i++) {
        if (strcmp(cat, k_category_order[i]) == 0) {
            return i;
        }
    }
    return k_category_count;
}

/* A category's rank: fixed for the V1 categories; anything else one past
 * the fixed list, in registry first-appearance order. */
static size_t rank(const akn_app_t *const *apps, size_t n, const char *category)
{
    size_t fixed = fixed_rank(category);
    if (fixed < k_category_count) {
        return fixed;
    }
    const char *want = category != NULL ? category : "";
    size_t next = k_category_count;
    for (size_t i = 0; i < n; i++) {
        const char *cat = apps[i]->category != NULL ? apps[i]->category : "";
        if (fixed_rank(cat) < k_category_count) {
            continue;
        }
        bool seen = false;
        for (size_t j = 0; j < i; j++) {
            const char *prev = apps[j]->category != NULL ? apps[j]->category : "";
            if (fixed_rank(prev) >= k_category_count && strcmp(prev, cat) == 0) {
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

/* Priority of an app id in the V1 table, or k_priority_count (unknown). */
static size_t priority_rank(const char *id)
{
    if (id == NULL) {
        return k_priority_count;
    }
    for (size_t i = 0; i < k_priority_count; i++) {
        if (strcmp(id, k_app_priority[i]) == 0) {
            return i;
        }
    }
    return k_priority_count;
}

static bool app_less(const akn_app_t *a, const akn_app_t *b)
{
    size_t pa = priority_rank(a->id);
    size_t pb = priority_rank(b->id);
    if (pa != pb) {
        return pa < pb;
    }
    return cmp_str(a->title, b->title) < 0;
}

size_t app_catalog_sort(const akn_app_t *const *apps, size_t n, const akn_app_t **out,
                        size_t max)
{
    if (apps == NULL || out == NULL) {
        return 0;
    }
    size_t count = n < max ? n : max;
    /* Insertion sort by (category rank, priority rank, title): stable, and n is a handful. */
    for (size_t i = 0; i < count; i++) {
        const akn_app_t *app = apps[i];
        size_t r = rank(apps, n, app->category);
        size_t j = i;
        while (j > 0) {
            size_t rp = rank(apps, n, out[j - 1]->category);
            if (rp < r || (rp == r && !app_less(app, out[j - 1]))) {
                break;
            }
            out[j] = out[j - 1];
            j--;
        }
        out[j] = app;
    }
    return count;
}

size_t app_catalog_categories(const akn_app_t *const *sorted, size_t n, const bool *available,
                              app_catalog_category_t *out, size_t max)
{
    if (sorted == NULL || out == NULL || max == 0) {
        return 0;
    }
    size_t count = 0;
    for (size_t i = 0; i < n; i++) {
        if (sorted[i] == NULL || (available != NULL && !available[i])) {
            continue;
        }
        const char *cat = sorted[i]->category != NULL ? sorted[i]->category : "";
        if (count > 0 && strcmp(out[count - 1].category, cat) == 0) {
            out[count - 1].app_count++;
            continue;
        }
        if (count == max) {
            break;
        }
        out[count++] = (app_catalog_category_t){.category = cat, .app_count = 1};
    }
    return count;
}

size_t app_catalog_in_category(const akn_app_t *const *sorted, size_t n, const char *category,
                               const akn_app_t **out, size_t max)
{
    if (sorted == NULL || out == NULL) {
        return 0;
    }
    const char *want = category != NULL ? category : "";
    size_t count = 0;
    for (size_t i = 0; i < n && count < max; i++) {
        if (sorted[i] == NULL) {
            continue;
        }
        const char *cat = sorted[i]->category != NULL ? sorted[i]->category : "";
        if (strcmp(cat, want) == 0) {
            out[count++] = sorted[i];
        }
    }
    return count;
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
