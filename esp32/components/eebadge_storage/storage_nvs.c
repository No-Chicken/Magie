#include "eebadge/storage.h"
#include "eebadge/storage_nvs_migration.h"

#include <string.h>

#ifdef ESP_PLATFORM
#ifndef EEBADGE_STORAGE_NVS_HOST_TEST
#include "nvs.h"
#endif

static bool bounded_nvs_name(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return false;
    }
    for (size_t index = 0U;
         index <= EEBADGE_PERSISTED_KEY_MAX_CHARS; ++index) {
        if (text[index] == '\0') {
            return true;
        }
    }
    return false;
}

static bool nvs_context_is_open(const void *ctx)
{
    return ctx != NULL &&
           ((const eebadge_nvs_context_t *)ctx)->handle != NULL;
}

static bool kv_migration_ready(const eebadge_kv_store_t *kv)
{
    return kv != NULL && kv->probe != NULL && kv->get != NULL &&
           kv->set != NULL && kv->erase != NULL &&
           kv->commit != NULL && kv->discard_pending != NULL;
}

static bool first_destination_occurrence(
    const eebadge_kv_migration_key_t *keys, size_t index)
{
    for (size_t previous = 0U; previous < index; ++previous) {
        if (keys[previous].destination == keys[index].destination) {
            return false;
        }
    }
    return true;
}

static void discard_migration_destinations(
    const eebadge_kv_migration_key_t *keys, size_t key_count)
{
    for (size_t index = 0U; index < key_count; ++index) {
        if (first_destination_occurrence(keys, index) &&
            kv_migration_ready(keys[index].destination)) {
            (void)keys[index].destination->discard_pending(
                keys[index].destination->ctx);
        }
    }
}

bool eebadge_kv_migrate(
    const eebadge_kv_store_t *legacy,
    const eebadge_kv_migration_key_t *keys, size_t key_count,
    uint8_t *value, uint8_t *readback, size_t capacity)
{
    if (!kv_migration_ready(legacy) || keys == NULL || key_count == 0U ||
        value == NULL || readback == NULL || capacity == 0U) {
        return false;
    }

    bool legacy_present = false;
    for (size_t index = 0U; index < key_count; ++index) {
        const eebadge_kv_store_t *destination = keys[index].destination;
        if (!bounded_nvs_name(keys[index].key) ||
            !kv_migration_ready(destination)) {
            discard_migration_destinations(keys, key_count);
            return false;
        }
        const eebadge_kv_probe_result_t source_probe =
            legacy->probe(legacy->ctx, keys[index].key);
        if (source_probe == EEBADGE_PROBE_ERROR) {
            discard_migration_destinations(keys, key_count);
            return false;
        }
        if (source_probe == EEBADGE_PROBE_ABSENT) {
            continue;
        }
        legacy_present = true;
        size_t length = capacity;
        if (!legacy->get(
                legacy->ctx, keys[index].key, value, &length) ||
            length > capacity) {
            discard_migration_destinations(keys, key_count);
            return false;
        }

        const eebadge_kv_probe_result_t destination_probe =
            destination->probe(destination->ctx, keys[index].key);
        if (destination_probe == EEBADGE_PROBE_ERROR) {
            discard_migration_destinations(keys, key_count);
            return false;
        }
        if (destination_probe == EEBADGE_PROBE_ABSENT &&
            !destination->set(
                destination->ctx, keys[index].key, value, length)) {
            discard_migration_destinations(keys, key_count);
            return false;
        }
        size_t readback_length = capacity;
        if (!destination->get(
                destination->ctx, keys[index].key,
                readback, &readback_length) ||
            readback_length != length ||
            memcmp(readback, value, length) != 0) {
            discard_migration_destinations(keys, key_count);
            return false;
        }
    }

    if (!legacy_present) {
        return true;
    }
    for (size_t index = 0U; index < key_count; ++index) {
        if (first_destination_occurrence(keys, index) &&
            !keys[index].destination->commit(
                keys[index].destination->ctx)) {
            discard_migration_destinations(keys, key_count);
            return false;
        }
    }
    for (size_t index = 0U; index < key_count; ++index) {
        if (!legacy->erase(legacy->ctx, keys[index].key)) {
            (void)legacy->discard_pending(legacy->ctx);
            return false;
        }
    }
    if (!legacy->commit(legacy->ctx)) {
        (void)legacy->discard_pending(legacy->ctx);
        return false;
    }
    return true;
}

static nvs_handle_t handle_of(void *ctx)
{
    return (nvs_handle_t)(uintptr_t)((eebadge_nvs_context_t *)ctx)->handle;
}

static eebadge_kv_probe_result_t nvs_probe_value(
    void *ctx, const char *key)
{
    if (!nvs_context_is_open(ctx) || !bounded_nvs_name(key)) {
        return EEBADGE_PROBE_ERROR;
    }
    size_t length = 0U;
    const esp_err_t result =
        nvs_get_blob(handle_of(ctx), key, NULL, &length);
    if (result == ESP_OK) {
        return EEBADGE_PROBE_PRESENT;
    }
    return result == ESP_ERR_NVS_NOT_FOUND
               ? EEBADGE_PROBE_ABSENT : EEBADGE_PROBE_ERROR;
}

static bool nvs_get_value(
    void *ctx, const char *key, void *value, size_t *length)
{
    if (!nvs_context_is_open(ctx) ||
        !bounded_nvs_name(key) || length == NULL) {
        return false;
    }
    return nvs_get_blob(handle_of(ctx), key, value, length) == ESP_OK;
}

static bool nvs_set_value(
    void *ctx, const char *key, const void *value, size_t length)
{
    if (!nvs_context_is_open(ctx) ||
        !bounded_nvs_name(key) ||
        (value == NULL && length != 0U)) {
        return false;
    }
    return nvs_set_blob(handle_of(ctx), key, value, length) == ESP_OK;
}

static bool nvs_erase_value(void *ctx, const char *key)
{
    if (!nvs_context_is_open(ctx) || !bounded_nvs_name(key)) {
        return false;
    }
    const esp_err_t result = nvs_erase_key(handle_of(ctx), key);
    return result == ESP_OK || result == ESP_ERR_NVS_NOT_FOUND;
}

static bool nvs_commit_value(void *ctx)
{
    if (!nvs_context_is_open(ctx)) {
        return false;
    }
    return nvs_commit(handle_of(ctx)) == ESP_OK;
}

static bool nvs_discard_pending(void *ctx)
{
    eebadge_nvs_context_t *context = ctx;
    if (context == NULL ||
        !bounded_nvs_name(context->namespace_name)) {
        return false;
    }
    if (context->handle != NULL) {
        nvs_close(handle_of(context));
        context->handle = NULL;
    }
    nvs_handle_t handle = 0;
    if (nvs_open(
            context->namespace_name, NVS_READWRITE,
            &handle) != ESP_OK) {
        return false;
    }
    context->handle = (void *)(uintptr_t)handle;
    return true;
}

bool eebadge_nvs_open(eebadge_nvs_context_t *context, const char *name)
{
    if (context == NULL) {
        return false;
    }
    context->handle = NULL;
    memset(context->namespace_name, 0, sizeof(context->namespace_name));
    if (!bounded_nvs_name(name)) {
        return false;
    }
    nvs_handle_t handle = 0;
    if (nvs_open(name, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    context->handle = (void *)(uintptr_t)handle;
    memcpy(context->namespace_name, name, strlen(name) + 1U);
    return true;
}

void eebadge_nvs_close(eebadge_nvs_context_t *context)
{
    if (context != NULL && context->handle != NULL) {
        nvs_close(handle_of(context));
        context->handle = NULL;
    }
    if (context != NULL) {
        memset(
            context->namespace_name, 0,
            sizeof(context->namespace_name));
    }
}

eebadge_kv_store_t eebadge_nvs_kv_store(eebadge_nvs_context_t *context)
{
    return (eebadge_kv_store_t){
        .probe = nvs_probe_value,
        .get = nvs_get_value,
        .set = nvs_set_value,
        .erase = nvs_erase_value,
        .commit = nvs_commit_value,
        .discard_pending = nvs_discard_pending,
        .ctx = context,
    };
}
#endif
