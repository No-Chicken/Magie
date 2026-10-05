#pragma once
#include <stdint.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
typedef enum {
    APP_PERF_CALLBACK, APP_PERF_DRAW, APP_PERF_CACHE_COPY, APP_PERF_DIAGNOSTIC_COPY,
    APP_PERF_PUBLISH_WAIT, APP_PERF_READY_WAIT, APP_PERF_NATIVE_STRIP, APP_PERF_ACQUIRE_WAIT,
    APP_PERF_DIRECT_RASTER,APP_PERF_DIRECT_TRANSFER,
    APP_PERF_DIRECT_CORE,APP_PERF_DIRECT_HUD,APP_PERF_DIRECT_PACK,
    APP_PERF_TIMING_COUNT
} app_perf_timing_t;
typedef enum { APP_PERF_PUBLISH, APP_PERF_ACQUIRE, APP_PERF_SUPERSEDE,
               APP_PERF_SCRATCH_INTERNAL, APP_PERF_SCRATCH_PSRAM, APP_PERF_SCRATCH_DIRECT, APP_PERF_SCRATCH_INTERNAL_16, APP_PERF_SCRATCH_INTERNAL_8 } app_perf_count_t;
#if CONFIG_TINYRT_PERFORMANCE
void app_perf_init(void);
int64_t app_perf_now(void);
void app_perf_sample(app_perf_timing_t kind,int64_t started,uint32_t bytes);
void app_perf_count(app_perf_count_t kind,uint32_t bytes);
#else
static inline void app_perf_init(void) {}
static inline int64_t app_perf_now(void) { return 0; }
static inline void app_perf_sample(app_perf_timing_t k,int64_t s,uint32_t b) {(void)k;(void)s;(void)b;}
static inline void app_perf_count(app_perf_count_t k,uint32_t b) {(void)k;(void)b;}
#endif
