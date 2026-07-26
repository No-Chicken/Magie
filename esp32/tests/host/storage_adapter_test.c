#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/storage.h"

static void test_direct_callbacks_reject_hostile_keys_without_filesystem_calls(void)
{
    eebadge_directory_context_t context;
    assert(eebadge_directory_context_init(&context, "."));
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
    assert(eebadge_directory_context_init(&context, "."));
    eebadge_blob_store_t store = eebadge_directory_blob_store(&context);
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
    assert(!store.rename(store.ctx, "adapter_new.bin", "adapter_old.bin"));
    uint8_t actual[3] = {0};
    assert(store.read(store.ctx, "adapter_old.bin", 0U,
                      actual, sizeof(actual)));
    assert(memcmp(actual, old_bytes, sizeof(actual)) == 0);
    assert(store.remove(store.ctx, "adapter_old.bin"));
    assert(store.remove(store.ctx, "adapter_new.bin"));
}

int main(void)
{
    test_direct_callbacks_reject_hostile_keys_without_filesystem_calls();
    test_immutable_rename_does_not_replace_existing_target();
    puts("EEBADGE_STORAGE_ADAPTER_OK hostile=direct no_replace=1");
    return 0;
}
