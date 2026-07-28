#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <io.h>

#include "eebadge/storage.h"

#ifndef EEBADGE_STORAGE_PUBLISH_COPY_CHUNK_BYTES
#define EEBADGE_STORAGE_PUBLISH_COPY_CHUNK_BYTES 4096U
#endif

_Static_assert(
    EEBADGE_STORAGE_PUBLISH_COPY_CHUNK_BYTES == 512U,
    "immutable publication copy chunk must be exactly 512 bytes");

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
    assert(!store.sync(store.ctx, "adapter_sync.bin"));
    assert(g_sync_close_calls == 1U);
    eebadge_directory_context_set_sync_close(&context, NULL);
    assert(store.remove(store.ctx, "adapter_sync.bin"));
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
    assert(eebadge_directory_blob_stream_read(
        &stream, 0U, actual, sizeof(actual)));
    assert(memcmp(actual, "abcdef", sizeof(actual)) == 0);
    assert(eebadge_directory_blob_stream_close(&stream));
    assert(physical_leaf_size("adapter_stream.bin") == sizeof(actual));

    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    assert(store.remove(store.ctx, "adapter_stream.bin"));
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
    test_directory_errors_are_not_reported_as_absence();
    test_listing_fails_closed_on_hostile_physical_leaf();
    test_directory_stream_keeps_one_handle_for_sequential_transfer();
    test_verified_staging_adopt_moves_without_copying_payload();
    cleanup_test_directory();
    puts("EEBADGE_STORAGE_ADAPTER_OK chunk=512 multi=exact short_write=covered failures=read-copy-sync-close-remove temp=unwound");
    return 0;
}
