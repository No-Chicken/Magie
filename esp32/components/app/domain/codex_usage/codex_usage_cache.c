#include "codex_usage_cache.h"

#include <stddef.h>
#include <string.h>

static bool epoch_is_valid(const char epoch[CODEX_AUTH_EPOCH_CAPACITY])
{
    if (epoch == NULL) {
        return false;
    }
    for (size_t index = 0U; index < CODEX_AUTH_EPOCH_CAPACITY - 1U; ++index) {
        const char value = epoch[index];
        if (!((value >= '0' && value <= '9') ||
              (value >= 'a' && value <= 'f'))) {
            return false;
        }
    }
    return epoch[CODEX_AUTH_EPOCH_CAPACITY - 1U] == '\0';
}

void codex_usage_cache_init(codex_usage_cache_t *cache)
{
    if (cache != NULL) {
        memset(cache, 0, sizeof(*cache));
    }
}

void codex_usage_cache_clear(codex_usage_cache_t *cache)
{
    codex_usage_cache_init(cache);
}

bool codex_usage_cache_replace(codex_usage_cache_t *cache,
                               const codex_usage_snapshot_t *snapshot)
{
    if (cache == NULL || snapshot == NULL ||
        (snapshot->status != CODEX_USAGE_STATUS_READY &&
         snapshot->status != CODEX_USAGE_STATUS_PARTIAL) ||
        !epoch_is_valid(snapshot->auth_epoch)) {
        return false;
    }
    codex_usage_cache_t replacement = {
        .valid = true,
        .snapshot = *snapshot,
    };
    memcpy(replacement.auth_epoch, snapshot->auth_epoch,
           sizeof(replacement.auth_epoch));
    *cache = replacement;
    return true;
}

bool codex_usage_cache_has_data(const codex_usage_cache_t *cache)
{
    return cache != NULL && cache->valid;
}

const char *codex_usage_cache_epoch(const codex_usage_cache_t *cache)
{
    return codex_usage_cache_has_data(cache) ? cache->auth_epoch : "";
}

const codex_usage_snapshot_t *codex_usage_cache_snapshot(
    const codex_usage_cache_t *cache)
{
    return codex_usage_cache_has_data(cache) ? &cache->snapshot : NULL;
}
