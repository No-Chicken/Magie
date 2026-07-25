#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "weather_model.h"

#define WEATHER_CACHE_TTL_MS UINT64_C(1800000)

typedef struct {
    bool valid;
    uint64_t fetched_at_ms;
    weather_snapshot_t snapshot;
} weather_cache_t;

void weather_cache_init(weather_cache_t *cache);
bool weather_cache_store(weather_cache_t *cache,
                         const weather_snapshot_t *snapshot,
                         uint64_t fetched_at_ms);
bool weather_cache_has_data(const weather_cache_t *cache);
bool weather_cache_is_fresh(const weather_cache_t *cache, uint64_t now_ms);
const weather_snapshot_t *weather_cache_snapshot(const weather_cache_t *cache);
