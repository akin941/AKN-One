/*
 * diag_core.c — see diag_core.h. Pure C.
 */
#include "diag_core.h"
#include <stdio.h>

uint32_t diag_fps_x10(uint32_t frames_now, uint32_t frames_prev, uint64_t now_us, uint64_t prev_us)
{
    uint64_t elapsed = now_us - prev_us;
    if (elapsed == 0) {
        return 0;
    }
    uint64_t frames = (uint32_t)(frames_now - frames_prev);
    uint64_t fps_x10 = (frames * 10000000u + elapsed / 2) / elapsed;
    return fps_x10 > UINT32_MAX ? UINT32_MAX : (uint32_t)fps_x10;
}

int diag_format(const akn_diag_snapshot_t *s, char *buf, size_t len)
{
    return snprintf(buf, len, "heap=%lu min=%lu fps=%lu.%lu drops=%lu overruns=%lu",
                    (unsigned long)s->heap_free, (unsigned long)s->heap_min,
                    (unsigned long)(s->fps_x10 / 10), (unsigned long)(s->fps_x10 % 10),
                    (unsigned long)s->ev_dropped, (unsigned long)s->ui.overruns);
}

uint32_t diag_cpu_load_pct(uint32_t idle_prev, uint32_t idle_now, uint32_t total_prev,
                           uint32_t total_now)
{
    uint32_t total = total_now - total_prev;
    if (total == 0u) {
        return 0u;
    }
    uint32_t idle = idle_now - idle_prev;
    if (idle >= total) {
        return 0u;
    }
    uint32_t idle_pct = (idle > UINT32_MAX / 100u) ? (uint32_t)(((uint64_t)idle * 100u) / total)
                                                   : (idle * 100u) / total;
    return 100u - idle_pct;
}
