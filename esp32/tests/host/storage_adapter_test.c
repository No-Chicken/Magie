#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <io.h>

#define ESP_PLATFORM 1
#include "eebadge/storage.h"
#include "eebadge/storage_nvs_migration.h"

typedef uintptr_t nvs_handle_t;
typedef int esp_err_t;

enum {
    ESP_OK = 0,
    ESP_FAIL = -1,
    ESP_ERR_NVS_NOT_FOUND = -2,
    NVS_READWRITE = 1,
};

typedef struct {
    uint8_t persisted;
    uint8_t working;
    bool persisted_present;
    bool working_present;
    bool fail_next_open;
    esp_err_t next_get_result;
    size_t open_calls;
    size_t close_calls;
    size_t commit_calls;
    size_t invalid_handle_calls;
    char last_namespace[EEBADGE_PERSISTED_KEY_MAX_CHARS + 1U];
} fake_nvs_state_t;

static fake_nvs_state_t g_fake_nvs;

static esp_err_t nvs_open(
    const char *name, int mode, nvs_handle_t *handle)
{
    assert(mode == NVS_READWRITE);
    g_fake_nvs.open_calls++;
    if (g_fake_nvs.fail_next_open) {
        g_fake_nvs.fail_next_open = false;
        *handle = 0U;
        return ESP_FAIL;
    }
    assert(strlen(name) <= EEBADGE_PERSISTED_KEY_MAX_CHARS);
    memcpy(
        g_fake_nvs.last_namespace, name,
        strlen(name) + 1U);
    g_fake_nvs.working = g_fake_nvs.persisted;
    g_fake_nvs.working_present = g_fake_nvs.persisted_present;
    *handle = (nvs_handle_t)1U;
    return ESP_OK;
}

static void nvs_close(nvs_handle_t handle)
{
    if (handle == 0U) {
        g_fake_nvs.invalid_handle_calls++;
        return;
    }
    g_fake_nvs.close_calls++;
}

static bool fake_nvs_handle_valid(nvs_handle_t handle)
{
    if (handle != 0U) {
        return true;
    }
    g_fake_nvs.invalid_handle_calls++;
    return false;
}

static esp_err_t nvs_get_blob(
    nvs_handle_t handle, const char *key, void *value, size_t *length)
{
    (void)key;
    if (g_fake_nvs.next_get_result != ESP_OK) {
        const esp_err_t result = g_fake_nvs.next_get_result;
        g_fake_nvs.next_get_result = ESP_OK;
        return result;
    }
    if (!fake_nvs_handle_valid(handle) || length == NULL ||
        !g_fake_nvs.working_present) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (value == NULL) {
        *length = 1U;
        return ESP_OK;
    }
    if (*length < 1U) {
        *length = 1U;
        return ESP_FAIL;
    }
    *(uint8_t *)value = g_fake_nvs.working;
    *length = 1U;
    return ESP_OK;
}

static esp_err_t nvs_set_blob(
    nvs_handle_t handle, const char *key,
    const void *value, size_t length)
{
    (void)key;
    if (!fake_nvs_handle_valid(handle) ||
        value == NULL || length != 1U) {
        return ESP_FAIL;
    }
    g_fake_nvs.working = *(const uint8_t *)value;
    g_fake_nvs.working_present = true;
    return ESP_OK;
}

static esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key)
{
    (void)key;
    if (!fake_nvs_handle_valid(handle)) {
        return ESP_FAIL;
    }
    if (!g_fake_nvs.working_present) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    g_fake_nvs.working_present = false;
    return ESP_OK;
}

static esp_err_t nvs_commit(nvs_handle_t handle)
{
    if (!fake_nvs_handle_valid(handle)) {
        return ESP_FAIL;
    }
    g_fake_nvs.commit_calls++;
    g_fake_nvs.persisted = g_fake_nvs.working;
    g_fake_nvs.persisted_present = g_fake_nvs.working_present;
    return ESP_OK;
}

#define EEBADGE_STORAGE_NVS_HOST_TEST 1
#include "../../components/eebadge_storage/storage_nvs.c"

#ifndef EEBADGE_STORAGE_PUBLISH_COPY_CHUNK_BYTES
#define EEBADGE_STORAGE_PUBLISH_COPY_CHUNK_BYTES 4096U
#endif

_Static_assert(
    EEBADGE_STORAGE_PUBLISH_COPY_CHUNK_BYTES == 512U,
    "immutable publication copy chunk must be exactly 512 bytes");
_Static_assert(
    EEBADGE_PERSISTED_KEY_MAX_CHARS == 15U,
    "host and ESP-IDF NVS key limits must match");
_Static_assert(
    sizeof(((eebadge_nvs_context_t *)0)->namespace_name) ==
        EEBADGE_PERSISTED_KEY_MAX_CHARS + 1U,
    "NVS context must retain one legal namespace");

typedef struct {
    size_t discard_calls;
} discard_probe_t;

static bool probe_discard_pending(void *ctx)
{
    discard_probe_t *probe = ctx;
    probe->discard_calls++;
    return true;
}

static void test_kv_store_copies_share_discard_context(void)
{
    discard_probe_t probe = {0};
    const eebadge_kv_store_t first = {
        .discard_pending = probe_discard_pending,
        .ctx = &probe,
    };
    const eebadge_kv_store_t second = first;
    assert(first.discard_pending(first.ctx));
    assert(second.discard_pending(second.ctx));
    assert(probe.discard_calls == 2U);
}

static void test_nvs_discard_reopens_namespace_for_all_store_copies(void)
{
    memset(&g_fake_nvs, 0, sizeof(g_fake_nvs));
    eebadge_nvs_context_t context = {0};
    assert(eebadge_nvs_open(&context, "wallpapers"));
    eebadge_kv_store_t first = eebadge_nvs_kv_store(&context);
    eebadge_kv_store_t second = first;
    assert(first.discard_pending != NULL);

    const uint8_t pending = 1U;
    assert(first.set(first.ctx, "pending", &pending, sizeof(pending)));
    assert(first.discard_pending(first.ctx));
    assert(g_fake_nvs.close_calls == 1U);
    assert(g_fake_nvs.open_calls == 2U);
    assert(strcmp(g_fake_nvs.last_namespace, "wallpapers") == 0);

    uint8_t actual = 0U;
    size_t length = sizeof(actual);
    assert(!second.get(
        second.ctx, "pending", &actual, &length));
    const uint8_t committed = 2U;
    assert(second.set(
        second.ctx, "pending", &committed, sizeof(committed)));
    assert(second.commit(second.ctx));
    length = sizeof(actual);
    assert(first.get(first.ctx, "pending", &actual, &length));
    assert(actual == committed);
    eebadge_nvs_close(&context);
}

static void test_nvs_failed_reopen_stays_closed_and_callbacks_fail_safe(void)
{
    memset(&g_fake_nvs, 0, sizeof(g_fake_nvs));
    eebadge_nvs_context_t context = {0};
    assert(eebadge_nvs_open(&context, "wallpapers"));
    const eebadge_kv_store_t store =
        eebadge_nvs_kv_store(&context);
    const uint8_t pending = 1U;
    assert(store.set(
        store.ctx, "pending", &pending, sizeof(pending)));

    g_fake_nvs.fail_next_open = true;
    assert(!store.discard_pending(store.ctx));
    assert(context.handle == NULL);
    assert(strcmp(context.namespace_name, "wallpapers") == 0);
    const size_t invalid_before = g_fake_nvs.invalid_handle_calls;
    uint8_t actual = 0U;
    size_t length = sizeof(actual);
    assert(!store.get(
        store.ctx, "pending", &actual, &length));
    assert(!store.set(
        store.ctx, "pending", &pending, sizeof(pending)));
    assert(!store.erase(store.ctx, "pending"));
    assert(!store.commit(store.ctx));
    assert(g_fake_nvs.invalid_handle_calls == invalid_before);

    assert(store.discard_pending(store.ctx));
    assert(context.handle != NULL);
    length = sizeof(actual);
    assert(!store.get(
        store.ctx, "pending", &actual, &length));
    eebadge_nvs_close(&context);
}

static void test_nvs_rejects_overlong_namespace_and_keys(void)
{
    memset(&g_fake_nvs, 0, sizeof(g_fake_nvs));
    eebadge_nvs_context_t context = {0};
    assert(!eebadge_nvs_open(
        &context, "1234567890123456"));
    assert(context.handle == NULL);

    assert(eebadge_nvs_open(&context, "123456789012345"));
    const eebadge_kv_store_t store =
        eebadge_nvs_kv_store(&context);
    const uint8_t value = 1U;
    assert(store.set(
        store.ctx, "123456789012345", &value, sizeof(value)));
    assert(!store.set(
        store.ctx, "1234567890123456", &value, sizeof(value)));
    eebadge_nvs_close(&context);
}

static void test_nvs_probe_distinguishes_present_absent_and_error(void)
{
    memset(&g_fake_nvs, 0, sizeof(g_fake_nvs));
    eebadge_nvs_context_t context = {0};
    assert(eebadge_nvs_open(&context, "wp_auth"));
    const eebadge_kv_store_t store = eebadge_nvs_kv_store(&context);

    assert(store.probe(store.ctx, "owner") == EEBADGE_PROBE_ABSENT);
    const uint8_t owner = 0x5aU;
    assert(store.set(store.ctx, "owner", &owner, sizeof(owner)));
    assert(store.commit(store.ctx));
    assert(store.probe(store.ctx, "owner") == EEBADGE_PROBE_PRESENT);

    g_fake_nvs.next_get_result = ESP_FAIL;
    assert(store.probe(store.ctx, "owner") == EEBADGE_PROBE_ERROR);
    eebadge_nvs_close(&context);
}

typedef struct {
    struct {
        char key[EEBADGE_PERSISTED_KEY_MAX_CHARS + 1U];
        uint8_t value;
        bool present;
    } persisted[3], working[3];
    bool fail_probe;
    bool fail_get;
    bool fail_set;
    bool fail_commit;
    size_t commit_calls;
    size_t discard_calls;
} migration_kv_t;

static int migration_find(
    migration_kv_t *kv, const char *key, bool create)
{
    for (int index = 0; index < 3; ++index) {
        if (kv->working[index].present &&
            strcmp(kv->working[index].key, key) == 0) {
            return index;
        }
    }
    if (create) {
        for (int index = 0; index < 3; ++index) {
            if (!kv->working[index].present) {
                strcpy(kv->working[index].key, key);
                kv->working[index].present = true;
                return index;
            }
        }
    }
    return -1;
}

static eebadge_kv_probe_result_t migration_probe(
    void *ctx, const char *key)
{
    migration_kv_t *kv = ctx;
    if (kv->fail_probe) {
        return EEBADGE_PROBE_ERROR;
    }
    return migration_find(kv, key, false) >= 0
               ? EEBADGE_PROBE_PRESENT : EEBADGE_PROBE_ABSENT;
}

static bool migration_get(
    void *ctx, const char *key, void *value, size_t *length)
{
    migration_kv_t *kv = ctx;
    const int index = migration_find(kv, key, false);
    if (kv->fail_get || index < 0 || value == NULL || length == NULL ||
        *length < 1U) {
        return false;
    }
    *(uint8_t *)value = kv->working[index].value;
    *length = 1U;
    return true;
}

static bool migration_set(
    void *ctx, const char *key, const void *value, size_t length)
{
    migration_kv_t *kv = ctx;
    if (kv->fail_set) {
        return false;
    }
    const int index = migration_find(kv, key, true);
    if (index < 0 || value == NULL || length != 1U) {
        return false;
    }
    kv->working[index].value = *(const uint8_t *)value;
    return true;
}

static bool migration_erase(void *ctx, const char *key)
{
    migration_kv_t *kv = ctx;
    const int index = migration_find(kv, key, false);
    if (index >= 0) {
        memset(&kv->working[index], 0, sizeof(kv->working[index]));
    }
    return true;
}

static bool migration_commit(void *ctx)
{
    migration_kv_t *kv = ctx;
    kv->commit_calls++;
    if (kv->fail_commit) {
        return false;
    }
    memcpy(kv->persisted, kv->working, sizeof(kv->persisted));
    return true;
}

static bool migration_discard(void *ctx)
{
    migration_kv_t *kv = ctx;
    kv->discard_calls++;
    memcpy(kv->working, kv->persisted, sizeof(kv->working));
    return true;
}

static eebadge_kv_store_t migration_store(migration_kv_t *kv)
{
    return (eebadge_kv_store_t){
        .probe = migration_probe,
        .get = migration_get,
        .set = migration_set,
        .erase = migration_erase,
        .commit = migration_commit,
        .discard_pending = migration_discard,
        .ctx = kv,
    };
}

static void migration_seed(
    migration_kv_t *kv, const char *key, uint8_t value)
{
    const int index = migration_find(kv, key, true);
    assert(index >= 0);
    kv->working[index].value = value;
    assert(migration_commit(kv));
    kv->commit_calls = 0U;
}

static void test_kv_migration_commits_new_domains_before_legacy_delete(void)
{
    migration_kv_t legacy = {0};
    migration_kv_t repo = {0};
    migration_kv_t auth = {0};
    migration_seed(&legacy, "wp_manifest_0", 0x11U);
    migration_seed(&legacy, "wp_owner_v1", 0x22U);
    eebadge_kv_store_t legacy_store = migration_store(&legacy);
    eebadge_kv_store_t repo_store = migration_store(&repo);
    eebadge_kv_store_t auth_store = migration_store(&auth);
    const eebadge_kv_migration_key_t keys[] = {
        {.key = "wp_manifest_0", .destination = &repo_store},
        {.key = "wp_owner_v1", .destination = &auth_store},
    };
    uint8_t value[8];
    uint8_t readback[8];

    assert(eebadge_kv_migrate(
        &legacy_store, keys, 2U,
        value, readback, sizeof(value)));
    assert(migration_probe(&legacy, "wp_manifest_0") == EEBADGE_PROBE_ABSENT);
    assert(migration_probe(&legacy, "wp_owner_v1") == EEBADGE_PROBE_ABSENT);
    assert(migration_probe(&repo, "wp_manifest_0") == EEBADGE_PROBE_PRESENT);
    assert(migration_probe(&auth, "wp_owner_v1") == EEBADGE_PROBE_PRESENT);
    assert(repo.commit_calls == 1U);
    assert(auth.commit_calls == 1U);
    assert(legacy.commit_calls == 1U);
}

static void test_kv_migration_failure_keeps_legacy_and_retry_is_idempotent(void)
{
    migration_kv_t legacy = {0};
    migration_kv_t repo = {0};
    migration_kv_t auth = {.fail_commit = true};
    migration_seed(&legacy, "wp_manifest_0", 0x31U);
    migration_seed(&legacy, "wp_owner_v1", 0x42U);
    eebadge_kv_store_t legacy_store = migration_store(&legacy);
    eebadge_kv_store_t repo_store = migration_store(&repo);
    eebadge_kv_store_t auth_store = migration_store(&auth);
    const eebadge_kv_migration_key_t keys[] = {
        {.key = "wp_manifest_0", .destination = &repo_store},
        {.key = "wp_owner_v1", .destination = &auth_store},
    };
    uint8_t value[8];
    uint8_t readback[8];

    assert(!eebadge_kv_migrate(
        &legacy_store, keys, 2U,
        value, readback, sizeof(value)));
    assert(migration_probe(&legacy, "wp_manifest_0") == EEBADGE_PROBE_PRESENT);
    assert(migration_probe(&legacy, "wp_owner_v1") == EEBADGE_PROBE_PRESENT);

    auth.fail_commit = false;
    assert(eebadge_kv_migrate(
        &legacy_store, keys, 2U,
        value, readback, sizeof(value)));
    assert(migration_probe(&legacy, "wp_manifest_0") == EEBADGE_PROBE_ABSENT);
    assert(migration_probe(&legacy, "wp_owner_v1") == EEBADGE_PROBE_ABSENT);
}

static void test_kv_migration_readback_failure_keeps_legacy_and_retries(void)
{
    migration_kv_t legacy = {0};
    migration_kv_t repo = {0};
    migration_kv_t auth = {.fail_get = true};
    migration_seed(&legacy, "wp_manifest_0", 0x51U);
    migration_seed(&legacy, "wp_owner_v1", 0x62U);
    eebadge_kv_store_t legacy_store = migration_store(&legacy);
    eebadge_kv_store_t repo_store = migration_store(&repo);
    eebadge_kv_store_t auth_store = migration_store(&auth);
    const eebadge_kv_migration_key_t keys[] = {
        {.key = "wp_manifest_0", .destination = &repo_store},
        {.key = "wp_owner_v1", .destination = &auth_store},
    };
    uint8_t value[8];
    uint8_t readback[8];

    assert(!eebadge_kv_migrate(
        &legacy_store, keys, 2U,
        value, readback, sizeof(value)));
    assert(migration_probe(&legacy, "wp_manifest_0") == EEBADGE_PROBE_PRESENT);
    assert(migration_probe(&legacy, "wp_owner_v1") == EEBADGE_PROBE_PRESENT);
    assert(migration_probe(&repo, "wp_manifest_0") == EEBADGE_PROBE_ABSENT);
    assert(migration_probe(&auth, "wp_owner_v1") == EEBADGE_PROBE_ABSENT);
    assert(repo.discard_calls == 1U);
    assert(auth.discard_calls == 1U);

    auth.fail_get = false;
    assert(eebadge_kv_migrate(
        &legacy_store, keys, 2U,
        value, readback, sizeof(value)));
    assert(migration_probe(&legacy, "wp_manifest_0") == EEBADGE_PROBE_ABSENT);
    assert(migration_probe(&legacy, "wp_owner_v1") == EEBADGE_PROBE_ABSENT);
    assert(migration_probe(&repo, "wp_manifest_0") == EEBADGE_PROBE_PRESENT);
    assert(migration_probe(&auth, "wp_owner_v1") == EEBADGE_PROBE_PRESENT);
}

static void test_kv_migration_destination_errors_keep_legacy(void)
{
    migration_kv_t legacy = {0};
    migration_kv_t repo = {.fail_probe = true};
    migration_seed(&legacy, "wp_manifest_0", 0x71U);
    eebadge_kv_store_t legacy_store = migration_store(&legacy);
    eebadge_kv_store_t repo_store = migration_store(&repo);
    const eebadge_kv_migration_key_t keys[] = {
        {.key = "wp_manifest_0", .destination = &repo_store},
    };
    uint8_t value[8];
    uint8_t readback[8];

    assert(!eebadge_kv_migrate(
        &legacy_store, keys, 1U,
        value, readback, sizeof(value)));
    assert(migration_probe(&legacy, "wp_manifest_0") == EEBADGE_PROBE_PRESENT);
    assert(repo.discard_calls == 1U);

    repo.fail_probe = false;
    repo.fail_set = true;
    assert(!eebadge_kv_migrate(
        &legacy_store, keys, 1U,
        value, readback, sizeof(value)));
    assert(migration_probe(&legacy, "wp_manifest_0") == EEBADGE_PROBE_PRESENT);
    assert(repo.discard_calls == 2U);

    repo.fail_set = false;
    assert(eebadge_kv_migrate(
        &legacy_store, keys, 1U,
        value, readback, sizeof(value)));
    assert(migration_probe(&legacy, "wp_manifest_0") == EEBADGE_PROBE_ABSENT);
}

static char g_test_directory[256];

typedef struct {
    char path[MAX_PATH];
    bool reserved_file;
    bool directory;
} temporary_resource_t;

static void cleanup_temporary_resource(temporary_resource_t *resource)
{
    if (resource == NULL || resource->path[0] == '\0') {
        return;
    }
    if (resource->reserved_file) {
        (void)DeleteFileA(resource->path);
        resource->reserved_file = false;
    }
    if (resource->directory) {
        (void)RemoveDirectoryA(resource->path);
        resource->directory = false;
    }
}

static void cleanup_test_directory(void)
{
    static const char *const leaves[] = {
        "adapter_old.bin", "adapter_new.bin", "adapter_sync.bin",
        "adapter_a.bin", "adapter_b.bin", "adapter_target.bin",
        "adapter_failure.bin", "adapter_partial.bin", "bad..leaf",
        "adapter_multichunk.bin", "adapter_multitarget.bin",
        "adapter_stream.bin", "adapter_adopt_source.bin",
        "adapter_adopt_target.bin",
    };
    char path[320];
    for (size_t index = 0U;
         index < sizeof(leaves) / sizeof(leaves[0]); ++index) {
        snprintf(path, sizeof(path), "%s/%s",
                 g_test_directory, leaves[index]);
        (void)DeleteFileA(path);
    }
    snprintf(path, sizeof(path), "%s/adapter_child.dir",
             g_test_directory);
    (void)RemoveDirectoryA(path);
    if (g_test_directory[0] != '\0') {
        (void)RemoveDirectoryA(g_test_directory);
        g_test_directory[0] = '\0';
    }
}

static bool reserve_unique_temporary_path(temporary_resource_t *resource)
{
    char temporary[MAX_PATH];
    memset(resource, 0, sizeof(*resource));
    const DWORD length = GetTempPathA(sizeof(temporary), temporary);
    if (length == 0U || length >= sizeof(temporary)) {
        return false;
    }
    if (GetTempFileNameA(temporary, "ebs", 0U, resource->path) == 0U) {
        cleanup_temporary_resource(resource);
        return false;
    }
    resource->reserved_file = true;
    return true;
}

static bool initialize_test_directory(void)
{
    temporary_resource_t resource;
    if (!reserve_unique_temporary_path(&resource)) {
        return false;
    }
    if (!DeleteFileA(resource.path)) {
        cleanup_temporary_resource(&resource);
        return false;
    }
    resource.reserved_file = false;
    if (!CreateDirectoryA(resource.path, NULL)) {
        cleanup_temporary_resource(&resource);
        return false;
    }
    resource.directory = true;
    const size_t length = strlen(resource.path);
    if (length >= sizeof(g_test_directory)) {
        cleanup_temporary_resource(&resource);
        return false;
    }
    memcpy(g_test_directory, resource.path, length + 1U);
    if (atexit(cleanup_test_directory) != 0) {
        cleanup_temporary_resource(&resource);
        g_test_directory[0] = '\0';
        return false;
    }
    resource.directory = false;
    return true;
}

static void test_temporary_cleanup_helper_is_idempotent_for_each_state(void)
{
    temporary_resource_t resource;
    assert(reserve_unique_temporary_path(&resource));
    char reserved[MAX_PATH];
    memcpy(reserved, resource.path, strlen(resource.path) + 1U);
    cleanup_temporary_resource(&resource);
    cleanup_temporary_resource(&resource);
    assert(GetFileAttributesA(reserved) == INVALID_FILE_ATTRIBUTES);

    assert(reserve_unique_temporary_path(&resource));
    assert(DeleteFileA(resource.path));
    resource.reserved_file = false;
    assert(CreateDirectoryA(resource.path, NULL));
    resource.directory = true;
    char directory[MAX_PATH];
    memcpy(directory, resource.path, strlen(resource.path) + 1U);
    cleanup_temporary_resource(&resource);
    cleanup_temporary_resource(&resource);
    assert(GetFileAttributesA(directory) == INVALID_FILE_ATTRIBUTES);
}

static void make_test_path(const char *key, char path[320])
{
    const int written = snprintf(
        path, 320U, "%s/%s", g_test_directory, key);
    assert(written > 0 && written < 320);
}

static bool physical_leaf_exists(const char *key)
{
    char path[320];
    make_test_path(key, path);
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

static uint64_t physical_leaf_size(const char *key)
{
    char path[320];
    make_test_path(key, path);
    WIN32_FILE_ATTRIBUTE_DATA data;
    assert(GetFileAttributesExA(
        path, GetFileExInfoStandard, &data));
    return ((uint64_t)data.nFileSizeHigh << 32U) |
           (uint64_t)data.nFileSizeLow;
}

static void assert_store_bytes(
    eebadge_blob_store_t *store, const char *key,
    const uint8_t *expected, size_t length)
{
    uint8_t actual[32] = {0};
    assert(length <= sizeof(actual));
    assert(store->read(store->ctx, key, 0U, actual, length));
    assert(memcmp(actual, expected, length) == 0);
}

static void put_store_bytes(
    eebadge_blob_store_t *store, const char *key,
    const uint8_t *bytes, size_t length)
{
    (void)store->remove(store->ctx, key);
    assert(store->open_staging(store->ctx, key, (uint32_t)length));
    assert(store->append(store->ctx, key, 0U, bytes, length));
    assert(store->sync(store->ctx, key));
}

static uint32_t hash_update(
    uint32_t hash, const uint8_t *bytes, size_t length)
{
    for (size_t index = 0U; index < length; ++index) {
        hash ^= bytes[index];
        hash *= UINT32_C(16777619);
    }
    return hash;
}

static void assert_store_bytes_chunked(
    eebadge_blob_store_t *store, const char *key,
    const uint8_t *expected, size_t length)
{
    uint8_t actual[EEBADGE_STORAGE_PUBLISH_COPY_CHUNK_BYTES];
    uint32_t expected_hash = UINT32_C(2166136261);
    uint32_t actual_hash = UINT32_C(2166136261);
    size_t offset = 0U;
    while (offset < length) {
        const size_t remaining = length - offset;
        const size_t count =
            remaining < sizeof(actual) ? remaining : sizeof(actual);
        assert(store->read(
            store->ctx, key, (uint32_t)offset, actual, count));
        assert(memcmp(actual, &expected[offset], count) == 0);
        expected_hash = hash_update(
            expected_hash, &expected[offset], count);
        actual_hash = hash_update(actual_hash, actual, count);
        offset += count;
    }
    assert(actual_hash == expected_hash);
}

static void test_direct_callbacks_reject_hostile_keys_without_filesystem_calls(void)
{
    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    static const char *const hostile[] = {
        "", ".", "..", "../x", "x/../y", "a/b", "a\\b",
        "/absolute", "\\absolute", "C:drive", "bad\x01key",
    };
    uint8_t byte = 0U;
    for (size_t index = 0U; index < sizeof(hostile) / sizeof(hostile[0]);
         ++index) {
        const size_t before = context.filesystem_calls;
        assert(!store.open_staging(store.ctx, hostile[index], 1U));
        assert(!store.append(store.ctx, hostile[index], 0U, &byte, 1U));
        assert(!store.read(store.ctx, hostile[index], 0U, &byte, 1U));
        assert(!store.sync(store.ctx, hostile[index]));
        assert(!store.rename(store.ctx, hostile[index], "valid.bin"));
        assert(!store.rename(store.ctx, "valid.bin", hostile[index]));
        assert(!store.remove(store.ctx, hostile[index]));
        assert(context.filesystem_calls == before);
    }
    char unterminated[EEBADGE_STORAGE_KEY_MAX_BYTES + 1U];
    memset(unterminated, 'x', sizeof(unterminated));
    const size_t before = context.filesystem_calls;
    assert(!store.remove(store.ctx, unterminated));
    assert(context.filesystem_calls == before);
}

static void test_immutable_rename_does_not_replace_existing_target(void)
{
    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    static const uint8_t old_bytes[] = {'o', 'l', 'd'};
    static const uint8_t new_bytes[] = {'n', 'e', 'w'};
    put_store_bytes(&store, "adapter_old.bin", old_bytes, sizeof(old_bytes));
    put_store_bytes(&store, "adapter_new.bin", new_bytes, sizeof(new_bytes));
    assert(!store.rename(
        store.ctx, "adapter_new.bin", "adapter_old.bin"));
    assert_store_bytes(
        &store, "adapter_old.bin", old_bytes, sizeof(old_bytes));
    assert_store_bytes(
        &store, "adapter_new.bin", new_bytes, sizeof(new_bytes));
    assert(store.remove(store.ctx, "adapter_old.bin"));
    assert(store.remove(store.ctx, "adapter_new.bin"));
}

static void test_competing_contexts_publish_exactly_one_target(void)
{
    eebadge_directory_context_t first_context;
    eebadge_directory_context_t second_context;
    assert(eebadge_directory_context_init(
        &first_context, g_test_directory));
    assert(eebadge_directory_context_init(
        &second_context, g_test_directory));
    eebadge_blob_store_t first =
        eebadge_directory_blob_store(&first_context);
    eebadge_blob_store_t second =
        eebadge_directory_blob_store(&second_context);
    static const uint8_t first_bytes[] = {'o', 'n', 'e'};
    static const uint8_t second_bytes[] = {'t', 'w', 'o'};
    put_store_bytes(
        &first, "adapter_a.bin", first_bytes, sizeof(first_bytes));
    put_store_bytes(
        &second, "adapter_b.bin", second_bytes, sizeof(second_bytes));
    (void)first.remove(first.ctx, "adapter_target.bin");

    const bool first_won = first.rename(
        first.ctx, "adapter_a.bin", "adapter_target.bin");
    const bool second_won = second.rename(
        second.ctx, "adapter_b.bin", "adapter_target.bin");
    assert(first_won != second_won);
    assert_store_bytes(
        &first, "adapter_target.bin",
        first_won ? first_bytes : second_bytes, 3U);
    assert(physical_leaf_exists(
        first_won ? "adapter_b.bin" : "adapter_a.bin"));
    assert(!physical_leaf_exists(
        first_won ? "adapter_a.bin" : "adapter_b.bin"));
    assert(first.remove(first.ctx, "adapter_target.bin"));
    assert(first.remove(first.ctx, "adapter_a.bin"));
    assert(first.remove(first.ctx, "adapter_b.bin"));
}

static void test_publish_copies_many_bounded_chunks_exactly(void)
{
    static uint8_t bytes[1537];
    for (size_t index = 0U; index < sizeof(bytes); ++index) {
        bytes[index] = (uint8_t)(index * 37U + 11U);
    }
    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    put_store_bytes(
        &store, "adapter_multichunk.bin", bytes, sizeof(bytes));
    assert(store.remove(store.ctx, "adapter_multitarget.bin"));
    assert(store.rename(
        store.ctx, "adapter_multichunk.bin",
        "adapter_multitarget.bin"));
    assert(!physical_leaf_exists("adapter_multichunk.bin"));
    assert(physical_leaf_size("adapter_multitarget.bin") == sizeof(bytes));
    assert_store_bytes_chunked(
        &store, "adapter_multitarget.bin", bytes, sizeof(bytes));
    assert(store.remove(store.ctx, "adapter_multitarget.bin"));
}

typedef enum {
    PUBLISH_FAIL_COPY,
    PUBLISH_FAIL_SYNC,
    PUBLISH_FAIL_DESTINATION_CLOSE,
    PUBLISH_FAIL_CLEANUP_REMOVE,
    PUBLISH_FAIL_SOURCE_DELETE,
    PUBLISH_FAIL_READ_AFTER_CHUNK,
    PUBLISH_SHORT_WRITE_SUCCESS,
    PUBLISH_SHORT_WRITE_FAILURE,
    PUBLISH_FAIL_SOURCE_CLOSE,
    PUBLISH_ZERO_ERRNO_WRITE,
} publish_failure_t;

typedef struct {
    publish_failure_t failure;
    size_t reads;
    size_t writes;
    size_t syncs;
    size_t closes;
    size_t removes;
} publish_failure_state_t;

static int injected_read(
    void *ctx, int descriptor, void *bytes, unsigned length)
{
    publish_failure_state_t *state = ctx;
    state->reads++;
    if (state->failure == PUBLISH_FAIL_READ_AFTER_CHUNK &&
        state->reads == 2U) {
        return -1;
    }
    return _read(descriptor, bytes, length);
}

static int injected_write(
    void *ctx, int descriptor, const void *bytes, unsigned length)
{
    publish_failure_state_t *state = ctx;
    state->writes++;
    if ((state->failure == PUBLISH_FAIL_COPY ||
         state->failure == PUBLISH_FAIL_CLEANUP_REMOVE) &&
        state->writes == 1U) {
        return -1;
    }
    if (state->failure == PUBLISH_ZERO_ERRNO_WRITE &&
        state->writes == 1U) {
        errno = 0;
        return -1;
    }
    if (state->failure == PUBLISH_SHORT_WRITE_FAILURE &&
        state->writes == 2U) {
        return -1;
    }
    if (state->failure == PUBLISH_SHORT_WRITE_SUCCESS ||
        state->failure == PUBLISH_SHORT_WRITE_FAILURE) {
        const unsigned short_length = length < 73U ? length : 73U;
        return _write(descriptor, bytes, short_length);
    }
    return _write(descriptor, bytes, length);
}

static int injected_sync(void *ctx, int descriptor)
{
    publish_failure_state_t *state = ctx;
    state->syncs++;
    if (state->failure == PUBLISH_FAIL_SYNC) {
        return -1;
    }
    return _commit(descriptor);
}

static int injected_close(void *ctx, int descriptor)
{
    publish_failure_state_t *state = ctx;
    state->closes++;
    const int result = _close(descriptor);
    if (state->failure == PUBLISH_FAIL_DESTINATION_CLOSE &&
        state->closes == 1U) {
        return -1;
    }
    if (state->failure == PUBLISH_FAIL_SOURCE_CLOSE &&
        state->closes == 2U) {
        return -1;
    }
    return result;
}

static int injected_remove(void *ctx, const char *path)
{
    publish_failure_state_t *state = ctx;
    state->removes++;
    if ((state->failure == PUBLISH_FAIL_CLEANUP_REMOVE &&
         strstr(path, "adapter_partial.bin") != NULL) ||
        (state->failure == PUBLISH_FAIL_SOURCE_DELETE &&
         strstr(path, "adapter_failure.bin") != NULL)) {
        return -1;
    }
    return _unlink(path);
}

static eebadge_directory_publish_ops_t injected_publish_ops(
    publish_failure_state_t *state)
{
    return (eebadge_directory_publish_ops_t){
        .read = injected_read,
        .write = injected_write,
        .sync = injected_sync,
        .close = injected_close,
        .remove = injected_remove,
        .ctx = state,
    };
}

static void test_publish_failures_preserve_source_and_consume_each_close_once(void)
{
    static const publish_failure_t failures[] = {
        PUBLISH_FAIL_COPY,
        PUBLISH_FAIL_SYNC,
        PUBLISH_FAIL_DESTINATION_CLOSE,
        PUBLISH_FAIL_CLEANUP_REMOVE,
        PUBLISH_FAIL_SOURCE_DELETE,
    };
    static const uint8_t source_bytes[] = {
        's', 'o', 'u', 'r', 'c', 'e',
    };
    for (size_t index = 0U;
         index < sizeof(failures) / sizeof(failures[0]); ++index) {
        eebadge_directory_context_t context;
        assert(eebadge_directory_context_init(
            &context, g_test_directory));
        eebadge_blob_store_t store =
            eebadge_directory_blob_store(&context);
        put_store_bytes(
            &store, "adapter_failure.bin",
            source_bytes, sizeof(source_bytes));
        assert(store.remove(store.ctx, "adapter_partial.bin"));

        publish_failure_state_t state = {.failure = failures[index]};
        const eebadge_directory_publish_ops_t ops =
            injected_publish_ops(&state);
        eebadge_directory_context_set_publish_ops(&context, &ops);
        assert(!store.rename(
            store.ctx, "adapter_failure.bin", "adapter_partial.bin"));
        assert_store_bytes(
            &store, "adapter_failure.bin",
            source_bytes, sizeof(source_bytes));
        assert(state.closes == 2U);
        assert(state.removes == 1U);
        if (failures[index] == PUBLISH_FAIL_CLEANUP_REMOVE) {
            assert(physical_leaf_exists("adapter_partial.bin"));
            assert(physical_leaf_size("adapter_partial.bin") == 0U);
        } else if (failures[index] == PUBLISH_FAIL_SOURCE_DELETE) {
            assert_store_bytes(
                &store, "adapter_partial.bin",
                source_bytes, sizeof(source_bytes));
        } else {
            assert(!physical_leaf_exists("adapter_partial.bin"));
        }
        eebadge_directory_context_set_publish_ops(&context, NULL);
        assert(store.remove(store.ctx, "adapter_failure.bin"));
        assert(store.remove(store.ctx, "adapter_partial.bin"));
    }
}

static void test_read_short_write_and_source_close_callbacks(void)
{
    static uint8_t source_bytes[1537];
    for (size_t index = 0U; index < sizeof(source_bytes); ++index) {
        source_bytes[index] = (uint8_t)(index * 19U + 7U);
    }
    static const publish_failure_t failures[] = {
        PUBLISH_FAIL_READ_AFTER_CHUNK,
        PUBLISH_SHORT_WRITE_FAILURE,
        PUBLISH_FAIL_SOURCE_CLOSE,
    };
    for (size_t index = 0U;
         index < sizeof(failures) / sizeof(failures[0]); ++index) {
        eebadge_directory_context_t context;
        assert(eebadge_directory_context_init(
            &context, g_test_directory));
        eebadge_blob_store_t store =
            eebadge_directory_blob_store(&context);
        put_store_bytes(
            &store, "adapter_failure.bin",
            source_bytes, sizeof(source_bytes));
        assert(store.remove(store.ctx, "adapter_partial.bin"));
        publish_failure_state_t state = {.failure = failures[index]};
        const eebadge_directory_publish_ops_t ops =
            injected_publish_ops(&state);
        eebadge_directory_context_set_publish_ops(&context, &ops);
        assert(!store.rename(
            store.ctx, "adapter_failure.bin", "adapter_partial.bin"));
        assert_store_bytes_chunked(
            &store, "adapter_failure.bin",
            source_bytes, sizeof(source_bytes));
        assert(!physical_leaf_exists("adapter_partial.bin"));
        assert(state.closes == 2U);
        assert(state.removes == 1U);
        if (failures[index] == PUBLISH_FAIL_READ_AFTER_CHUNK) {
            assert(state.reads == 2U);
            assert(state.writes >= 1U);
        }
        if (failures[index] == PUBLISH_SHORT_WRITE_FAILURE) {
            assert(state.writes == 2U);
        }
        eebadge_directory_context_set_publish_ops(&context, NULL);
        assert(store.remove(store.ctx, "adapter_failure.bin"));
    }

    eebadge_directory_context_t success_context;
    assert(eebadge_directory_context_init(
        &success_context, g_test_directory));
    eebadge_blob_store_t success_store =
        eebadge_directory_blob_store(&success_context);
    put_store_bytes(
        &success_store, "adapter_failure.bin",
        source_bytes, sizeof(source_bytes));
    assert(success_store.remove(
        success_store.ctx, "adapter_partial.bin"));
    publish_failure_state_t success = {
        .failure = PUBLISH_SHORT_WRITE_SUCCESS,
    };
    const eebadge_directory_publish_ops_t success_ops =
        injected_publish_ops(&success);
    eebadge_directory_context_set_publish_ops(
        &success_context, &success_ops);
    assert(success_store.rename(
        success_store.ctx,
        "adapter_failure.bin", "adapter_partial.bin"));
    assert(!physical_leaf_exists("adapter_failure.bin"));
    assert_store_bytes_chunked(
        &success_store, "adapter_partial.bin",
        source_bytes, sizeof(source_bytes));
    assert(success.writes > 3U);
    assert(success.closes == 2U);
    assert(success.removes == 1U);
    eebadge_directory_context_set_publish_ops(
        &success_context, NULL);
    assert(success_store.remove(
        success_store.ctx, "adapter_partial.bin"));
}

static size_t g_sync_close_calls;

static int close_and_report_failure(void *file)
{
    g_sync_close_calls++;
    assert(fclose((FILE *)file) == 0);
    return EOF;
}

static void test_sync_requires_one_consuming_close_attempt(void)
{
    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    static const uint8_t byte = 1U;
    assert(store.open_staging(
        store.ctx, "adapter_sync.bin", 1U));
    assert(store.append(
        store.ctx, "adapter_sync.bin", 0U, &byte, 1U));
    g_sync_close_calls = 0U;
    eebadge_directory_context_set_sync_close(
        &context, close_and_report_failure);
    context.last_error = EEBADGE_STORAGE_ERROR_FULL;
    errno = ENOSPC;
    assert(!store.sync(store.ctx, "adapter_sync.bin"));
    assert(g_sync_close_calls == 1U);
    assert(eebadge_blob_last_error(&store) == EEBADGE_STORAGE_ERROR_IO);
    eebadge_directory_context_set_sync_close(&context, NULL);
    assert(store.remove(store.ctx, "adapter_sync.bin"));
}

static bool reject_sequential_chunk(
    void *ctx, const uint8_t *bytes, size_t length)
{
    (void)ctx;
    assert(bytes != NULL);
    assert(length != 0U);
    errno = 0;
    return false;
}

static bool accept_sequential_chunk(
    void *ctx, const uint8_t *bytes, size_t length)
{
    (void)ctx;
    return bytes != NULL && length != 0U;
}

static void test_each_file_operation_replaces_stale_errno(void)
{
    static const uint8_t byte = 0x5aU;
    uint8_t bytes[2] = {0U};
    uint8_t scratch[2] = {0U};
    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    put_store_bytes(&store, "adapter_short.bin", &byte, sizeof(byte));

    context.last_error = EEBADGE_STORAGE_ERROR_FULL;
    errno = ENOSPC;
    assert(!store.read(
        store.ctx, "adapter_short.bin", 0U, bytes, sizeof(bytes)));
    assert(eebadge_blob_last_error(&store) == EEBADGE_STORAGE_ERROR_IO);

    context.last_error = EEBADGE_STORAGE_ERROR_FULL;
    errno = ENOSPC;
    assert(!eebadge_blob_read_sequential(
        &store, "adapter_short.bin", 0U, sizeof(bytes),
        scratch, sizeof(scratch), accept_sequential_chunk, NULL));
    assert(eebadge_blob_last_error(&store) == EEBADGE_STORAGE_ERROR_IO);

    context.last_error = EEBADGE_STORAGE_ERROR_NONE;
    errno = 0;
    assert(!eebadge_blob_read_sequential(
        &store, "adapter_short.bin", 0U, sizeof(byte),
        scratch, sizeof(scratch), reject_sequential_chunk, NULL));
    assert(eebadge_blob_last_error(&store) == EEBADGE_STORAGE_ERROR_IO);

    eebadge_directory_blob_stream_t stream = {0};
    assert(eebadge_directory_blob_stream_open(
        &stream, &context, "adapter_stream_short.bin", 2U));
    stream.next_offset = 2U;
    stream.synced = true;
    context.last_error = EEBADGE_STORAGE_ERROR_FULL;
    errno = ENOSPC;
    assert(!eebadge_directory_blob_stream_read(
        &stream, 0U, bytes, sizeof(bytes)));
    assert(eebadge_blob_last_error(&store) == EEBADGE_STORAGE_ERROR_IO);
    assert(eebadge_directory_blob_stream_close(&stream));
    assert(store.remove(store.ctx, "adapter_stream_short.bin"));

    put_store_bytes(&store, "adapter_adopt_source.bin", &byte, sizeof(byte));
    put_store_bytes(&store, "adapter_adopt_target.bin", &byte, sizeof(byte));
    context.last_error = EEBADGE_STORAGE_ERROR_FULL;
    errno = ENOSPC;
    assert(!eebadge_blob_adopt(
        &store, "adapter_adopt_source.bin", "adapter_adopt_target.bin"));
    assert(eebadge_blob_last_error(&store) == EEBADGE_STORAGE_ERROR_IO);
    assert(store.remove(store.ctx, "adapter_adopt_source.bin"));
    assert(store.remove(store.ctx, "adapter_adopt_target.bin"));

    put_store_bytes(&store, "adapter_errno_source.bin", &byte, sizeof(byte));
    assert(store.remove(store.ctx, "adapter_errno_target.bin"));
    publish_failure_state_t failure = {
        .failure = PUBLISH_ZERO_ERRNO_WRITE,
    };
    const eebadge_directory_publish_ops_t ops =
        injected_publish_ops(&failure);
    eebadge_directory_context_set_publish_ops(&context, &ops);
    context.last_error = EEBADGE_STORAGE_ERROR_FULL;
    errno = ENOSPC;
    assert(!store.rename(
        store.ctx, "adapter_errno_source.bin", "adapter_errno_target.bin"));
    assert(eebadge_blob_last_error(&store) == EEBADGE_STORAGE_ERROR_IO);
    eebadge_directory_context_set_publish_ops(&context, NULL);
    assert(store.remove(store.ctx, "adapter_errno_source.bin"));
    assert(store.remove(store.ctx, "adapter_errno_target.bin"));
    assert(store.remove(store.ctx, "adapter_short.bin"));
}

static bool accept_entry(void *ctx, const char *key, uint32_t size)
{
    (void)ctx;
    (void)key;
    (void)size;
    return true;
}

static void test_directory_errors_are_not_reported_as_absence(void)
{
    eebadge_directory_context_t root;
    assert(eebadge_directory_context_init(&root, g_test_directory));
    eebadge_blob_store_t root_store = eebadge_directory_blob_store(&root);
    char child_directory[320];
    const int written = snprintf(
        child_directory, sizeof(child_directory),
        "%s/adapter_child.dir", g_test_directory);
    assert(written > 0 &&
           (size_t)written < sizeof(child_directory));
    (void)RemoveDirectoryA(child_directory);
    assert(CreateDirectoryA(child_directory, NULL));
    assert(!root_store.remove(root_store.ctx, "adapter_child.dir"));
    assert(RemoveDirectoryA(child_directory));

    eebadge_directory_context_t invalid;
    assert(eebadge_directory_context_init(
        &invalid, child_directory));
    eebadge_blob_store_t invalid_store =
        eebadge_directory_blob_store(&invalid);
    assert(!invalid_store.list(
        invalid_store.ctx, accept_entry, NULL));
}

static void test_listing_fails_closed_on_hostile_physical_leaf(void)
{
    char path[320];
    make_test_path("bad..leaf", path);
    FILE *file = fopen(path, "wb");
    assert(file != NULL);
    assert(fclose(file) == 0);

    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    assert(!store.list(store.ctx, accept_entry, NULL));
    assert(DeleteFileA(path));
}

static void test_directory_stream_keeps_one_handle_for_sequential_transfer(void)
{
    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_directory_blob_stream_t stream = {0};
    static const uint8_t first[] = {'a', 'b', 'c'};
    static const uint8_t second[] = {'d', 'e', 'f'};
    uint8_t actual[sizeof(first) + sizeof(second)] = {0};

    assert(eebadge_directory_blob_stream_open(
        &stream, &context, "adapter_stream.bin",
        sizeof(actual)));
    assert(eebadge_directory_blob_stream_append(
        &stream, 0U, first, sizeof(first)));
    assert(eebadge_directory_blob_stream_append(
        &stream, sizeof(first), second, sizeof(second)));
    assert(!eebadge_directory_blob_stream_append(
        &stream, 0U, first, sizeof(first)));
    assert(eebadge_directory_blob_stream_sync(&stream));
    const size_t read_calls_before = context.filesystem_calls;
    assert(eebadge_directory_blob_stream_read(
        &stream, 0U, actual, sizeof(actual) / 2U));
    assert(eebadge_directory_blob_stream_read(
        &stream, sizeof(actual) / 2U, actual + sizeof(actual) / 2U,
        sizeof(actual) - sizeof(actual) / 2U));
    assert(context.filesystem_calls - read_calls_before == 3U);
    assert(memcmp(actual, "abcdef", sizeof(actual)) == 0);
    assert(eebadge_directory_blob_stream_close(&stream));
    assert(physical_leaf_size("adapter_stream.bin") == sizeof(actual));

    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    assert(store.remove(store.ctx, "adapter_stream.bin"));
}

typedef struct {
    uint8_t *bytes;
    size_t capacity;
    size_t length;
    size_t calls;
    size_t maximum_chunk;
} sequential_capture_t;

static bool capture_sequential_chunk(
    void *ctx, const uint8_t *bytes, size_t length)
{
    sequential_capture_t *capture = ctx;
    assert(capture != NULL);
    assert(bytes != NULL);
    assert(length > 0U);
    assert(length <= capture->capacity - capture->length);
    memcpy(capture->bytes + capture->length, bytes, length);
    capture->length += length;
    capture->calls++;
    if (length > capture->maximum_chunk) {
        capture->maximum_chunk = length;
    }
    return true;
}

static void test_directory_sequential_read_uses_one_bounded_session(void)
{
    static uint8_t expected[4096U * 4U + 17U];
    static uint8_t actual[sizeof(expected)];
    uint8_t scratch[4096U];
    for (size_t index = 0U; index < sizeof(expected); ++index) {
        expected[index] = (uint8_t)(index * 37U);
    }
    memset(actual, 0, sizeof(actual));

    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    put_store_bytes(
        &store, "adapter_sequential.bin", expected, sizeof(expected));

    sequential_capture_t capture = {
        .bytes = actual,
        .capacity = sizeof(actual),
    };
    const size_t calls_before = context.filesystem_calls;
    assert(eebadge_blob_read_sequential(
        &store, "adapter_sequential.bin", 0U, sizeof(expected),
        scratch, sizeof(scratch),
        capture_sequential_chunk, &capture));
    assert(capture.length == sizeof(expected));
    assert(capture.calls == 5U);
    assert(capture.maximum_chunk <= sizeof(scratch));
    assert(memcmp(actual, expected, sizeof(expected)) == 0);
    assert(context.filesystem_calls - calls_before <= capture.calls + 2U);
    assert(store.remove(store.ctx, "adapter_sequential.bin"));
}

static void test_verified_staging_adopt_moves_without_copying_payload(void)
{
    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    static const uint8_t bytes[] = "verified upload";
    put_store_bytes(
        &store, "adapter_adopt_source.bin",
        bytes, sizeof(bytes) - 1U);

    const size_t before = context.filesystem_calls;
    assert(eebadge_blob_adopt(
        &store, "adapter_adopt_source.bin",
        "adapter_adopt_target.bin"));
    assert(context.filesystem_calls - before <= 3U);
    assert(!physical_leaf_exists("adapter_adopt_source.bin"));
    assert_store_bytes(
        &store, "adapter_adopt_target.bin",
        bytes, sizeof(bytes) - 1U);
    assert(store.remove(store.ctx, "adapter_adopt_target.bin"));
}

int main(void)
{
    test_kv_store_copies_share_discard_context();
    test_nvs_discard_reopens_namespace_for_all_store_copies();
    test_nvs_failed_reopen_stays_closed_and_callbacks_fail_safe();
    test_nvs_rejects_overlong_namespace_and_keys();
    test_nvs_probe_distinguishes_present_absent_and_error();
    test_kv_migration_commits_new_domains_before_legacy_delete();
    test_kv_migration_failure_keeps_legacy_and_retry_is_idempotent();
    test_kv_migration_readback_failure_keeps_legacy_and_retries();
    test_kv_migration_destination_errors_keep_legacy();
    test_temporary_cleanup_helper_is_idempotent_for_each_state();
    if (!initialize_test_directory()) {
        fputs("failed to initialize isolated test directory\n", stderr);
        return EXIT_FAILURE;
    }
    test_direct_callbacks_reject_hostile_keys_without_filesystem_calls();
    test_immutable_rename_does_not_replace_existing_target();
    test_competing_contexts_publish_exactly_one_target();
    test_publish_copies_many_bounded_chunks_exactly();
    test_publish_failures_preserve_source_and_consume_each_close_once();
    test_read_short_write_and_source_close_callbacks();
    test_sync_requires_one_consuming_close_attempt();
    test_each_file_operation_replaces_stale_errno();
    test_directory_errors_are_not_reported_as_absence();
    test_listing_fails_closed_on_hostile_physical_leaf();
    test_directory_stream_keeps_one_handle_for_sequential_transfer();
    test_directory_sequential_read_uses_one_bounded_session();
    test_verified_staging_adopt_moves_without_copying_payload();
    cleanup_test_directory();
    puts("EEBADGE_STORAGE_ADAPTER_OK cases=22 nvs_probe=tri-state migration=commit-order+readback+destination-errors+retry nvs_discard=reopen-fail-closed key_limit=15 chunk=512 sequential=single-handle multi=exact errno=operation-local short_write=covered failures=read-copy-sync-close-remove temp=unwound");
    return 0;
}
