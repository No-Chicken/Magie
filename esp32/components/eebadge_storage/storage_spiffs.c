#include "eebadge/storage.h"

#include <ctype.h>
#include <string.h>

bool eebadge_storage_key_is_valid(const char *key)
{
    if (key == NULL || key[0] == '\0') {
        return false;
    }
    const size_t length = strlen(key);
    if (length > EEBADGE_STORAGE_KEY_MAX_BYTES ||
        strcmp(key, ".") == 0 || strstr(key, "..") != NULL) {
        return false;
    }
    if (length >= 2U && isalpha((unsigned char)key[0]) && key[1] == ':') {
        return false;
    }
    for (size_t index = 0U; index < length; ++index) {
        const unsigned char byte = (unsigned char)key[index];
        if (byte == '/' || byte == '\\' || byte < 0x20U || byte == 0x7fU) {
            return false;
        }
    }
    return true;
}

bool eebadge_blob_open_staging(
    const eebadge_blob_store_t *store, const char *key, uint32_t size)
{
    return eebadge_storage_key_is_valid(key) && store != NULL &&
           store->open_staging != NULL &&
           store->open_staging(store->ctx, key, size);
}

bool eebadge_blob_append(
    const eebadge_blob_store_t *store, const char *key, uint32_t offset,
    const uint8_t *bytes, size_t length)
{
    return eebadge_storage_key_is_valid(key) && store != NULL &&
           store->append != NULL && (bytes != NULL || length == 0U) &&
           store->append(store->ctx, key, offset, bytes, length);
}

bool eebadge_blob_read(
    const eebadge_blob_store_t *store, const char *key, uint32_t offset,
    uint8_t *bytes, size_t length)
{
    return eebadge_storage_key_is_valid(key) && store != NULL &&
           store->read != NULL && (bytes != NULL || length == 0U) &&
           store->read(store->ctx, key, offset, bytes, length);
}

bool eebadge_blob_sync(
    const eebadge_blob_store_t *store, const char *key)
{
    return eebadge_storage_key_is_valid(key) && store != NULL &&
           store->sync != NULL && store->sync(store->ctx, key);
}

bool eebadge_blob_rename(
    const eebadge_blob_store_t *store, const char *from, const char *to)
{
    return eebadge_storage_key_is_valid(from) &&
           eebadge_storage_key_is_valid(to) && store != NULL &&
           store->rename != NULL && store->rename(store->ctx, from, to);
}

bool eebadge_blob_remove(
    const eebadge_blob_store_t *store, const char *key)
{
    return eebadge_storage_key_is_valid(key) && store != NULL &&
           store->remove != NULL && store->remove(store->ctx, key);
}

#ifdef ESP_PLATFORM
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_spiffs.h"

static bool make_path(
    const eebadge_spiffs_context_t *context, const char *key,
    char *path, size_t capacity)
{
    const int written = snprintf(path, capacity, "%s/%s", context->base_path, key);
    return written > 0 && (size_t)written < capacity;
}

static bool spiffs_open(void *ctx, const char *key, uint32_t size)
{
    (void)size;
    char path[128];
    if (!make_path(ctx, key, path, sizeof(path))) {
        return false;
    }
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        return false;
    }
    return fclose(file) == 0;
}

static bool spiffs_append(void *ctx, const char *key, uint32_t offset,
                          const uint8_t *bytes, size_t length)
{
    char path[128];
    if (!make_path(ctx, key, path, sizeof(path))) {
        return false;
    }
    FILE *file = fopen(path, "r+b");
    if (file == NULL || fseek(file, (long)offset, SEEK_SET) != 0) {
        if (file != NULL) {
            fclose(file);
        }
        return false;
    }
    const bool ok = fwrite(bytes, 1U, length, file) == length;
    return fclose(file) == 0 && ok;
}

static bool spiffs_read(void *ctx, const char *key, uint32_t offset,
                        uint8_t *bytes, size_t length)
{
    char path[128];
    if (!make_path(ctx, key, path, sizeof(path))) {
        return false;
    }
    FILE *file = fopen(path, "rb");
    if (file == NULL || fseek(file, (long)offset, SEEK_SET) != 0) {
        if (file != NULL) {
            fclose(file);
        }
        return false;
    }
    const bool ok = fread(bytes, 1U, length, file) == length;
    fclose(file);
    return ok;
}

static bool spiffs_sync(void *ctx, const char *key)
{
    char path[128];
    if (!make_path(ctx, key, path, sizeof(path))) {
        return false;
    }
    FILE *file = fopen(path, "r+b");
    if (file == NULL) {
        return false;
    }
    const bool ok = fflush(file) == 0 && fsync(fileno(file)) == 0;
    fclose(file);
    return ok;
}

static bool spiffs_rename(void *ctx, const char *from, const char *to)
{
    char source[128];
    char target[128];
    return make_path(ctx, from, source, sizeof(source)) &&
           make_path(ctx, to, target, sizeof(target)) &&
           rename(source, target) == 0;
}

static bool spiffs_remove(void *ctx, const char *key)
{
    char path[128];
    return make_path(ctx, key, path, sizeof(path)) &&
           (unlink(path) == 0 || access(path, F_OK) != 0);
}

bool eebadge_spiffs_mount(
    eebadge_spiffs_context_t *context, const char *base_path,
    const char *partition_label)
{
    if (context == NULL || base_path == NULL) {
        return false;
    }
    const esp_vfs_spiffs_conf_t config = {
        .base_path = base_path,
        .partition_label = partition_label,
        .max_files = 8,
        .format_if_mount_failed = false,
    };
    if (esp_vfs_spiffs_register(&config) != ESP_OK) {
        return false;
    }
    context->base_path = base_path;
    return true;
}

eebadge_blob_store_t eebadge_spiffs_blob_store(
    eebadge_spiffs_context_t *context)
{
    return (eebadge_blob_store_t){
        .open_staging = spiffs_open,
        .append = spiffs_append,
        .read = spiffs_read,
        .sync = spiffs_sync,
        .rename = spiffs_rename,
        .remove = spiffs_remove,
        .ctx = context,
    };
}
#endif
