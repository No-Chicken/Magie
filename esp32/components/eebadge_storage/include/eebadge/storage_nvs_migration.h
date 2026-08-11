#pragma once

#include "eebadge/storage.h"

#ifdef ESP_PLATFORM
typedef struct {
    const char *key;
    const eebadge_kv_store_t *destination;
} eebadge_kv_migration_key_t;

bool eebadge_kv_migrate(
    const eebadge_kv_store_t *legacy,
    const eebadge_kv_migration_key_t *keys, size_t key_count,
    uint8_t *value, uint8_t *readback, size_t capacity);
#endif
