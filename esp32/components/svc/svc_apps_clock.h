#pragma once
#include <stdint.h>
/* Monotonic microseconds. A completed callback schedules one future tick;
 * a slow callback never creates a backlog of catch-up executions. */
static inline int64_t svc_apps_clock_next(int64_t completed, uint32_t interval_ms) {
    return completed + (int64_t)interval_ms*1000;
}
static inline uint32_t svc_apps_clock_wait(int64_t now, int64_t deadline) {
    if (deadline<=now) return 0;
    int64_t ms=(deadline-now+999)/1000;
    return ms>20?20:(uint32_t)ms;
}
