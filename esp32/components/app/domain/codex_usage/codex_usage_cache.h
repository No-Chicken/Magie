#pragma once

#include <stdbool.h>
#include "codex_usage_model.h"

typedef struct {
    bool valid;
    char auth_epoch[CODEX_AUTH_EPOCH_CAPACITY];
    codex_usage_snapshot_t snapshot;
} codex_usage_cache_t;

void codex_usage_cache_init(codex_usage_cache_t *cache);
void codex_usage_cache_clear(codex_usage_cache_t *cache);
bool codex_usage_cache_replace(codex_usage_cache_t *cache,
                               const codex_usage_snapshot_t *snapshot);
bool codex_usage_cache_has_data(const codex_usage_cache_t *cache);
const char *codex_usage_cache_epoch(const codex_usage_cache_t *cache);
const codex_usage_snapshot_t *codex_usage_cache_snapshot(
    const codex_usage_cache_t *cache);
