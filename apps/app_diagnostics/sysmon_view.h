/*
 * sysmon_view.h — pure view model of the system monitor (TASKS.md
 * AKN-0018): the rows of the System and Tasks pages, formatted from one
 * akn_diag_snapshot_t. No drawing and no ESP-IDF; host-tested.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "akn_diag.h"

#define SYSMON_ROWS      18
#define SYSMON_ROW_CHARS 48
#define SYSMON_TASK_ROWS 15

typedef enum {
    SYSMON_PAGE_SYSTEM = 0,
    SYSMON_PAGE_TASKS,
    SYSMON_PAGE_COUNT
} sysmon_page_t;

/*
 * Formats `page` of the monitor into rows[SYSMON_ROWS][SYSMON_ROW_CHARS],
 * clearing every row first. `cols` is the panel's cell count (37 on
 * 240x240, 50 on 320x240); rows that carry variable-width figures shorten
 * their wording to fit rather than lose a digit. `tasks` may be NULL when
 * ntasks is 0. Returns the number of rows filled (SYSMON_ROWS).
 */
size_t sysmon_format(const akn_diag_snapshot_t *snap, const akn_diag_task_t *tasks,
                     size_t ntasks, sysmon_page_t page, int cols,
                     char rows[SYSMON_ROWS][SYSMON_ROW_CHARS]);

/* Short page label ("system", "tasks") for logs. */
const char *sysmon_page_label(sysmon_page_t page);
