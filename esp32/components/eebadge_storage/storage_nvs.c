#include "eebadge/storage.h"

#ifdef ESP_PLATFORM
#include "nvs.h"

static nvs_handle_t handle_of(void *ctx)
{
    return (nvs_handle_t)(uintptr_t)((eebadge_nvs_context_t *)ctx)->handle;
}

static bool nvs_get_value(
    void *ctx, const char *key, void *value, size_t *length)
{
    return nvs_get_blob(handle_of(ctx), key, value, length) == ESP_OK;
}

static bool nvs_set_value(
    void *ctx, const char *key, const void *value, size_t length)
{
    return nvs_set_blob(handle_of(ctx), key, value, length) == ESP_OK;
}

static bool nvs_erase_value(void *ctx, const char *key)
{
    const esp_err_t result = nvs_erase_key(handle_of(ctx), key);
    return result == ESP_OK || result == ESP_ERR_NVS_NOT_FOUND;
}

static bool nvs_commit_value(void *ctx)
{
    return nvs_commit(handle_of(ctx)) == ESP_OK;
}

bool eebadge_nvs_open(eebadge_nvs_context_t *context, const char *name)
{
    if (context == NULL || name == NULL) {
        return false;
    }
    nvs_handle_t handle = 0;
    if (nvs_open(name, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    context->handle = (void *)(uintptr_t)handle;
    return true;
}

void eebadge_nvs_close(eebadge_nvs_context_t *context)
{
    if (context != NULL && context->handle != NULL) {
        nvs_close(handle_of(context));
        context->handle = NULL;
    }
}

eebadge_kv_store_t eebadge_nvs_kv_store(eebadge_nvs_context_t *context)
{
    return (eebadge_kv_store_t){
        .get = nvs_get_value,
        .set = nvs_set_value,
        .erase = nvs_erase_value,
        .commit = nvs_commit_value,
        .ctx = context,
    };
}
#endif
