/*
 * sysmon_view.c — the system monitor's pure rows (sysmon_view.h).
 */
#include "sysmon_view.h"
#include <stdio.h>
#include <string.h>
#include "ui_format.h"

static void fit(char *s, int cols)
{
    if (cols > 0 && (int)strlen(s) > cols) {
        s[cols] = '\0';
    }
}

static void format_mem_kb(char *out, size_t cap, const char *label, uint32_t used,
                          uint32_t total, const char *suffix)
{
    (void)snprintf(out, cap, "%s %lu/%lu kB%s", label, (unsigned long)(used / 1024u),
                   (unsigned long)(total / 1024u), suffix);
}

size_t sysmon_format(const akn_diag_snapshot_t *snap, const akn_diag_task_t *tasks,
                     size_t ntasks, sysmon_page_t page, int cols,
                     char rows[SYSMON_ROWS][SYSMON_ROW_CHARS])
{
    memset(rows, 0, SYSMON_ROWS * SYSMON_ROW_CHARS);
    if (snap == NULL) {
        return SYSMON_ROWS;
    }
    if (page == SYSMON_PAGE_TASKS) {
        (void)snprintf(rows[0], SYSMON_ROW_CHARS, "Tasks %lu  stack free (B)",
                       (unsigned long)snap->task_count);
        for (size_t i = 0; i < ntasks && i < SYSMON_TASK_ROWS; i++) {
            (void)snprintf(rows[1 + i], SYSMON_ROW_CHARS, "%-12.12s %lu", tasks[i].name,
                           (unsigned long)tasks[i].stack_free);
        }
        (void)snprintf(rows[SYSMON_ROWS - 2], SYSMON_ROW_CHARS, "Refresh 1 s  L/R page 2/2");
        (void)snprintf(rows[SYSMON_ROWS - 1], SYSMON_ROW_CHARS, "Stack high-water (min free B)");
    } else {
        uint32_t load = snap->cpu_load_pct > 100u ? 100u : snap->cpu_load_pct;
        uint32_t idle = 100u - load;
        (void)snprintf(rows[0], SYSMON_ROW_CHARS, "CPU load  %lu%% idle %lu%%",
                       (unsigned long)load, (unsigned long)idle);
        uint32_t ram_used = snap->ram_total > snap->heap_free ? snap->ram_total - snap->heap_free
                                                               : 0u;
        format_mem_kb(rows[1], SYSMON_ROW_CHARS, "RAM", ram_used, snap->ram_total, " used");
        (void)snprintf(rows[2], SYSMON_ROW_CHARS, "Heap free   %lu B",
                       (unsigned long)snap->heap_free);
        (void)snprintf(rows[3], SYSMON_ROW_CHARS, "Heap min    %lu B",
                       (unsigned long)snap->heap_min);
        (void)snprintf(rows[4], SYSMON_ROW_CHARS, "Heap largest %lu B",
                       (unsigned long)snap->heap_largest);
        (void)snprintf(rows[5], SYSMON_ROW_CHARS, "PSRAM free %lu/%lu kB",
                       (unsigned long)(snap->psram_free / 1024u),
                       (unsigned long)(snap->psram_total / 1024u));
        (void)snprintf(rows[6], SYSMON_ROW_CHARS, "Flash %luMB app %lu/%lukB",
                       (unsigned long)(snap->flash_total / (1024u * 1024u)),
                       (unsigned long)(snap->flash_app_used / 1024u),
                       (unsigned long)(snap->flash_app_slot / 1024u));
        char up[24];
        (void)ui_format_uptime((uint64_t)snap->uptime_s, up, sizeof up);
        (void)snprintf(rows[7], SYSMON_ROW_CHARS, "Uptime     %s", up);
        (void)snprintf(rows[8], SYSMON_ROW_CHARS, "Tasks %lu  Logs %lu lines",
                       (unsigned long)snap->task_count, (unsigned long)snap->log_lines);
        (void)snprintf(rows[9], SYSMON_ROW_CHARS, "Log ring %lu/%lu B",
                       (unsigned long)snap->log_bytes, (unsigned long)snap->log_cap);
        (void)snprintf(rows[10], SYSMON_ROW_CHARS, "Firmware %s", snap->version);
        (void)snprintf(rows[11], SYSMON_ROW_CHARS, "FPS %lu.%lu  Overruns %lu",
                       (unsigned long)(snap->fps_x10 / 10u),
                       (unsigned long)(snap->fps_x10 % 10u),
                       (unsigned long)snap->ui.overruns);
        (void)snprintf(rows[12], SYSMON_ROW_CHARS, "Events %lu pub %lu drop",
                       (unsigned long)snap->ev_published, (unsigned long)snap->ev_dropped);
        if (cols > 0 && (int)strlen(rows[12]) > cols) {
            (void)snprintf(rows[12], SYSMON_ROW_CHARS, "%lu pub %lu drop",
                           (unsigned long)snap->ev_published,
                           (unsigned long)snap->ev_dropped);
        }
        if (cols > 0 && (int)strlen(rows[12]) > cols) {
            (void)snprintf(rows[12], SYSMON_ROW_CHARS, "%lu pub %lu",
                           (unsigned long)snap->ev_published,
                           (unsigned long)snap->ev_dropped);
        }
        (void)snprintf(rows[13], SYSMON_ROW_CHARS, "Frames %lu  Render err %lu",
                       (unsigned long)snap->ui.frames,
                       (unsigned long)snap->ui.render_errors);
        (void)snprintf(rows[14], SYSMON_ROW_CHARS, "Join t/o %lu  Peak depth %lu",
                       (unsigned long)snap->ui.join_timeouts,
                       (unsigned long)snap->ev_max_depth);
        (void)snprintf(rows[15], SYSMON_ROW_CHARS, "Limits: 1 s sample, log ring");
        (void)snprintf(rows[16], SYSMON_ROW_CHARS, "Refresh 1 s  L/R page 1/2");
        (void)snprintf(rows[17], SYSMON_ROW_CHARS, "CPU 1 s window, ring cap %lu B",
                       (unsigned long)snap->log_cap);
    }
    for (int i = 0; i < SYSMON_ROWS; i++) {
        fit(rows[i], cols);
    }
    return SYSMON_ROWS;
}

const char *sysmon_page_label(sysmon_page_t page)
{
    return page == SYSMON_PAGE_TASKS ? "tasks" : "system";
}
