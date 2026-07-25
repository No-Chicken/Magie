#include "weather_cache.h"

#include <stddef.h>
#include <string.h>

void weather_cache_init(weather_cache_t *cache)
{
    if (cache != NULL) {
        memset(cache, 0, sizeof(*cache));
    }
}

bool weather_cache_store(weather_cache_t *cache,
                         const weather_snapshot_t *snapshot,
                         uint64_t fetched_at_ms)
{
    if (cache == NULL || snapshot == NULL) {
        return false;
    }
    weather_cache_t replacement = {
        .valid = true,
        .fetched_at_ms = fetched_at_ms,
        .snapshot = *snapshot,
    };
    *cache = replacement;
    return true;
}

bool weather_cache_has_data(const weather_cache_t *cache)
{
    return cache != NULL && cache->valid;
}

bool weather_cache_is_fresh(const weather_cache_t *cache, uint64_t now_ms)
{
    return weather_cache_has_data(cache) &&
           now_ms >= cache->fetched_at_ms &&
           now_ms - cache->fetched_at_ms < WEATHER_CACHE_TTL_MS;
}

const weather_snapshot_t *weather_cache_snapshot(const weather_cache_t *cache)
{
    return weather_cache_has_data(cache) ? &cache->snapshot : NULL;
}
