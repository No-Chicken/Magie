#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "eebadge/storage.h"

static char g_test_directory[256];

static void cleanup_test_directory(void)
{
    static const char *const leaves[] = {
        "adapter_old.bin", "adapter_new.bin", "adapter_sync.bin",
        "bad..leaf", EEBADGE_STORAGE_CLAIM_KEY,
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
    }
}

static void initialize_test_directory(void)
{
    char temporary[MAX_PATH];
    char reserved[MAX_PATH];
    assert(GetTempPathA(sizeof(temporary), temporary) > 0U);
    assert(GetTempFileNameA(
        temporary, "ebs", 0U, reserved) != 0U);
    assert(DeleteFileA(reserved));
    assert(CreateDirectoryA(reserved, NULL));
    assert(strlen(reserved) < sizeof(g_test_directory));
    strcpy(g_test_directory, reserved);
    assert(atexit(cleanup_test_directory) == 0);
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
    eebadge_blob_store_t same_owner_store =
        eebadge_directory_blob_store(&context);
    static const uint8_t old_bytes[] = {'o', 'l', 'd'};
    static const uint8_t new_bytes[] = {'n', 'e', 'w'};
    (void)store.remove(store.ctx, "adapter_old.bin");
    (void)store.remove(store.ctx, "adapter_new.bin");
    assert(store.open_staging(store.ctx, "adapter_old.bin", 3U));
    assert(store.append(store.ctx, "adapter_old.bin", 0U,
                        old_bytes, sizeof(old_bytes)));
    assert(store.sync(store.ctx, "adapter_old.bin"));
    assert(store.open_staging(store.ctx, "adapter_new.bin", 3U));
    assert(store.append(store.ctx, "adapter_new.bin", 0U,
                        new_bytes, sizeof(new_bytes)));
    assert(store.sync(store.ctx, "adapter_new.bin"));
    assert(!same_owner_store.rename(
        same_owner_store.ctx, "adapter_new.bin", "adapter_old.bin"));
    uint8_t actual[3] = {0};
    assert(store.read(store.ctx, "adapter_old.bin", 0U,
                      actual, sizeof(actual)));
    assert(memcmp(actual, old_bytes, sizeof(actual)) == 0);
    assert(store.remove(store.ctx, "adapter_old.bin"));
    assert(store.remove(store.ctx, "adapter_new.bin"));
}

static void test_cross_context_claim_blocks_no_replace(void)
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
    static const uint8_t old_bytes[] = {'o', 'l', 'd'};
    static const uint8_t new_bytes[] = {'n', 'e', 'w'};
    assert(first.open_staging(
        first.ctx, "adapter_old.bin", sizeof(old_bytes)));
    assert(first.append(first.ctx, "adapter_old.bin", 0U,
                        old_bytes, sizeof(old_bytes)));
    assert(first.sync(first.ctx, "adapter_old.bin"));
    assert(first.open_staging(
        first.ctx, "adapter_new.bin", sizeof(new_bytes)));
    assert(first.append(first.ctx, "adapter_new.bin", 0U,
                        new_bytes, sizeof(new_bytes)));
    assert(first.sync(first.ctx, "adapter_new.bin"));

    eebadge_directory_claim_t claim;
    assert(eebadge_directory_claim_acquire(
        &first_context, &claim));
    assert(!second.rename(
        second.ctx, "adapter_new.bin", "adapter_old.bin"));
    uint8_t actual[3] = {0};
    assert(first.read(
        first.ctx, "adapter_old.bin", 0U, actual, sizeof(actual)));
    assert(memcmp(actual, old_bytes, sizeof(actual)) == 0);
    assert(eebadge_directory_claim_release(
        &first_context, &claim));
    assert(first.remove(first.ctx, "adapter_old.bin"));
    assert(second.rename(
        second.ctx, "adapter_new.bin", "adapter_old.bin"));
    assert(first.remove(first.ctx, "adapter_old.bin"));
}

static int close_and_report_failure(void *file)
{
    assert(fclose((FILE *)file) == 0);
    return EOF;
}

static void test_sync_requires_close_success(void)
{
    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    static const uint8_t byte = 1U;
    assert(store.open_staging(
        store.ctx, "adapter_sync.bin", 1U));
    assert(store.append(
        store.ctx, "adapter_sync.bin", 0U, &byte, 1U));
    eebadge_directory_context_set_sync_close(
        &context, close_and_report_failure);
    assert(!store.sync(store.ctx, "adapter_sync.bin"));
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
    const int written = snprintf(
        path, sizeof(path), "%s/bad..leaf", g_test_directory);
    assert(written > 0 && (size_t)written < sizeof(path));
    FILE *file = fopen(path, "wb");
    assert(file != NULL);
    assert(fclose(file) == 0);

    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, g_test_directory));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
    assert(!store.list(store.ctx, accept_entry, NULL));
    assert(DeleteFileA(path));
}

int main(void)
{
    initialize_test_directory();
    test_direct_callbacks_reject_hostile_keys_without_filesystem_calls();
    test_immutable_rename_does_not_replace_existing_target();
    test_cross_context_claim_blocks_no_replace();
    test_sync_requires_close_success();
    test_directory_errors_are_not_reported_as_absence();
    test_listing_fails_closed_on_hostile_physical_leaf();
    cleanup_test_directory();
    puts("EEBADGE_STORAGE_ADAPTER_OK hostile=direct no_replace=cross-context errors=propagated temp=atomic");
    return 0;
}
