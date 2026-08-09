#include "eebadge/storage.h"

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

static nvs_handle_t handle_of(void *ctx)
{
    return (nvs_handle_t)(uintptr_t)((eebadge_nvs_context_t *)ctx)->handle;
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

static eebadge_kv_probe_result_t nvs_probe_value(
    void *ctx, const char *key, size_t *length)
{
    if (length == NULL) {
        return EEBADGE_KV_PROBE_ERROR;
    }
    *length = 0U;
    if (!nvs_context_is_open(ctx) || !bounded_nvs_name(key)) {
        return EEBADGE_KV_PROBE_ERROR;
    }
    size_t required_length = 0U;
    const esp_err_t result = nvs_get_blob(
        handle_of(ctx), key, NULL, &required_length);
    if (result == ESP_OK) {
        *length = required_length;
        return EEBADGE_KV_PROBE_PRESENT;
    }
    if (result == ESP_ERR_NVS_NOT_FOUND) {
        return EEBADGE_KV_PROBE_ABSENT;
    }
    return EEBADGE_KV_PROBE_ERROR;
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
        .get = nvs_get_value,
        .set = nvs_set_value,
        .erase = nvs_erase_value,
        .commit = nvs_commit_value,
        .discard_pending = nvs_discard_pending,
        .ctx = context,
        .probe = nvs_probe_value,
    };
}
#endif
