#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <direct.h>
#include <process.h>

#include "eebadge/storage.h"

static char g_test_directory[256];

static void initialize_test_directory(void)
{
    const char *temporary = getenv("TEMP");
    assert(temporary != NULL);
    const int written = snprintf(
        g_test_directory, sizeof(g_test_directory),
        "%s/eebadge-storage-%lu", temporary, (unsigned long)_getpid());
    assert(written > 0 && (size_t)written < sizeof(g_test_directory));
    (void)_rmdir(g_test_directory);
    assert(_mkdir(g_test_directory) == 0);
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
    (void)_rmdir(child_directory);
    assert(_mkdir(child_directory) == 0);
    assert(!root_store.remove(root_store.ctx, "adapter_child.dir"));
    assert(_rmdir(child_directory) == 0);

    eebadge_directory_context_t invalid;
    assert(eebadge_directory_context_init(
        &invalid, child_directory));
    eebadge_blob_store_t invalid_store =
        eebadge_directory_blob_store(&invalid);
    assert(!invalid_store.list(
        invalid_store.ctx, accept_entry, NULL));
}

int main(void)
{
    initialize_test_directory();
    test_direct_callbacks_reject_hostile_keys_without_filesystem_calls();
    test_immutable_rename_does_not_replace_existing_target();
    test_directory_errors_are_not_reported_as_absence();
    assert(_rmdir(g_test_directory) == 0);
    puts("EEBADGE_STORAGE_ADAPTER_OK hostile=direct no_replace=1 errors=propagated");
    return 0;
}
