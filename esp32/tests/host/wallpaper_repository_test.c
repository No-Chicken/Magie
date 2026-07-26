#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/storage.h"
#include "fake_wallpaper_storage.h"
#include "wallpaper_manifest.h"
#include "wallpaper_repository.h"

static const uint8_t k_one_digest[WALLPAPER_REPOSITORY_SHA256_BYTES] = {
    0x76, 0x92, 0xc3, 0xad, 0x35, 0x40, 0xbb, 0x80,
    0x3c, 0x02, 0x0b, 0x3a, 0xee, 0x66, 0xcd, 0x88,
    0x87, 0x12, 0x32, 0x34, 0xea, 0x0c, 0x6e, 0x71,
    0x43, 0xc0, 0xad, 0xd7, 0x3f, 0xf4, 0x31, 0xed,
};
static const uint8_t k_two_digest[WALLPAPER_REPOSITORY_SHA256_BYTES] = {
    0x3f, 0xc4, 0xcc, 0xfe, 0x74, 0x58, 0x70, 0xe2,
    0xc0, 0xd9, 0x9f, 0x71, 0xf3, 0x0f, 0xf0, 0x65,
    0x6c, 0x8d, 0xed, 0xd4, 0x1c, 0xc1, 0xd7, 0xd3,
    0xd3, 0x76, 0xb0, 0xdb, 0xe6, 0x85, 0xe2, 0xf3,
};
static const uint8_t k_three_digest[WALLPAPER_REPOSITORY_SHA256_BYTES] = {
    0x8b, 0x5b, 0x9d, 0xb0, 0xc1, 0x3d, 0xb2, 0x42,
    0x56, 0xc8, 0x29, 0xaa, 0x36, 0x4a, 0xa9, 0x0c,
    0x6d, 0x2e, 0xba, 0x31, 0x8b, 0x92, 0x32, 0xa4,
    0xab, 0x93, 0x13, 0xb9, 0x54, 0xd3, 0x55, 0x5f,
};
static const uint8_t k_four_digest[WALLPAPER_REPOSITORY_SHA256_BYTES] = {
    0x04, 0xef, 0xaf, 0x08, 0x0f, 0x5a, 0x3e, 0x74,
    0xe1, 0xc2, 0x9d, 0x1c, 0xa6, 0xa4, 0x85, 0x69,
    0x38, 0x2c, 0xbb, 0xcd, 0x32, 0x4e, 0x8d, 0x59,
    0xd2, 0xb8, 0x3e, 0xf2, 0x1c, 0x03, 0x9f, 0x00,
};

typedef struct {
    fake_wallpaper_storage_t storage;
    wallpaper_repository_t repository;
} fixture_t;

static void open_fixture(fixture_t *fixture, uint16_t capacity)
{
    fake_wallpaper_storage_init(&fixture->storage);
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture->storage);
    const eebadge_kv_store_t kv = fake_wallpaper_kv_store(&fixture->storage);
    const wallpaper_repository_config_t config = {
        .custom_capacity = capacity,
        .blob_directory = "/wallpapers",
    };
    assert(wallpaper_repository_open(
        &fixture->repository, &blobs, &kv, &config));
}

static void reboot_fixture(fixture_t *fixture, uint16_t capacity)
{
    fake_wallpaper_storage_reboot(&fixture->storage);
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture->storage);
    const eebadge_kv_store_t kv = fake_wallpaper_kv_store(&fixture->storage);
    const wallpaper_repository_config_t config = {
        .custom_capacity = capacity,
        .blob_directory = "/wallpapers",
    };
    assert(wallpaper_repository_open(
        &fixture->repository, &blobs, &kv, &config));
}

static bool add(fixture_t *fixture, const char *name,
                const char *bytes, const uint8_t digest[32],
                uint32_t *item_id)
{
    return wallpaper_repository_add(
        &fixture->repository, name, (const uint8_t *)bytes, strlen(bytes),
        digest, item_id);
}

static const wallpaper_entry_t *custom_at(
    const fixture_t *fixture, size_t index)
{
    return wallpaper_repository_custom_at(&fixture->repository, index);
}

static void test_storage_rejects_hostile_keys_before_backend_calls(void)
{
    fake_wallpaper_storage_t fake;
    fake_wallpaper_storage_init(&fake);
    const eebadge_blob_store_t blobs = fake_wallpaper_blob_store(&fake);
    static const char *const invalid[] = {
        "", ".", "..", "../x", "x/../y", "a/b", "a\\b",
        "/absolute", "\\absolute", "C:drive", "C:\\drive", "bad\x01key",
    };
    uint8_t byte = 0U;
    for (size_t index = 0U; index < sizeof(invalid) / sizeof(invalid[0]);
         ++index) {
        assert(!eebadge_blob_open_staging(&blobs, invalid[index], 1U));
        assert(!eebadge_blob_append(
            &blobs, invalid[index], 0U, &byte, 1U));
        assert(!eebadge_blob_read(
            &blobs, invalid[index], 0U, &byte, 1U));
        assert(!eebadge_blob_sync(&blobs, invalid[index]));
        assert(!eebadge_blob_rename(&blobs, invalid[index], "valid.bin"));
        assert(!eebadge_blob_rename(&blobs, "valid.bin", invalid[index]));
        assert(!eebadge_blob_remove(&blobs, invalid[index]));
    }
    char overlong[EEBADGE_STORAGE_KEY_MAX_BYTES + 2U];
    memset(overlong, 'x', sizeof(overlong));
    overlong[sizeof(overlong) - 1U] = '\0';
    assert(!eebadge_blob_remove(&blobs, overlong));
    assert(fake.blob_backend_calls == 0U);
}

static void test_empty_repository_and_immutable_builtins(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
    assert(wallpaper_repository_total_count(&fixture.repository) ==
           WALLPAPER_REPOSITORY_BUILTIN_COUNT);
    const wallpaper_entry_t *first =
        wallpaper_repository_at(&fixture.repository, 0U);
    assert(first != NULL);
    assert(first->built_in);
    assert(first->available);
    assert(strcmp(first->id, "aurora") == 0);
    assert(strcmp(first->title, "Aurora") == 0);
    assert(strcmp(first->subtitle, "Cool green light") == 0);
    assert(wallpaper_repository_at(
               &fixture.repository, WALLPAPER_REPOSITORY_BUILTIN_COUNT) ==
           NULL);
}

static void test_default_and_dynamic_capacity_append_order_and_ids(void)
{
    wallpaper_repository_config_t defaults;
    wallpaper_repository_default_config(&defaults);
    assert(defaults.custom_capacity == 3U);

    fixture_t fixture;
    open_fixture(&fixture, 2U);
    uint32_t first_id = 0U;
    uint32_t second_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &first_id));
    assert(add(&fixture, "Two", "two", k_two_digest, &second_id));
    assert(first_id > 0U);
    assert(second_id == first_id + 1U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "One") == 0);
    assert(strcmp(custom_at(&fixture, 1U)->title, "Two") == 0);
    assert(custom_at(&fixture, 0U)->item_id == first_id);
    assert(custom_at(&fixture, 1U)->item_id == second_id);
    assert(custom_at(&fixture, 0U)->available);
}

static void test_fifo_eviction_and_reboot_preserve_monotonic_ids(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 2U);
    uint32_t first_id = 0U;
    uint32_t second_id = 0U;
    uint32_t third_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &first_id));
    assert(add(&fixture, "Two", "two", k_two_digest, &second_id));
    assert(add(&fixture, "Three", "three", k_three_digest, &third_id));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Two") == 0);
    assert(strcmp(custom_at(&fixture, 1U)->title, "Three") == 0);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    reboot_fixture(&fixture, 2U);
    uint32_t fourth_id = 0U;
    assert(add(&fixture, "Four", "four", k_four_digest, &fourth_id));
    assert(fourth_id == third_id + 1U);
}

static void test_missing_blob_is_unavailable_not_dereferenced(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t item_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &item_id));
    assert(fake_wallpaper_storage_remove_blob(
        &fixture.storage, custom_at(&fixture, 0U)->blob_key));
    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(!custom_at(&fixture, 0U)->available);
    uint8_t bytes[3] = {0};
    assert(!wallpaper_repository_read(
        &fixture.repository, item_id, 0U, bytes, sizeof(bytes)));
}

static void test_manifest_crc_and_highest_generation_recovery(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));
    assert(add(&fixture, "Two", "two", k_two_digest, &ignored));
    assert(fake_wallpaper_storage_corrupt_manifest(
        &fixture.storage, 0U, WALLPAPER_MANIFEST_CRC_OFFSET));
    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "One") == 0);

    assert(fake_wallpaper_storage_corrupt_manifest(
        &fixture.storage, 1U, WALLPAPER_MANIFEST_CRC_OFFSET));
    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
}

static void assert_gallery_is_old_or_new(
    fixture_t *fixture, fake_wallpaper_failure_t failure)
{
    open_fixture(fixture, 2U);
    uint32_t ignored = 0U;
    assert(add(fixture, "One", "one", k_one_digest, &ignored));
    assert(add(fixture, "Two", "two", k_two_digest, &ignored));
    fake_wallpaper_storage_fail_once(&fixture->storage, failure);
    const bool committed =
        add(fixture, "Three", "three", k_three_digest, &ignored);
    (void)committed;
    reboot_fixture(fixture, 2U);
    assert(wallpaper_repository_custom_count(&fixture->repository) == 2U);
    const char *first = custom_at(fixture, 0U)->title;
    const char *second = custom_at(fixture, 1U)->title;
    const bool old_gallery =
        strcmp(first, "One") == 0 && strcmp(second, "Two") == 0;
    const bool new_gallery =
        strcmp(first, "Two") == 0 && strcmp(second, "Three") == 0;
    assert(old_gallery || new_gallery);
    assert(custom_at(fixture, 0U)->available);
    assert(custom_at(fixture, 1U)->available);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture->storage, WALLPAPER_REPOSITORY_STAGING_KEY));
}

static void test_atomic_failure_matrix(void)
{
    static const fake_wallpaper_failure_t failures[] = {
        FAKE_WALLPAPER_FAIL_STAGING_SYNC,
        FAKE_WALLPAPER_FAIL_DIGEST_READ,
        FAKE_WALLPAPER_FAIL_IMMUTABLE_RENAME,
        FAKE_WALLPAPER_FAIL_MANIFEST_WRITE,
        FAKE_WALLPAPER_FAIL_MANIFEST_READBACK,
        FAKE_WALLPAPER_FAIL_PUBLISH,
        FAKE_WALLPAPER_FAIL_EVICTED_DELETE,
    };
    for (size_t index = 0U; index < sizeof(failures) / sizeof(failures[0]);
         ++index) {
        fixture_t fixture;
        assert_gallery_is_old_or_new(&fixture, failures[index]);
    }
}

static void test_staging_and_unreferenced_cleanup(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 2U);
    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));
    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_MANIFEST_WRITE);
    assert(!add(&fixture, "Two", "two", k_two_digest, &ignored));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    reboot_fixture(&fixture, 2U);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));

    fixture_t eviction;
    open_fixture(&eviction, 1U);
    assert(add(&eviction, "One", "one", k_one_digest, &ignored));
    fake_wallpaper_storage_fail_once(
        &eviction.storage, FAKE_WALLPAPER_FAIL_EVICTED_DELETE);
    assert(!add(&eviction, "Two", "two", k_two_digest, &ignored));
    assert(fake_wallpaper_storage_blob_exists(
        &eviction.storage, "wp_00000001.bin"));
    reboot_fixture(&eviction, 1U);
    assert(!fake_wallpaper_storage_blob_exists(
        &eviction.storage, "wp_00000001.bin"));
}

static void test_internal_factory_reset(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));
    assert(add(&fixture, "Two", "two", k_two_digest, &ignored));
    assert(wallpaper_repository_factory_reset(&fixture.repository));
    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
    assert(wallpaper_repository_total_count(&fixture.repository) ==
           WALLPAPER_REPOSITORY_BUILTIN_COUNT);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
}

static void test_bad_digest_never_publishes(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint8_t bad[WALLPAPER_REPOSITORY_SHA256_BYTES] = {0};
    uint32_t ignored = 0U;
    assert(!add(&fixture, "One", "one", bad, &ignored));
    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
}

int main(void)
{
    test_storage_rejects_hostile_keys_before_backend_calls();
    test_empty_repository_and_immutable_builtins();
    test_default_and_dynamic_capacity_append_order_and_ids();
    test_fifo_eviction_and_reboot_preserve_monotonic_ids();
    test_missing_blob_is_unavailable_not_dereferenced();
    test_manifest_crc_and_highest_generation_recovery();
    test_atomic_failure_matrix();
    test_staging_and_unreferenced_cleanup();
    test_internal_factory_reset();
    test_bad_digest_never_publishes();
    puts("WALLPAPER_REPOSITORY_TESTS_OK cases=10 interruptions=7");
    return 0;
}
