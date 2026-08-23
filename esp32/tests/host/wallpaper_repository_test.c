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
static const uint8_t k_one_canonical_digest[32] = {
    0xae, 0xf5, 0x37, 0xdf, 0x89, 0xd4, 0x19, 0xb1,
    0xcb, 0xec, 0x06, 0x4c, 0x66, 0x3f, 0xa8, 0x0c,
    0x40, 0x38, 0xd1, 0x09, 0xd8, 0x19, 0x76, 0xed,
    0x87, 0x31, 0x80, 0x4c, 0xcd, 0x0a, 0x0f, 0x79,
};
static const uint8_t k_two_canonical_digest[32] = {
    0xba, 0x0e, 0xbe, 0xdf, 0x69, 0x0a, 0x4e, 0x77,
    0x7f, 0x9f, 0x9f, 0x45, 0x07, 0xee, 0x9a, 0x61,
    0xf2, 0x7b, 0xe3, 0xff, 0x43, 0xc9, 0x64, 0xa4,
    0x20, 0x12, 0xf7, 0x3e, 0xc7, 0x92, 0xb6, 0x85,
};
static const uint8_t k_three_canonical_digest[32] = {
    0x26, 0x1e, 0x9b, 0x18, 0x70, 0x70, 0x3e, 0x6f,
    0x49, 0xab, 0xde, 0x30, 0xe3, 0xa6, 0x04, 0xb6,
    0x06, 0x99, 0xb1, 0xf8, 0xda, 0xac, 0x3d, 0xdb,
    0x30, 0xd8, 0x9b, 0x97, 0x5c, 0x7b, 0x80, 0xc0,
};
static const uint8_t k_four_canonical_digest[32] = {
    0x90, 0x1d, 0x2d, 0x14, 0xd2, 0xda, 0xc3, 0xd8,
    0x30, 0xb2, 0xa7, 0xe8, 0xcc, 0x8b, 0x0b, 0x63,
    0xe4, 0x70, 0x7b, 0xdd, 0x36, 0x7a, 0x8a, 0xe7,
    0x86, 0x65, 0xa0, 0x38, 0x76, 0xbf, 0xc1, 0xf7,
};
static const uint8_t k_animation_104_x_digest[32] = {
    0x15, 0xf7, 0x3d, 0x6b, 0x45, 0x06, 0x7a, 0xa0,
    0x86, 0x6d, 0x3f, 0x35, 0x29, 0x8d, 0x49, 0x2a,
    0x7a, 0xd7, 0xf2, 0x33, 0x1a, 0x53, 0xe6, 0x82,
    0x9e, 0x3e, 0x4d, 0xef, 0x11, 0x36, 0xff, 0x02,
};
static size_t s_blob_read_calls;
static size_t s_blob_sequential_calls;
static size_t s_blob_sequential_chunks;
static size_t s_blob_sequential_bytes;
static size_t s_blob_sequential_max;

#define CANONICAL_BLOB_BYTES 434312U
#define MAX_ANIMATION_BLOB_BYTES UINT32_C(5242880)

static const uint8_t k_max_animation_header[64] = {
    0x45, 0x45, 0x50, 0x41, 0x01, 0x01, 0x10, 0x10,
    0xd2, 0x01, 0xd2, 0x01, 0x02, 0x00, 0x14, 0x00,
    0xc8, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00,
    0x68, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xa3, 0x48, 0x02, 0xa4,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const uint8_t k_max_animation_digest[32] = {
    0xf3, 0xce, 0xc9, 0x51, 0x78, 0xd5, 0x35, 0x20,
    0x4b, 0x18, 0xa2, 0x4d, 0x6c, 0xfa, 0xf1, 0x1a,
    0x73, 0x4a, 0x3c, 0xb2, 0x50, 0xcf, 0x85, 0xba,
    0xa4, 0x17, 0xaf, 0x1f, 0x5e, 0x33, 0xa3, 0x9d,
};
static size_t s_animation_cold_read_calls;
static size_t s_animation_cold_read_bytes;
static size_t s_animation_cold_sequential_calls;
static size_t s_animation_cold_sequential_bytes;
static uint8_t s_animation_cold_list_count;
static uint8_t s_animation_cold_short_index;
static uint8_t s_animation_cold_bad_header_index;

enum {
    TEST_V1_HEADER_BYTES = 20U,
    TEST_V1_ITEM_BYTES = 152U,
    TEST_V1_CRC_OFFSET =
        TEST_V1_HEADER_BYTES +
        WALLPAPER_MANIFEST_MAX_ITEMS * TEST_V1_ITEM_BYTES,
    TEST_V1_SERIALIZED_BYTES = TEST_V1_CRC_OFFSET + 4U,
};

static const uint8_t k_canonical_zero_digest[
    WALLPAPER_REPOSITORY_SHA256_BYTES] = {
    0x6c, 0xc9, 0x11, 0xec, 0x30, 0xcb, 0x65, 0xf8,
    0xbd, 0x34, 0x4e, 0x37, 0x32, 0x04, 0x39, 0xee,
    0xd8, 0xe6, 0x2f, 0xcb, 0x79, 0xc6, 0x01, 0x0e,
    0xc1, 0x25, 0xdd, 0x4e, 0xe9, 0x59, 0xee, 0x2a,
};

static bool canonical_blob_list(
    void *ctx, eebadge_blob_visitor_t visitor, void *visitor_ctx)
{
    (void)ctx;
    return visitor(
        visitor_ctx, "wp_00000001.bin", CANONICAL_BLOB_BYTES);
}

static bool reject_random_access_digest_read(
    void *ctx, const char *key, uint32_t offset,
    uint8_t *bytes, size_t length)
{
    (void)ctx;
    (void)key;
    (void)offset;
    (void)bytes;
    (void)length;
    ++s_blob_read_calls;
    return false;
}

static bool canonical_blob_read_sequential(
    void *ctx, const char *key, uint32_t offset, size_t length,
    uint8_t *buffer, size_t buffer_capacity,
    eebadge_blob_chunk_consumer_t consumer, void *consumer_ctx)
{
    (void)ctx;
    assert(strcmp(key, "wp_00000001.bin") == 0);
    assert(offset == 0U);
    assert(length == CANONICAL_BLOB_BYTES);
    assert(buffer != NULL);
    assert(buffer_capacity > 0U);
    assert(consumer != NULL);
    ++s_blob_sequential_calls;
    size_t remaining = length;
    while (remaining > 0U) {
        const size_t count =
            remaining < buffer_capacity ? remaining : buffer_capacity;
        memset(buffer, 0, count);
        assert(consumer(consumer_ctx, buffer, count));
        ++s_blob_sequential_chunks;
        s_blob_sequential_bytes += count;
        if (count > s_blob_sequential_max) {
            s_blob_sequential_max = count;
        }
        remaining -= count;
    }
    return true;
}

static uint8_t animation_key_index(const char *key)
{
    if (key == NULL || strlen(key) != 15U ||
        strncmp(key, "wp_0000000", 10U) != 0 ||
        strcmp(&key[11], ".bin") != 0 ||
        key[10] < '1' || key[10] > '3') {
        return 0U;
    }
    return (uint8_t)(key[10] - '0');
}

static bool max_animation_blob_list(
    void *ctx, eebadge_blob_visitor_t visitor, void *visitor_ctx)
{
    (void)ctx;
    for (uint8_t index = 1U; index <= s_animation_cold_list_count;
         ++index) {
        char key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
        (void)snprintf(key, sizeof(key), "wp_%08u.bin", index);
        const uint32_t length = index == s_animation_cold_short_index
                                    ? MAX_ANIMATION_BLOB_BYTES - 1U
                                    : MAX_ANIMATION_BLOB_BYTES;
        if (!visitor(visitor_ctx, key, length)) {
            return false;
        }
    }
    return true;
}

static void fill_max_animation_bytes(
    uint8_t index, uint32_t offset, uint8_t *bytes, size_t length)
{
    memset(bytes, 0, length);
    if (offset < sizeof(k_max_animation_header)) {
        size_t count = sizeof(k_max_animation_header) - offset;
        if (count > length) {
            count = length;
        }
        memcpy(bytes, &k_max_animation_header[offset], count);
    }
    if (index == s_animation_cold_bad_header_index && offset == 0U &&
        length != 0U) {
        bytes[0] ^= UINT8_C(0xff);
    }
}

static bool max_animation_blob_read(
    void *ctx, const char *key, uint32_t offset,
    uint8_t *bytes, size_t length)
{
    (void)ctx;
    const uint8_t index = animation_key_index(key);
    if (index == 0U || bytes == NULL ||
        offset > MAX_ANIMATION_BLOB_BYTES ||
        length > MAX_ANIMATION_BLOB_BYTES - offset) {
        return false;
    }
    ++s_animation_cold_read_calls;
    s_animation_cold_read_bytes += length;
    fill_max_animation_bytes(index, offset, bytes, length);
    return true;
}

static bool max_animation_blob_read_sequential(
    void *ctx, const char *key, uint32_t offset, size_t length,
    uint8_t *buffer, size_t buffer_capacity,
    eebadge_blob_chunk_consumer_t consumer, void *consumer_ctx)
{
    (void)ctx;
    const uint8_t index = animation_key_index(key);
    if (index == 0U || offset > MAX_ANIMATION_BLOB_BYTES ||
        length > MAX_ANIMATION_BLOB_BYTES - offset || buffer == NULL ||
        buffer_capacity == 0U || consumer == NULL) {
        return false;
    }
    ++s_animation_cold_sequential_calls;
    size_t consumed = 0U;
    while (consumed < length) {
        size_t count = length - consumed;
        if (count > buffer_capacity) {
            count = buffer_capacity;
        }
        fill_max_animation_bytes(
            index, offset + (uint32_t)consumed, buffer, count);
        if (!consumer(consumer_ctx, buffer, count)) {
            return false;
        }
        consumed += count;
        s_animation_cold_sequential_bytes += count;
    }
    return true;
}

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

static bool try_open_fixture(fixture_t *fixture, uint16_t capacity)
{
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture->storage);
    const eebadge_kv_store_t kv =
        fake_wallpaper_kv_store(&fixture->storage);
    const wallpaper_repository_config_t config = {
        .custom_capacity = capacity,
        .blob_directory = "/wallpapers",
    };
    return wallpaper_repository_open(
        &fixture->repository, &blobs, &kv, &config);
}

static bool add(fixture_t *fixture, const char *name,
                const char *bytes, const uint8_t digest[32],
                uint32_t *item_id)
{
    const uint8_t *canonical_digest = NULL;
    if (digest == k_one_digest) {
        canonical_digest = k_one_canonical_digest;
    } else if (digest == k_two_digest) {
        canonical_digest = k_two_canonical_digest;
    } else if (digest == k_three_digest) {
        canonical_digest = k_three_canonical_digest;
    } else if (digest == k_four_digest) {
        canonical_digest = k_four_canonical_digest;
    }
    if (canonical_digest == NULL) {
        return wallpaper_repository_add(
            &fixture->repository, name, (const uint8_t *)bytes,
            strlen(bytes), digest, item_id);
    }
    if (!fake_wallpaper_storage_stage_zero_padded_blob(
            &fixture->storage, WALLPAPER_REPOSITORY_STAGING_KEY,
            (const uint8_t *)bytes, strlen(bytes),
            CANONICAL_BLOB_BYTES)) {
        return false;
    }
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture->storage);
    if (!eebadge_blob_sync(
            &blobs, WALLPAPER_REPOSITORY_STAGING_KEY)) {
        return false;
    }
    return wallpaper_repository_commit_verified_staging(
        &fixture->repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        name, CANONICAL_BLOB_BYTES, canonical_digest, item_id);
}

static const wallpaper_entry_t *custom_at(
    const fixture_t *fixture, size_t index)
{
    return wallpaper_repository_custom_at(&fixture->repository, index);
}

static void assert_reservation_cleared(
    const wallpaper_repository_t *repository)
{
    assert(!repository->reservation_active);
    assert(repository->reservation_expected_bytes == 0U);
    assert(repository->reservation_protected_item_id == 0U);
    assert(repository->reservation_duplicate_item_id == 0U);
}

static const fake_wallpaper_blob_t *fixture_blob(
    const fixture_t *fixture, const char *key)
{
    for (size_t index = 0U;
         index < FAKE_WALLPAPER_BLOB_LIMIT; ++index) {
        const fake_wallpaper_blob_t *blob =
            &fixture->storage.blobs[index];
        if (blob->occupied && strcmp(blob->key, key) == 0) {
            return blob;
        }
    }
    return NULL;
}

static void assert_exact_durable_staging(
    const fixture_t *fixture, const uint8_t *prefix,
    size_t prefix_length, size_t total_length)
{
    const fake_wallpaper_blob_t *staging = fixture_blob(
        fixture, WALLPAPER_REPOSITORY_STAGING_KEY);
    assert(staging != NULL);
    assert(staging->durable);
    assert(staging->zero_padded);
    assert(staging->length == total_length);
    assert(staging->stored_length == prefix_length);
    assert(memcmp(staging->bytes, prefix, prefix_length) == 0);
}

static uint32_t test_crc32(const uint8_t *bytes, size_t length)
{
    uint32_t crc = UINT32_C(0xffffffff);
    for (size_t index = 0U; index < length; ++index) {
        crc ^= bytes[index];
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            const uint32_t mask = (uint32_t)-(int32_t)(crc & 1U);
            crc = (crc >> 1U) ^ (UINT32_C(0xedb88320) & mask);
        }
    }
    return ~crc;
}

static void put_u32_le(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8U);
    bytes[2] = (uint8_t)(value >> 16U);
    bytes[3] = (uint8_t)(value >> 24U);
}

static void put_u16_le(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8U);
}

static void put_u64_le(uint8_t *bytes, uint64_t value)
{
    for (unsigned index = 0U; index < 8U; ++index) {
        bytes[index] = (uint8_t)(value >> (index * 8U));
    }
}

static void reseal_serialized_manifest(uint8_t *bytes)
{
    put_u32_le(&bytes[WALLPAPER_MANIFEST_CRC_OFFSET], 0U);
    put_u32_le(
        &bytes[WALLPAPER_MANIFEST_CRC_OFFSET],
        test_crc32(bytes, WALLPAPER_MANIFEST_SERIALIZED_BYTES));
}

static void seed_manifest(
    fake_wallpaper_storage_t *storage, unsigned slot,
    const wallpaper_manifest_t *manifest)
{
    uint8_t bytes[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t length = sizeof(bytes);
    assert(wallpaper_manifest_encode(manifest, bytes, &length));
    assert(length == sizeof(bytes));
    assert(fake_wallpaper_storage_set_manifest(
        storage, slot, bytes, sizeof(bytes)));
}

static void seed_v1_static_manifest(
    fake_wallpaper_storage_t *storage, unsigned slot, uint64_t generation,
    uint32_t item_id, const char *title,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES])
{
    uint8_t bytes[TEST_V1_SERIALIZED_BYTES] = {0};
    uint8_t *const item = &bytes[TEST_V1_HEADER_BYTES];
    char blob_key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
    const int written = snprintf(
        blob_key, sizeof(blob_key), "wp_%08lu.bin", (unsigned long)item_id);
    assert(written > 0 && (size_t)written < sizeof(blob_key));
    put_u32_le(&bytes[0], UINT32_C(0x57504d46));
    put_u16_le(&bytes[4], 1U);
    put_u16_le(&bytes[6], 1U);
    put_u64_le(&bytes[8], generation);
    put_u32_le(&bytes[16], item_id + 1U);
    put_u32_le(&item[0], item_id);
    put_u32_le(&item[4], CANONICAL_BLOB_BYTES);
    memcpy(&item[8], title, strlen(title) + 1U);
    memcpy(&item[88], blob_key, strlen(blob_key) + 1U);
    memcpy(&item[120], digest, WALLPAPER_REPOSITORY_SHA256_BYTES);
    put_u32_le(
        &bytes[TEST_V1_CRC_OFFSET],
        test_crc32(bytes, sizeof(bytes)));
    assert(fake_wallpaper_storage_set_manifest(
        storage, slot, bytes, sizeof(bytes)));
}

static void seed_v1_static_manifest_with_four_items(
    fake_wallpaper_storage_t *storage, unsigned slot)
{
    static const char *const titles[] = {"One", "Two", "Three", "Four"};
    static const uint8_t *const digests[] = {
        k_one_canonical_digest, k_two_canonical_digest,
        k_three_canonical_digest, k_four_canonical_digest,
    };
    uint8_t bytes[TEST_V1_SERIALIZED_BYTES] = {0};
    put_u32_le(&bytes[0], UINT32_C(0x57504d46));
    put_u16_le(&bytes[4], 1U);
    put_u16_le(&bytes[6], 4U);
    put_u64_le(&bytes[8], 7U);
    put_u32_le(&bytes[16], 5U);
    for (size_t index = 0U; index < 4U; ++index) {
        const uint32_t item_id = (uint32_t)index + 1U;
        uint8_t *const item = &bytes[
            TEST_V1_HEADER_BYTES + index * TEST_V1_ITEM_BYTES];
        char blob_key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
        const int written = snprintf(
            blob_key, sizeof(blob_key), "wp_%08lu.bin",
            (unsigned long)item_id);
        assert(written > 0 && (size_t)written < sizeof(blob_key));
        put_u32_le(&item[0], item_id);
        put_u32_le(&item[4], CANONICAL_BLOB_BYTES);
        memcpy(&item[8], titles[index], strlen(titles[index]) + 1U);
        memcpy(&item[88], blob_key, strlen(blob_key) + 1U);
        memcpy(
            &item[120], digests[index],
            WALLPAPER_REPOSITORY_SHA256_BYTES);
    }
    put_u32_le(
        &bytes[TEST_V1_CRC_OFFSET],
        test_crc32(bytes, sizeof(bytes)));
    assert(fake_wallpaper_storage_set_manifest(
        storage, slot, bytes, sizeof(bytes)));
}

static void seed_v1_max_generation_duplicate_manifest(
    fake_wallpaper_storage_t *storage, unsigned slot)
{
    static const char *const titles[] = {"Original", "Latest"};
    uint8_t bytes[TEST_V1_SERIALIZED_BYTES] = {0};
    put_u32_le(&bytes[0], UINT32_C(0x57504d46));
    put_u16_le(&bytes[4], 1U);
    put_u16_le(&bytes[6], 2U);
    put_u64_le(&bytes[8], UINT64_MAX);
    put_u32_le(&bytes[16], 3U);
    for (size_t index = 0U; index < 2U; ++index) {
        const uint32_t item_id = (uint32_t)index + 1U;
        uint8_t *const item = &bytes[
            TEST_V1_HEADER_BYTES + index * TEST_V1_ITEM_BYTES];
        char blob_key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
        const int written = snprintf(
            blob_key, sizeof(blob_key), "wp_%08lu.bin",
            (unsigned long)item_id);
        assert(written > 0 && (size_t)written < sizeof(blob_key));
        put_u32_le(&item[0], item_id);
        put_u32_le(&item[4], CANONICAL_BLOB_BYTES);
        memcpy(&item[8], titles[index], strlen(titles[index]) + 1U);
        memcpy(&item[88], blob_key, strlen(blob_key) + 1U);
        memcpy(
            &item[120], k_one_canonical_digest,
            WALLPAPER_REPOSITORY_SHA256_BYTES);
    }
    put_u32_le(
        &bytes[TEST_V1_CRC_OFFSET],
        test_crc32(bytes, sizeof(bytes)));
    assert(fake_wallpaper_storage_set_manifest(
        storage, slot, bytes, sizeof(bytes)));
}

static void stage_verified_blob(
    fixture_t *fixture, const char *key, const char *bytes)
{
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture->storage);
    const size_t length = strlen(bytes);
    assert(eebadge_blob_open_staging(&blobs, key, (uint32_t)length));
    assert(eebadge_blob_append(
        &blobs, key, 0U, (const uint8_t *)bytes, length));
    assert(eebadge_blob_sync(&blobs, key));
}

static bool put_durable_zero_padded_blob(
    fake_wallpaper_storage_t *storage, const char *key,
    const char *prefix)
{
    if (!fake_wallpaper_storage_stage_zero_padded_blob(
            storage, key, (const uint8_t *)prefix, strlen(prefix),
            CANONICAL_BLOB_BYTES)) {
        return false;
    }
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(storage);
    return eebadge_blob_sync(&blobs, key);
}

static wallpaper_manifest_item_t duplicate_item(
    uint32_t item_id, const char *title, uint32_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES])
{
    wallpaper_manifest_item_t item = {
        .item_id = item_id,
        .byte_length = length,
        .media = {
            .kind = WALLPAPER_MEDIA_STATIC,
            .package_version = 0U,
            .frame_count = 1U,
            .duration_ticks = 0U,
        },
    };
    (void)snprintf(
        item.blob_key, sizeof(item.blob_key),
        "wp_%08lu.bin", (unsigned long)item_id);
    (void)snprintf(item.title, sizeof(item.title), "%s", title);
    memcpy(item.digest, digest, sizeof(item.digest));
    return item;
}

static void test_manifest_duplicate_merge_keeps_oldest_identity_and_latest_metadata(void)
{
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 4U;
    manifest.next_item_id = 4U;
    manifest.item_count = 3U;
    manifest.items[0] = duplicate_item(
        1U, "First", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    manifest.items[1] = duplicate_item(
        2U, "Different length", CANONICAL_BLOB_BYTES - 1U,
        k_one_canonical_digest);
    manifest.items[1].media = (wallpaper_repository_media_t){
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 1U,
        .frame_count = 2U,
        .duration_ticks = 200U,
    };
    manifest.items[2] = duplicate_item(
        3U, "Latest", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    (void)snprintf(
        manifest.items[2].subtitle,
        sizeof(manifest.items[2].subtitle), "Newest metadata");

    assert(wallpaper_manifest_merge_content_duplicates(&manifest));
    assert(manifest.item_count == 2U);
    assert(manifest.items[0].item_id == 1U);
    assert(strcmp(manifest.items[0].title, "Latest") == 0);
    assert(strcmp(manifest.items[0].subtitle, "Newest metadata") == 0);
    assert(strcmp(manifest.items[0].blob_key, "wp_00000001.bin") == 0);
    assert(manifest.items[1].item_id == 2U);
    assert(!wallpaper_manifest_merge_content_duplicates(&manifest));
}

static void test_boot_atomically_merges_duplicate_content(void)
{
    fixture_t fixture;
    fake_wallpaper_storage_init(&fixture.storage);
    assert(put_durable_zero_padded_blob(
        &fixture.storage, "wp_00000001.bin", "one"));
    assert(put_durable_zero_padded_blob(
        &fixture.storage, "wp_00000002.bin", "one"));
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 7U;
    manifest.next_item_id = 3U;
    manifest.item_count = 2U;
    manifest.items[0] = duplicate_item(
        1U, "Original", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    manifest.items[1] = duplicate_item(
        2U, "Latest", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    seed_manifest(&fixture.storage, 0U, &manifest);

    assert(try_open_fixture(&fixture, 3U));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(custom_at(&fixture, 0U)->item_id == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Latest") == 0);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    assert(fixture.repository.manifest.generation == 8U);
}

static void seed_duplicate_static_pair(fixture_t *fixture)
{
    fake_wallpaper_storage_init(&fixture->storage);
    assert(put_durable_zero_padded_blob(
        &fixture->storage, "wp_00000001.bin", "one"));
    assert(put_durable_zero_padded_blob(
        &fixture->storage, "wp_00000002.bin", "one"));
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 7U;
    manifest.next_item_id = 3U;
    manifest.item_count = 2U;
    manifest.items[0] = duplicate_item(
        1U, "Original", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    manifest.items[1] = duplicate_item(
        2U, "Latest", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    seed_manifest(&fixture->storage, 0U, &manifest);
}

static void test_boot_duplicate_merge_is_power_loss_safe(void)
{
    fixture_t before_publish;
    seed_duplicate_static_pair(&before_publish);
    fake_wallpaper_storage_fail_once(
        &before_publish.storage, FAKE_WALLPAPER_FAIL_MANIFEST_WRITE);
    assert(!try_open_fixture(&before_publish, 3U));
    assert(fake_wallpaper_storage_blob_exists(
        &before_publish.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &before_publish.storage, "wp_00000002.bin"));

    fixture_t after_publish;
    seed_duplicate_static_pair(&after_publish);
    fake_wallpaper_storage_fail_once(
        &after_publish.storage, FAKE_WALLPAPER_FAIL_EVICTED_DELETE);
    assert(!try_open_fixture(&after_publish, 3U));
    assert(fake_wallpaper_storage_blob_exists(
        &after_publish.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &after_publish.storage, "wp_00000002.bin"));
    reboot_fixture(&after_publish, 3U);
    assert(wallpaper_repository_custom_count(
               &after_publish.repository) == 1U);
    assert(custom_at(&after_publish, 0U)->item_id == 1U);
    assert(!fake_wallpaper_storage_blob_exists(
        &after_publish.storage, "wp_00000002.bin"));
}

static void test_boot_max_generation_duplicates_open_read_only(void)
{
    for (unsigned version = 1U; version <= 2U; ++version) {
        fixture_t fixture;
        fake_wallpaper_storage_init(&fixture.storage);
        assert(put_durable_zero_padded_blob(
            &fixture.storage, "wp_00000001.bin", "one"));
        assert(put_durable_zero_padded_blob(
            &fixture.storage, "wp_00000002.bin", "one"));
        if (version == 1U) {
            seed_v1_max_generation_duplicate_manifest(
                &fixture.storage, 0U);
        } else {
            wallpaper_manifest_t manifest;
            wallpaper_manifest_initialize(&manifest);
            manifest.generation = UINT64_MAX;
            manifest.next_item_id = 3U;
            manifest.item_count = 2U;
            manifest.items[0] = duplicate_item(
                1U, "Original", CANONICAL_BLOB_BYTES,
                k_one_canonical_digest);
            manifest.items[1] = duplicate_item(
                2U, "Latest", CANONICAL_BLOB_BYTES,
                k_one_canonical_digest);
            seed_manifest(&fixture.storage, 0U, &manifest);
        }

        assert(try_open_fixture(&fixture, 3U));
        assert(fixture.repository.manifest.generation == UINT64_MAX);
        assert(wallpaper_repository_custom_count(
                   &fixture.repository) == 2U);
        assert(custom_at(&fixture, 0U)->item_id == 1U);
        assert(custom_at(&fixture, 1U)->item_id == 2U);
        assert(custom_at(&fixture, 0U)->available);
        assert(custom_at(&fixture, 1U)->available);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000001.bin"));
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000002.bin"));
        reboot_fixture(&fixture, 3U);
        assert(wallpaper_repository_custom_count(
                   &fixture.repository) == 2U);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000001.bin"));
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000002.bin"));
    }
}

static void test_boot_missing_oldest_duplicate_preserves_newer_valid_copy(void)
{
    fixture_t fixture;
    seed_duplicate_static_pair(&fixture);
    assert(fake_wallpaper_storage_remove_blob(
        &fixture.storage, "wp_00000001.bin"));

    assert(try_open_fixture(&fixture, 3U));

    assert(fixture.repository.manifest.generation == 7U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(custom_at(&fixture, 0U)->item_id == 1U);
    assert(!custom_at(&fixture, 0U)->available);
    assert(custom_at(&fixture, 1U)->item_id == 2U);
    assert(custom_at(&fixture, 1U)->available);
    assert(strcmp(custom_at(&fixture, 1U)->title, "Latest") == 0);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
}

static void test_boot_corrupt_oldest_duplicate_preserves_both_blobs(void)
{
    fixture_t fixture;
    seed_duplicate_static_pair(&fixture);
    assert(fake_wallpaper_storage_corrupt_blob(
        &fixture.storage, "wp_00000001.bin", 0U));

    assert(try_open_fixture(&fixture, 3U));

    assert(fixture.repository.manifest.generation == 7U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(custom_at(&fixture, 0U)->item_id == 1U);
    assert(!custom_at(&fixture, 0U)->available);
    assert(custom_at(&fixture, 1U)->item_id == 2U);
    assert(custom_at(&fixture, 1U)->available);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
}

static void test_bad_oldest_duplicate_blocks_capacity_normalization(void)
{
    fixture_t fixture;
    seed_duplicate_static_pair(&fixture);
    assert(fake_wallpaper_storage_corrupt_blob(
        &fixture.storage, "wp_00000001.bin", 0U));

    assert(try_open_fixture(&fixture, 1U));

    assert(fixture.repository.active_manifest_slot == 0U);
    assert(fixture.repository.manifest.generation == 7U);
    assert(fixture.repository.manifest.next_item_id == 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(custom_at(&fixture, 0U)->item_id == 1U);
    assert(!custom_at(&fixture, 0U)->available);
    assert(custom_at(&fixture, 1U)->item_id == 2U);
    assert(custom_at(&fixture, 1U)->available);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
}

static void test_bad_oldest_duplicate_cannot_make_reservation_delete_good_copy(void)
{
    fixture_t fixture;
    seed_duplicate_static_pair(&fixture);
    assert(fake_wallpaper_storage_remove_blob(
        &fixture.storage, "wp_00000001.bin"));
    assert(try_open_fixture(&fixture, 3U));
    const uint64_t generation = fixture.repository.manifest.generation;
    const uint32_t revision =
        wallpaper_repository_catalog_revision(&fixture.repository);
    fake_wallpaper_storage_set_geometry(
        &fixture.storage,
        (uint64_t)CANONICAL_BLOB_BYTES * 2U +
            WALLPAPER_REPOSITORY_RESERVE_BYTES - 1U);

    assert(wallpaper_repository_reserve(
               &fixture.repository, CANONICAL_BLOB_BYTES,
               k_one_canonical_digest, 0U) ==
           WALLPAPER_REPOSITORY_RESERVE_FULL);

    assert(fixture.repository.manifest.generation == generation);
    assert(wallpaper_repository_catalog_revision(
               &fixture.repository) == revision);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(custom_at(&fixture, 0U)->item_id == 1U);
    assert(!custom_at(&fixture, 0U)->available);
    assert(custom_at(&fixture, 1U)->item_id == 2U);
    assert(custom_at(&fixture, 1U)->available);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    assert_reservation_cleared(&fixture.repository);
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

static void test_four_product_builtins_have_stable_ids_and_asset_keys(void)
{
    static const char *const expected_ids[] = {
        "eepaki",
        "home_wallpaper_1",
        "home_wallpaper_2",
        "home_wallpaper_3",
    };
    static const char *const expected_asset_keys[] = {
        "builtin/eepaki",
        "builtin/home-1",
        "builtin/home-2",
        "builtin/home-3",
    };

    fixture_t fixture;
    open_fixture(&fixture, 3U);
    assert(WALLPAPER_REPOSITORY_BUILTIN_COUNT == 4U);
    assert(wallpaper_repository_count() == 4U);
    assert(wallpaper_repository_total_count(&fixture.repository) == 4U);
    for (size_t index = 0U; index < 4U; ++index) {
        const wallpaper_entry_t *entry =
            wallpaper_repository_at(&fixture.repository, index);
        assert(entry != NULL);
        assert(entry->built_in);
        assert(entry->available);
        assert(entry->item_id ==
               WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + index + 1U);
        assert(strcmp(entry->id, expected_ids[index]) == 0);
        assert(strcmp(entry->blob_key, expected_asset_keys[index]) == 0);
    }
}

static void test_visible_catalog_filters_without_changing_durable_counts(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    const uint32_t opened_revision =
        wallpaper_repository_catalog_revision(&fixture.repository);
    assert(opened_revision != 0U);
    assert(wallpaper_repository_catalog_count(&fixture.repository) == 4U);

    assert(wallpaper_repository_delete(
               &fixture.repository,
               WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 1U) ==
           WALLPAPER_REPOSITORY_DELETE_OK);
    assert(wallpaper_repository_catalog_revision(&fixture.repository) !=
           opened_revision);
    assert(wallpaper_repository_catalog_count(&fixture.repository) == 3U);
    assert(wallpaper_repository_catalog_at(&fixture.repository, 0U)->item_id ==
           WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 2U);

    uint32_t custom_id = 0U;
    const uint32_t before_add =
        wallpaper_repository_catalog_revision(&fixture.repository);
    assert(add(&fixture, "Visible", "one", k_one_digest, &custom_id));
    assert(wallpaper_repository_catalog_revision(&fixture.repository) !=
           before_add);
    assert(wallpaper_repository_total_count(&fixture.repository) == 4U);
    assert(wallpaper_repository_catalog_count(&fixture.repository) == 4U);
    assert(wallpaper_repository_catalog_at(&fixture.repository, 3U)->item_id ==
           custom_id);

    fixture.repository.custom[0].available = false;
    assert(wallpaper_repository_total_count(&fixture.repository) == 4U);
    assert(wallpaper_repository_catalog_count(&fixture.repository) == 3U);
    assert(wallpaper_repository_catalog_at(&fixture.repository, 3U) == NULL);
    const uint32_t before_read =
        wallpaper_repository_catalog_revision(&fixture.repository);
    uint8_t byte = 0U;
    assert(!wallpaper_repository_read(
        &fixture.repository, custom_id, 0U, &byte, 1U));
    assert(wallpaper_repository_catalog_revision(&fixture.repository) ==
           before_read);
}

static void test_empty_repository_and_immutable_builtins(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    assert(WALLPAPER_REPOSITORY_BUILTIN_COUNT == 4U);
    assert(wallpaper_repository_count() == 4U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
    assert(wallpaper_repository_total_count(&fixture.repository) == 4U);
    const wallpaper_entry_t *first =
        wallpaper_repository_at(&fixture.repository, 0U);
    assert(first != NULL);
    assert(first->built_in);
    assert(first->available);
    assert(strcmp(first->id, "eepaki") == 0);
    assert(strcmp(first->title, "EEPaki") == 0);
    assert(strcmp(first->subtitle, "Built-in wallpaper") == 0);
    assert(wallpaper_repository_get(0U) == first);
    assert(wallpaper_repository_get(3U) != NULL);
    assert(wallpaper_repository_get(4U) == NULL);
    assert(wallpaper_repository_at(&fixture.repository, 4U) == NULL);
}

static void test_total_count_tracks_dynamic_custom_items(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    assert(wallpaper_repository_total_count(&fixture.repository) == 4U);

    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(wallpaper_repository_total_count(&fixture.repository) == 5U);

    assert(add(&fixture, "Two", "two", k_two_digest, &ignored));
    assert(add(&fixture, "Three", "three", k_three_digest, &ignored));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 3U);
    assert(wallpaper_repository_total_count(&fixture.repository) == 7U);
    assert(wallpaper_repository_at(&fixture.repository, 0U)->built_in);
    for (size_t index = 4U; index < 7U; ++index) {
        const wallpaper_entry_t *entry =
            wallpaper_repository_at(&fixture.repository, index);
        assert(entry != NULL);
        assert(!entry->built_in);
    }
}

static void test_default_and_dynamic_capacity_append_order_and_ids(void)
{
    wallpaper_repository_config_t defaults;
    wallpaper_repository_default_config(&defaults);
    assert(defaults.custom_capacity == WALLPAPER_MANIFEST_MAX_ITEMS);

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

    fake_wallpaper_storage_t storage;
    fake_wallpaper_storage_init(&storage);
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&storage);
    const eebadge_kv_store_t kv = fake_wallpaper_kv_store(&storage);
    wallpaper_repository_t repository;
    wallpaper_repository_config_t edge = {
        .custom_capacity = 0U, .blob_directory = "/wallpapers"};
    assert(!wallpaper_repository_open(
        &repository, &blobs, &kv, &edge));
    edge.custom_capacity = WALLPAPER_MANIFEST_MAX_ITEMS;
    assert(wallpaper_repository_open(
        &repository, &blobs, &kv, &edge));
    edge.custom_capacity = WALLPAPER_MANIFEST_MAX_ITEMS + 1U;
    assert(!wallpaper_repository_open(
        &repository, &blobs, &kv, &edge));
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
    uint32_t recovered_id = 0U;
    assert(add(
        &fixture, "Three", "three", k_three_digest, &recovered_id));
    assert(recovered_id == 3U);

    assert(fake_wallpaper_storage_corrupt_manifest(
        &fixture.storage, 1U, WALLPAPER_MANIFEST_CRC_OFFSET));
    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "One") == 0);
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
    if (failure == FAKE_WALLPAPER_FAIL_EVICTED_DELETE) {
        assert(committed);
    }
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
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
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
    assert(add(&eviction, "Two", "two", k_two_digest, &ignored));
    assert(fake_wallpaper_storage_blob_exists(
        &eviction.storage, "wp_00000001.bin"));
    reboot_fixture(&eviction, 1U);
    assert(!fake_wallpaper_storage_blob_exists(
        &eviction.storage, "wp_00000001.bin"));
}

static void test_listing_cleanup_reset_epoch_and_directory_binding(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    static const uint8_t orphan[] = {'x'};
    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "wp_87654321.bin", orphan, sizeof(orphan)));
    reboot_fixture(&fixture, 3U);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_87654321.bin"));
    reboot_fixture(&fixture, 3U);
    uint32_t high_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &high_id));
    assert(high_id == UINT32_C(87654322));
    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "wp_76543210.bin", orphan, sizeof(orphan)));
    assert(wallpaper_repository_factory_reset(&fixture.repository));
    reboot_fixture(&fixture, 3U);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_76543210.bin"));
    uint32_t reset_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &reset_id));
    assert(reset_id == 1U);

    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture.storage);
    const eebadge_kv_store_t kv =
        fake_wallpaper_kv_store(&fixture.storage);
    wallpaper_repository_config_t wrong = {
        .custom_capacity = 3U, .blob_directory = "/other"};
    wallpaper_repository_t repository;
    assert(!wallpaper_repository_open(
        &repository, &blobs, &kv, &wrong));
}

static void test_capacity_downshift_normalizes_fifo(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));
    assert(add(&fixture, "Two", "two", k_two_digest, &ignored));
    assert(add(&fixture, "Three", "three", k_three_digest, &ignored));
    reboot_fixture(&fixture, 1U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Three") == 0);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
}

static void test_exact_blob_integrity_controls_availability(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));
    assert(fake_wallpaper_storage_resize_blob(
        &fixture.storage, "wp_00000001.bin", 4U));
    reboot_fixture(&fixture, 3U);
    assert(!custom_at(&fixture, 0U)->available);

    fixture_t corrupt;
    open_fixture(&corrupt, 3U);
    assert(add(&corrupt, "One", "one", k_one_digest, &ignored));
    assert(fake_wallpaper_storage_corrupt_blob(
        &corrupt.storage, "wp_00000001.bin", 1U));
    reboot_fixture(&corrupt, 3U);
    assert(!custom_at(&corrupt, 0U)->available);

    fixture_t truncated;
    open_fixture(&truncated, 3U);
    assert(add(&truncated, "One", "one", k_one_digest, &ignored));
    assert(fake_wallpaper_storage_resize_blob(
        &truncated.storage, "wp_00000001.bin", 2U));
    reboot_fixture(&truncated, 3U);
    assert(!custom_at(&truncated, 0U)->available);

    fixture_t read_failed;
    open_fixture(&read_failed, 3U);
    assert(add(&read_failed, "One", "one", k_one_digest, &ignored));
    fake_wallpaper_storage_reboot(&read_failed.storage);
    fake_wallpaper_storage_fail_once(
        &read_failed.storage, FAKE_WALLPAPER_FAIL_DIGEST_READ);
    assert(try_open_fixture(&read_failed, 3U));
    assert(!custom_at(&read_failed, 0U)->available);
}

static void test_canonical_blob_recovery_uses_one_sequential_digest_session(void)
{
    fixture_t fixture;
    fake_wallpaper_storage_init(&fixture.storage);

    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 1U;
    manifest.item_count = 1U;
    manifest.next_item_id = 2U;
    manifest.items[0].item_id = 1U;
    manifest.items[0].byte_length = CANONICAL_BLOB_BYTES;
    strcpy(manifest.items[0].title, "Canonical");
    strcpy(manifest.items[0].blob_key, "wp_00000001.bin");
    memcpy(
        manifest.items[0].digest, k_canonical_zero_digest,
        sizeof(manifest.items[0].digest));
    seed_manifest(&fixture.storage, 0U, &manifest);
    fake_wallpaper_storage_reboot(&fixture.storage);

    eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture.storage);
    blobs.list = canonical_blob_list;
    blobs.read = reject_random_access_digest_read;
    blobs.read_sequential = canonical_blob_read_sequential;
    s_blob_read_calls = 0U;
    s_blob_sequential_calls = 0U;
    s_blob_sequential_chunks = 0U;
    s_blob_sequential_bytes = 0U;
    s_blob_sequential_max = 0U;
    const eebadge_kv_store_t kv =
        fake_wallpaper_kv_store(&fixture.storage);
    const wallpaper_repository_config_t config = {
        .custom_capacity = 3U,
        .blob_directory = "/wallpapers",
    };
    assert(wallpaper_repository_open(
        &fixture.repository, &blobs, &kv, &config));
    assert(wallpaper_repository_custom_count(
               &fixture.repository) == 1U);
    assert(custom_at(&fixture, 0U)->available);
    assert(s_blob_read_calls == 0U);
    assert(s_blob_sequential_calls == 1U);
    assert(s_blob_sequential_chunks ==
           (CANONICAL_BLOB_BYTES + 511U) / 512U);
    assert(s_blob_sequential_bytes == CANONICAL_BLOB_BYTES);
    assert(s_blob_sequential_max <= 512U);
}

static void seed_three_max_animation_manifest(
    fake_wallpaper_storage_t *storage)
{
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 1U;
    manifest.item_count = 3U;
    manifest.next_item_id = 4U;
    for (uint8_t index = 0U; index < manifest.item_count; ++index) {
        wallpaper_manifest_item_t *item = &manifest.items[index];
        item->item_id = (uint32_t)index + 1U;
        item->byte_length = MAX_ANIMATION_BLOB_BYTES;
        (void)snprintf(
            item->title, sizeof(item->title), "Animation %u", index + 1U);
        (void)snprintf(
            item->blob_key, sizeof(item->blob_key),
            "wp_%08u.bin", index + 1U);
        memcpy(item->digest, k_max_animation_digest, sizeof(item->digest));
        item->digest[sizeof(item->digest) - 1U] ^= index;
        item->media = (wallpaper_repository_media_t){
            .kind = WALLPAPER_MEDIA_ANIMATION,
            .package_version = 1U,
            .frame_count = 2U,
            .duration_ticks = 200U,
        };
    }
    seed_manifest(storage, 0U, &manifest);
}

static void reset_animation_cold_read_spy(void)
{
    s_animation_cold_read_calls = 0U;
    s_animation_cold_read_bytes = 0U;
    s_animation_cold_sequential_calls = 0U;
    s_animation_cold_sequential_bytes = 0U;
}

static void test_three_max_animation_cold_open_is_header_bounded(void)
{
    fixture_t fixture;
    fake_wallpaper_storage_init(&fixture.storage);
    seed_three_max_animation_manifest(&fixture.storage);
    fake_wallpaper_storage_reboot(&fixture.storage);
    eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture.storage);
    blobs.list = max_animation_blob_list;
    blobs.read = max_animation_blob_read;
    blobs.read_sequential = max_animation_blob_read_sequential;
    const eebadge_kv_store_t kv =
        fake_wallpaper_kv_store(&fixture.storage);
    const wallpaper_repository_config_t config = {
        .custom_capacity = 3U,
        .blob_directory = "/wallpapers",
    };

    s_animation_cold_list_count = 3U;
    s_animation_cold_short_index = 0U;
    s_animation_cold_bad_header_index = 0U;
    reset_animation_cold_read_spy();
    assert(wallpaper_repository_open(
        &fixture.repository, &blobs, &kv, &config));
    for (size_t index = 0U; index < 3U; ++index) {
        assert(custom_at(&fixture, index)->available);
    }
    fprintf(stdout,
            "animation_cold_open random_calls=%zu random_bytes=%zu "
            "sequential_calls=%zu sequential_bytes=%zu\n",
            s_animation_cold_read_calls, s_animation_cold_read_bytes,
            s_animation_cold_sequential_calls,
            s_animation_cold_sequential_bytes);
    assert(s_animation_cold_read_calls == 3U);
    assert(s_animation_cold_read_bytes <= 3U * sizeof(k_max_animation_header));
    assert(s_animation_cold_sequential_calls == 0U);
    assert(s_animation_cold_sequential_bytes == 0U);

    s_animation_cold_list_count = 2U;
    reset_animation_cold_read_spy();
    assert(wallpaper_repository_open(
        &fixture.repository, &blobs, &kv, &config));
    assert(!custom_at(&fixture, 2U)->available);
    assert(s_animation_cold_read_calls == 2U);

    s_animation_cold_list_count = 3U;
    s_animation_cold_short_index = 2U;
    reset_animation_cold_read_spy();
    assert(wallpaper_repository_open(
        &fixture.repository, &blobs, &kv, &config));
    assert(!custom_at(&fixture, 1U)->available);
    assert(s_animation_cold_read_calls == 2U);

    s_animation_cold_short_index = 0U;
    s_animation_cold_bad_header_index = 3U;
    reset_animation_cold_read_spy();
    assert(wallpaper_repository_open(
        &fixture.repository, &blobs, &kv, &config));
    assert(!custom_at(&fixture, 2U)->available);
    assert(s_animation_cold_read_calls == 3U);
    assert(s_animation_cold_read_bytes <= 3U * sizeof(k_max_animation_header));
}

static void test_crc_valid_manifest_rejects_invalid_media_tuples(void)
{
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 1U;
    manifest.item_count = 1U;
    manifest.next_item_id = 2U;
    manifest.items[0].item_id = 1U;
    manifest.items[0].byte_length = MAX_ANIMATION_BLOB_BYTES;
    strcpy(manifest.items[0].title, "Animation");
    strcpy(manifest.items[0].blob_key, "wp_00000001.bin");
    memcpy(
        manifest.items[0].digest, k_max_animation_digest,
        sizeof(manifest.items[0].digest));
    manifest.items[0].media = (wallpaper_repository_media_t){
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 1U,
        .frame_count = 2U,
        .duration_ticks = 200U,
    };
    uint8_t bytes[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t length = sizeof(bytes);
    assert(wallpaper_manifest_encode(&manifest, bytes, &length));

    const size_t record = WALLPAPER_MANIFEST_HEADER_BYTES;
    bytes[record + 153U] = 0U;
    reseal_serialized_manifest(bytes);
    wallpaper_manifest_t decoded;
    assert(!wallpaper_manifest_decode(&decoded, bytes, sizeof(bytes)));

    length = sizeof(bytes);
    assert(wallpaper_manifest_encode(&manifest, bytes, &length));
    put_u16_le(&bytes[record + 154U], 121U);
    reseal_serialized_manifest(bytes);
    assert(!wallpaper_manifest_decode(&decoded, bytes, sizeof(bytes)));

    length = sizeof(bytes);
    assert(wallpaper_manifest_encode(&manifest, bytes, &length));
    put_u32_le(&bytes[record + 156U], 199U);
    reseal_serialized_manifest(bytes);
    assert(!wallpaper_manifest_decode(&decoded, bytes, sizeof(bytes)));

    manifest.items[0].media = (wallpaper_repository_media_t){
        .kind = WALLPAPER_MEDIA_STATIC,
        .package_version = 0U,
        .frame_count = 1U,
        .duration_ticks = 0U,
    };
    manifest.items[0].byte_length = CANONICAL_BLOB_BYTES;
    length = sizeof(bytes);
    assert(wallpaper_manifest_encode(&manifest, bytes, &length));
    put_u32_le(&bytes[record + 4U], CANONICAL_BLOB_BYTES - 1U);
    reseal_serialized_manifest(bytes);
    assert(!wallpaper_manifest_decode(&decoded, bytes, sizeof(bytes)));
}

static void test_crc_valid_v1_manifest_rejects_short_static_blob(void)
{
    uint8_t bytes[TEST_V1_SERIALIZED_BYTES] = {0};
    uint8_t *const item = &bytes[TEST_V1_HEADER_BYTES];
    put_u32_le(&bytes[0], UINT32_C(0x57504d46));
    put_u16_le(&bytes[4], 1U);
    put_u16_le(&bytes[6], 1U);
    put_u64_le(&bytes[8], 1U);
    put_u32_le(&bytes[16], 2U);
    put_u32_le(&item[0], 1U);
    put_u32_le(&item[4], CANONICAL_BLOB_BYTES - 1U);
    memcpy(&item[8], "Legacy", sizeof("Legacy"));
    memcpy(&item[88], "wp_00000001.bin", sizeof("wp_00000001.bin"));
    memcpy(&item[120], k_one_digest, sizeof(k_one_digest));
    put_u32_le(
        &bytes[TEST_V1_CRC_OFFSET], test_crc32(bytes, sizeof(bytes)));

    wallpaper_manifest_t decoded;
    assert(!wallpaper_manifest_decode(&decoded, bytes, sizeof(bytes)));
}

static void assert_media_commit_rejected(
    size_t length, const wallpaper_repository_media_t *media)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    stage_verified_blob(
        &fixture, WALLPAPER_REPOSITORY_STAGING_KEY, "bad");
    uint32_t item_id = 0U;
    assert(!wallpaper_repository_commit_verified_media_staging(
        &fixture.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Invalid", length, k_one_digest, media, &item_id));
    assert(item_id == 0U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
}

static void test_repository_commit_rejects_invalid_media_tuples(void)
{
    wallpaper_repository_media_t media = {
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 0U,
        .frame_count = 2U,
        .duration_ticks = 200U,
    };
    assert_media_commit_rejected(1024U, &media);
    media.package_version = 1U;
    media.frame_count = 1U;
    assert_media_commit_rejected(1024U, &media);
    media.frame_count = 121U;
    assert_media_commit_rejected(1024U, &media);
    media.frame_count = 2U;
    media.duration_ticks = 199U;
    assert_media_commit_rejected(1024U, &media);
    media.duration_ticks = 12001U;
    assert_media_commit_rejected(1024U, &media);
    media.duration_ticks = 200U;
    assert_media_commit_rejected(103U, &media);
    assert_media_commit_rejected(MAX_ANIMATION_BLOB_BYTES + 1U, &media);
    media = (wallpaper_repository_media_t){
        .kind = WALLPAPER_MEDIA_STATIC,
        .package_version = 0U,
        .frame_count = 1U,
        .duration_ticks = 0U,
    };
    assert_media_commit_rejected(CANONICAL_BLOB_BYTES - 1U, &media);
}

static void test_manifest_serialization_rejects_malformed_and_ties_are_slot_zero(void)
{
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 5U;
    manifest.item_count = 1U;
    manifest.next_item_id = 2U;
    manifest.items[0].item_id = 1U;
    manifest.items[0].byte_length = CANONICAL_BLOB_BYTES;
    strcpy(manifest.items[0].title, "Zero");
    strcpy(manifest.items[0].blob_key, "wp_00000001.bin");
    memcpy(manifest.items[0].digest, k_one_digest, 32U);

    fake_wallpaper_storage_t storage;
    fake_wallpaper_storage_init(&storage);
    assert(fake_wallpaper_storage_put_blob(
        &storage, "wp_00000001.bin", (const uint8_t *)"one", 3U));
    seed_manifest(&storage, 0U, &manifest);
    strcpy(manifest.items[0].title, "One");
    seed_manifest(&storage, 1U, &manifest);
    const eebadge_blob_store_t blobs = fake_wallpaper_blob_store(&storage);
    const eebadge_kv_store_t kv = fake_wallpaper_kv_store(&storage);
    const wallpaper_repository_config_t config = {
        .custom_capacity = 3U, .blob_directory = "/wallpapers"};
    wallpaper_repository_t repository;
    assert(wallpaper_repository_open(
        &repository, &blobs, &kv, &config));
    assert(strcmp(
        wallpaper_repository_custom_at(&repository, 0U)->title, "Zero") == 0);

    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 1U;
    manifest.item_count = 1U;
    manifest.next_item_id = 2U;
    manifest.items[0].item_id = 1U;
    manifest.items[0].byte_length = CANONICAL_BLOB_BYTES;
    strcpy(manifest.items[0].title, "Safe");
    strcpy(manifest.items[0].blob_key, "wp_00000001.bin");
    memcpy(manifest.items[0].digest, k_one_digest, 32U);
    uint8_t raw[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t raw_length = sizeof(raw);
    assert(wallpaper_manifest_encode(&manifest, raw, &raw_length));
    memset(&raw[WALLPAPER_MANIFEST_ITEM0_TITLE_OFFSET], 'A',
           WALLPAPER_MANIFEST_TITLE_BYTES);
    reseal_serialized_manifest(raw);
    wallpaper_manifest_t decoded;
    assert(!wallpaper_manifest_decode(&decoded, raw, sizeof(raw)));
    raw_length = sizeof(raw);
    assert(wallpaper_manifest_encode(&manifest, raw, &raw_length));
    memcpy(&raw[WALLPAPER_MANIFEST_ITEM0_BLOB_KEY_OFFSET],
           "../hostile", sizeof("../hostile"));
    reseal_serialized_manifest(raw);
    assert(!wallpaper_manifest_decode(&decoded, raw, sizeof(raw)));

    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 1U;
    manifest.item_count = 2U;
    manifest.next_item_id = 3U;
    for (size_t index = 0U; index < 2U; ++index) {
        manifest.items[index].item_id = (uint32_t)index + 1U;
        manifest.items[index].byte_length = CANONICAL_BLOB_BYTES;
        strcpy(manifest.items[index].title, "Safe");
        snprintf(
            manifest.items[index].blob_key,
            sizeof(manifest.items[index].blob_key),
            "wp_%08lu.bin",
            (unsigned long)manifest.items[index].item_id);
        memcpy(manifest.items[index].digest, k_one_digest, 32U);
    }
    raw_length = sizeof(raw);
    assert(wallpaper_manifest_encode(&manifest, raw, &raw_length));
    put_u32_le(
        &raw[WALLPAPER_MANIFEST_HEADER_BYTES +
             WALLPAPER_MANIFEST_ITEM_BYTES],
        1U);
    reseal_serialized_manifest(raw);
    assert(!wallpaper_manifest_decode(&decoded, raw, sizeof(raw)));

    raw_length = sizeof(raw);
    assert(wallpaper_manifest_encode(&manifest, raw, &raw_length));
    put_u32_le(&raw[16], 2U);
    reseal_serialized_manifest(raw);
    assert(!wallpaper_manifest_decode(&decoded, raw, sizeof(raw)));

    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 1U;
    manifest.item_count = 1U;
    manifest.next_item_id = 2U;
    manifest.items[0].item_id = 1U;
    manifest.items[0].byte_length = CANONICAL_BLOB_BYTES;
    strcpy(manifest.items[0].title, "Safe");
    strcpy(manifest.items[0].blob_key, "wp_00000001.bin");
    memcpy(manifest.items[0].digest, k_one_digest, 32U);
    raw_length = sizeof(raw);
    assert(wallpaper_manifest_encode(&manifest, raw, &raw_length));
    raw[WALLPAPER_MANIFEST_ITEM0_TITLE_OFFSET + 8U] = 'X';
    reseal_serialized_manifest(raw);
    assert(!wallpaper_manifest_decode(&decoded, raw, sizeof(raw)));

    raw_length = sizeof(raw);
    assert(wallpaper_manifest_encode(&manifest, raw, &raw_length));
    raw[WALLPAPER_MANIFEST_HEADER_BYTES +
        WALLPAPER_MANIFEST_ITEM_BYTES] = 1U;
    reseal_serialized_manifest(raw);
    assert(!wallpaper_manifest_decode(&decoded, raw, sizeof(raw)));

    raw_length = sizeof(raw);
    assert(wallpaper_manifest_encode(&manifest, raw, &raw_length));
    memset(
        &raw[WALLPAPER_MANIFEST_ITEM0_BLOB_KEY_OFFSET +
             WALLPAPER_MANIFEST_BLOB_KEY_BYTES],
        0, WALLPAPER_MANIFEST_DIGEST_BYTES);
    reseal_serialized_manifest(raw);
    assert(wallpaper_manifest_decode(&decoded, raw, sizeof(raw)));
}

static void test_exhaustion_rejected_before_blob_io(void)
{
    fake_wallpaper_storage_t storage;
    fake_wallpaper_storage_init(&storage);
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = UINT64_MAX;
    seed_manifest(&storage, 0U, &manifest);
    const eebadge_blob_store_t blobs = fake_wallpaper_blob_store(&storage);
    const eebadge_kv_store_t kv = fake_wallpaper_kv_store(&storage);
    const wallpaper_repository_config_t config = {
        .custom_capacity = 3U, .blob_directory = "/wallpapers"};
    wallpaper_repository_t repository;
    assert(wallpaper_repository_open(
        &repository, &blobs, &kv, &config));
    const size_t before = storage.blob_backend_calls;
    uint32_t ignored = 0U;
    assert(!wallpaper_repository_add(
        &repository, "One", (const uint8_t *)"one", 3U,
        k_one_digest, &ignored));
    assert(storage.blob_backend_calls == before);

    fake_wallpaper_storage_init(&storage);
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 1U;
    manifest.item_count = 1U;
    manifest.next_item_id = UINT32_MAX;
    manifest.items[0].item_id = UINT32_MAX - 1U;
    manifest.items[0].byte_length = CANONICAL_BLOB_BYTES;
    strcpy(manifest.items[0].title, "Last");
    strcpy(manifest.items[0].blob_key, "wp_4294967294.bin");
    memcpy(manifest.items[0].digest, k_one_digest, 32U);
    seed_manifest(&storage, 1U, &manifest);
    assert(fake_wallpaper_storage_put_blob(
        &storage, "wp_4294967294.bin", (const uint8_t *)"one", 3U));
    const eebadge_blob_store_t id_blobs =
        fake_wallpaper_blob_store(&storage);
    const eebadge_kv_store_t id_kv =
        fake_wallpaper_kv_store(&storage);
    assert(wallpaper_repository_open(
        &repository, &id_blobs, &id_kv, &config));
    const size_t id_before = storage.blob_backend_calls;
    assert(!wallpaper_repository_add(
        &repository, "Two", (const uint8_t *)"two", 3U,
        k_two_digest, &ignored));
    assert(storage.blob_backend_calls == id_before);
}

static void test_listing_is_bounded(void)
{
    fake_wallpaper_storage_t storage;
    fake_wallpaper_storage_init(&storage);
    static const uint8_t byte = 1U;
    for (size_t index = 0U; index < 96U; ++index) {
        char key[32];
        snprintf(key, sizeof(key), "legacy_%02lu.dat",
                 (unsigned long)index);
        assert(fake_wallpaper_storage_put_blob(
            &storage, key, &byte, 1U));
    }
    const eebadge_blob_store_t blobs = fake_wallpaper_blob_store(&storage);
    const eebadge_kv_store_t kv = fake_wallpaper_kv_store(&storage);
    const wallpaper_repository_config_t config = {
        .custom_capacity = 3U, .blob_directory = "/wallpapers"};
    wallpaper_repository_t repository;
    assert(wallpaper_repository_open(
        &repository, &blobs, &kv, &config));
    for (size_t index = 0U; index < 96U; ++index) {
        char key[32];
        snprintf(key, sizeof(key), "legacy_%02lu.dat",
                 (unsigned long)index);
        assert(!fake_wallpaper_storage_blob_exists(&storage, key));
    }
}

static void test_recovery_cleanup_errors_fail_open_and_preserve_manifest(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 2U);
    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));
    static const uint8_t orphan[] = {'x'};
    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "old-format.wall", orphan, sizeof(orphan)));
    fake_wallpaper_storage_reboot(&fixture.storage);
    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_LIST);
    assert(!try_open_fixture(&fixture, 2U));
    fake_wallpaper_storage_reboot(&fixture.storage);
    assert(try_open_fixture(&fixture, 2U));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);

    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "old-format.wall", orphan, sizeof(orphan)));
    fake_wallpaper_storage_reboot(&fixture.storage);
    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_EVICTED_DELETE);
    assert(!try_open_fixture(&fixture, 2U));
    fake_wallpaper_storage_reboot(&fixture.storage);
    assert(try_open_fixture(&fixture, 2U));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
}

static void test_malformed_namespace_leaf_fails_closed(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 2U);
    static const uint8_t byte = 1U;
    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "bad..leaf", &byte, 1U));
    fake_wallpaper_storage_reboot(&fixture.storage);
    assert(!try_open_fixture(&fixture, 2U));
    assert(fake_wallpaper_storage_remove_blob(
        &fixture.storage, "bad..leaf"));
    assert(try_open_fixture(&fixture, 2U));

    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "bad..leaf", &byte, 1U));
    assert(!wallpaper_repository_factory_reset(
        &fixture.repository));
    assert(fake_wallpaper_storage_remove_blob(
        &fixture.storage, "bad..leaf"));
    assert(wallpaper_repository_factory_reset(
        &fixture.repository));
}

static void test_false_immutable_publish_is_cleaned_on_recovery(void)
{
    static const fake_wallpaper_failure_t failures[] = {
        FAKE_WALLPAPER_FAIL_IMMUTABLE_PARTIAL,
        FAKE_WALLPAPER_FAIL_IMMUTABLE_SOURCE_DELETE,
    };
    for (size_t index = 0U;
         index < sizeof(failures) / sizeof(failures[0]); ++index) {
        fixture_t fixture;
        open_fixture(&fixture, 2U);
        uint32_t ignored = 0U;
        assert(add(&fixture, "One", "one", k_one_digest, &ignored));
        fake_wallpaper_storage_fail_once(
            &fixture.storage, failures[index]);
        assert(!add(
            &fixture, "Two", "two", k_two_digest, &ignored));
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000002.bin"));
        reboot_fixture(&fixture, 2U);
        assert(wallpaper_repository_custom_count(
            &fixture.repository) == 1U);
        assert(strcmp(
            custom_at(&fixture, 0U)->title, "One") == 0);
        assert(!fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000002.bin"));
        assert(!fake_wallpaper_storage_blob_exists(
            &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
    }
}

static void test_reset_requires_complete_cleanup_and_confirming_relist(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 2U);
    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));
    static const uint8_t orphan[] = {'x'};
    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "legacy-reset.dat", orphan, sizeof(orphan)));
    assert(wallpaper_repository_reserve(
               &fixture.repository, CANONICAL_BLOB_BYTES,
               k_one_canonical_digest, ignored) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(fixture.repository.reservation_duplicate_item_id == ignored);
    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_LIST);
    assert(!wallpaper_repository_factory_reset(&fixture.repository));
    assert_reservation_cleared(&fixture.repository);
    reboot_fixture(&fixture, 2U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);

    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "legacy-reset.dat", orphan, sizeof(orphan)));
    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_EVICTED_DELETE);
    assert(!wallpaper_repository_factory_reset(&fixture.repository));
    reboot_fixture(&fixture, 2U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);

    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "legacy-reset.dat", orphan, sizeof(orphan)));
    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_SECOND_LIST);
    assert(!wallpaper_repository_factory_reset(&fixture.repository));
    reboot_fixture(&fixture, 2U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);

    for (size_t index = 0U; index < 96U; ++index) {
        char key[32];
        snprintf(key, sizeof(key), "reset-old-%02lu.dat",
                 (unsigned long)index);
        assert(fake_wallpaper_storage_put_blob(
            &fixture.storage, key, orphan, sizeof(orphan)));
    }
    assert(wallpaper_repository_factory_reset(&fixture.repository));
    for (size_t index = 0U; index < 96U; ++index) {
        char key[32];
        snprintf(key, sizeof(key), "reset-old-%02lu.dat",
                 (unsigned long)index);
        assert(!fake_wallpaper_storage_blob_exists(
            &fixture.storage, key));
    }
    reboot_fixture(&fixture, 2U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
}

static void assert_committed_snapshot_survives_cleanup_failure(
    fake_wallpaper_failure_t failure)
{
    fixture_t fixture;
    open_fixture(&fixture, 1U);
    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));
    fake_wallpaper_storage_fail_once(&fixture.storage, failure);
    assert(add(&fixture, "Two", "two", k_two_digest, &ignored));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Two") == 0);
    assert(custom_at(&fixture, 0U)->available);
    fake_wallpaper_storage_reboot(&fixture.storage);
    assert(try_open_fixture(&fixture, 1U));
    assert(strcmp(custom_at(&fixture, 0U)->title, "Two") == 0);
}

static void test_committed_snapshot_survives_cleanup_errors(void)
{
    assert_committed_snapshot_survives_cleanup_failure(
        FAKE_WALLPAPER_FAIL_LIST);
    assert_committed_snapshot_survives_cleanup_failure(
        FAKE_WALLPAPER_FAIL_EVICTED_DELETE);
}

static void test_title_is_bounded_before_blob_io(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 2U);
    char title[WALLPAPER_MANIFEST_TITLE_BYTES];
    memset(title, 'x', sizeof(title));
    const size_t before = fixture.storage.blob_backend_calls;
    uint32_t ignored = 0U;
    assert(!wallpaper_repository_add(
        &fixture.repository, title, (const uint8_t *)"one", 3U,
        k_one_digest, &ignored));
    assert(fixture.storage.blob_backend_calls == before);
}

static void test_verified_upload_is_adopted_without_copy_or_readback(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 2U);
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture.storage);
    static const char upload_key[] = "wp_upload.bin";
    static const uint8_t bytes[] = "one";
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &fixture.storage, upload_key, bytes, sizeof(bytes) - 1U,
        CANONICAL_BLOB_BYTES));
    assert(eebadge_blob_sync(&blobs, upload_key));

    const size_t before = fixture.storage.blob_backend_calls;
    uint32_t item_id = 0U;
    assert(wallpaper_repository_commit_verified_staging(
        &fixture.repository, upload_key, "One",
        CANONICAL_BLOB_BYTES, k_one_canonical_digest, &item_id));
    assert(item_id == 1U);
    assert(fixture.storage.blob_backend_calls - before == 2U);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, upload_key));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));

    reboot_fixture(&fixture, 2U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "One") == 0);
}

static void test_verified_upload_with_optional_empty_name_uses_default_title(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 2U);
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture.storage);
    static const char upload_key[] = "wp_upload.bin";
    static const uint8_t bytes[] = "one";
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &fixture.storage, upload_key, bytes, sizeof(bytes) - 1U,
        CANONICAL_BLOB_BYTES));
    assert(eebadge_blob_sync(&blobs, upload_key));

    uint32_t item_id = 0U;
    assert(wallpaper_repository_commit_verified_staging(
        &fixture.repository, upload_key, "",
        CANONICAL_BLOB_BYTES, k_one_canonical_digest, &item_id));
    assert(item_id == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Wallpaper") == 0);

    reboot_fixture(&fixture, 2U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Wallpaper") == 0);
}

static void test_zero_digest_is_canonical_metadata(void)
{
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 1U;
    manifest.item_count = 1U;
    manifest.next_item_id = 2U;
    manifest.items[0].item_id = 1U;
    manifest.items[0].byte_length = CANONICAL_BLOB_BYTES;
    strcpy(manifest.items[0].title, "Zero digest");
    strcpy(manifest.items[0].blob_key, "wp_00000001.bin");
    uint8_t bytes[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t length = sizeof(bytes);
    assert(wallpaper_manifest_encode(&manifest, bytes, &length));
    wallpaper_manifest_t decoded;
    assert(wallpaper_manifest_decode(&decoded, bytes, length));
    assert(memcmp(decoded.items[0].digest,
                  manifest.items[0].digest, 32U) == 0);
}

static void test_unsynced_staging_is_not_durable(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_STAGING_SYNC);
    uint32_t ignored = 0U;
    assert(!add(&fixture, "One", "one", k_one_digest, &ignored));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
    reboot_fixture(&fixture, 3U);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
}

static void test_internal_factory_reset(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));
    assert(add(&fixture, "Two", "two", k_two_digest, &ignored));
    assert(wallpaper_repository_reserve(
               &fixture.repository, 1024U, k_three_digest, ignored) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(wallpaper_repository_factory_reset(&fixture.repository));
    assert_reservation_cleared(&fixture.repository);
    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
    assert(wallpaper_repository_total_count(&fixture.repository) ==
           WALLPAPER_REPOSITORY_BUILTIN_COUNT);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
}

static void test_builtin_repository_id_is_stable(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    const wallpaper_entry_t *builtin =
        wallpaper_repository_at(&fixture.repository, 0U);
    assert(builtin != NULL);
    assert(builtin->item_id ==
           WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 1U);
}

static void test_builtin_delete_persists_and_factory_reset_restores(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    const uint32_t builtin_id =
        WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 1U;
    const uint16_t capacity = fixture.repository.config.custom_capacity;

    assert(wallpaper_repository_delete(
               &fixture.repository, builtin_id) ==
           WALLPAPER_REPOSITORY_DELETE_OK);
    assert(fixture.repository.hidden_builtin_mask == UINT32_C(1));
    assert(wallpaper_repository_total_count(&fixture.repository) == 3U);
    assert(wallpaper_repository_at(&fixture.repository, 0U)->item_id ==
           WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 2U);
    assert(fixture.repository.config.custom_capacity == capacity);
    const eebadge_kv_store_t kv =
        fake_wallpaper_kv_store(&fixture.storage);
    uint8_t encoded[8] = {0};
    size_t encoded_length = sizeof(encoded);
    assert(kv.get(
        kv.ctx, "wp_bi_hidden", encoded, &encoded_length));
    assert(encoded_length == sizeof(encoded));
    assert(encoded[0] == 1U);
    assert(encoded[1] == 0U && encoded[2] == 0U && encoded[3] == 0U);
    assert(encoded[4] == 1U);
    assert(encoded[5] == 0U && encoded[6] == 0U && encoded[7] == 0U);
    assert(wallpaper_repository_delete(
               &fixture.repository, builtin_id) ==
           WALLPAPER_REPOSITORY_DELETE_NOT_FOUND);

    reboot_fixture(&fixture, 3U);
    assert(fixture.repository.hidden_builtin_mask == UINT32_C(1));
    assert(wallpaper_repository_total_count(&fixture.repository) == 3U);
    assert(wallpaper_repository_factory_reset(&fixture.repository));
    assert(fixture.repository.hidden_builtin_mask == 0U);
    assert(wallpaper_repository_total_count(&fixture.repository) == 4U);
    assert(fixture.repository.config.custom_capacity == capacity);

    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_total_count(&fixture.repository) == 4U);
    assert(wallpaper_repository_at(&fixture.repository, 0U)->item_id ==
           builtin_id);
}

static void test_builtin_delete_storage_failures_preserve_memory_and_disk(void)
{
    static const fake_wallpaper_failure_t failures[] = {
        FAKE_WALLPAPER_FAIL_MANIFEST_WRITE,
        FAKE_WALLPAPER_FAIL_MANIFEST_READBACK,
        FAKE_WALLPAPER_FAIL_PUBLISH,
    };
    const uint32_t builtin_id =
        WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 1U;
    for (size_t index = 0U;
         index < sizeof(failures) / sizeof(failures[0]); ++index) {
        fixture_t fixture;
        open_fixture(&fixture, 3U);
        fake_wallpaper_storage_fail_once(
            &fixture.storage, failures[index]);
        assert(wallpaper_repository_delete(
                   &fixture.repository, builtin_id) ==
               WALLPAPER_REPOSITORY_DELETE_STORAGE_IO);
        assert(fixture.storage.discard_calls == 1U);
        assert(fixture.repository.hidden_builtin_mask == 0U);
        assert(wallpaper_repository_total_count(&fixture.repository) == 4U);

        reboot_fixture(&fixture, 3U);
        assert(fixture.repository.hidden_builtin_mask == 0U);
        assert(wallpaper_repository_total_count(&fixture.repository) == 4U);
    }
}

static void test_builtin_visibility_key_obeys_real_nvs_limit(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    const eebadge_kv_store_t kv =
        fake_wallpaper_kv_store(&fixture.storage);
    static const uint8_t byte = 1U;
    assert(kv.set(
        kv.ctx, "123456789012345", &byte, sizeof(byte)));
    assert(!kv.set(
        kv.ctx, "1234567890123456", &byte, sizeof(byte)));

    assert(wallpaper_repository_delete(
               &fixture.repository,
               WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 1U) ==
           WALLPAPER_REPOSITORY_DELETE_OK);
    assert(strlen(fixture.storage.last_kv_key) <=
           EEBADGE_PERSISTED_KEY_MAX_CHARS);
    assert(strcmp(fixture.storage.last_kv_key, "wp_bi_hidden") == 0);
    assert(wallpaper_repository_factory_reset(&fixture.repository));
    assert(strlen(fixture.storage.last_kv_key) <=
           EEBADGE_PERSISTED_KEY_MAX_CHARS);
    assert(strcmp(fixture.storage.last_kv_key, "wp_bi_hidden") == 0);
}

static void test_custom_delete_publishes_generation_and_cleans_blob(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t item_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &item_id));
    const uint64_t generation = fixture.repository.manifest.generation;
    char blob_key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
    memcpy(blob_key, custom_at(&fixture, 0U)->blob_key, sizeof(blob_key));

    assert(wallpaper_repository_delete(
               &fixture.repository, item_id) ==
           WALLPAPER_REPOSITORY_DELETE_OK);
    assert(fixture.repository.manifest.generation == generation + 1U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, blob_key));

    reboot_fixture(&fixture, 3U);
    assert(fixture.repository.manifest.generation == generation + 1U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, blob_key));
}

static void test_custom_delete_publish_failures_preserve_item_and_blob(void)
{
    static const fake_wallpaper_failure_t failures[] = {
        FAKE_WALLPAPER_FAIL_MANIFEST_WRITE,
        FAKE_WALLPAPER_FAIL_MANIFEST_READBACK,
        FAKE_WALLPAPER_FAIL_PUBLISH,
    };
    for (size_t index = 0U;
         index < sizeof(failures) / sizeof(failures[0]); ++index) {
        fixture_t fixture;
        open_fixture(&fixture, 3U);
        uint32_t item_id = 0U;
        assert(add(&fixture, "One", "one", k_one_digest, &item_id));
        const uint64_t generation = fixture.repository.manifest.generation;
        char blob_key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
        memcpy(blob_key, custom_at(&fixture, 0U)->blob_key, sizeof(blob_key));

        fake_wallpaper_storage_fail_once(
            &fixture.storage, failures[index]);
        assert(wallpaper_repository_delete(
                   &fixture.repository, item_id) ==
               WALLPAPER_REPOSITORY_DELETE_STORAGE_IO);
        assert(fixture.repository.manifest.generation == generation);
        assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
        assert(custom_at(&fixture, 0U)->item_id == item_id);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, blob_key));

        reboot_fixture(&fixture, 3U);
        assert(fixture.repository.manifest.generation == generation);
        assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
        assert(custom_at(&fixture, 0U)->item_id == item_id);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, blob_key));
    }
}

static void test_failed_custom_delete_is_not_committed_by_later_kv_commit(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t item_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &item_id));

    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_PUBLISH);
    assert(wallpaper_repository_delete(
               &fixture.repository, item_id) ==
           WALLPAPER_REPOSITORY_DELETE_STORAGE_IO);
    assert(wallpaper_repository_delete(
               &fixture.repository,
               WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 1U) ==
           WALLPAPER_REPOSITORY_DELETE_OK);

    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(custom_at(&fixture, 0U)->item_id == item_id);
    assert(wallpaper_repository_total_count(&fixture.repository) == 4U);
}

static void test_failed_delete_discards_pending_before_shared_commit(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t item_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &item_id));
    static const fake_wallpaper_failure_t failures[] = {
        FAKE_WALLPAPER_FAIL_PUBLISH,
        FAKE_WALLPAPER_FAIL_MANIFEST_WRITE,
        FAKE_WALLPAPER_FAIL_PUBLISH,
    };
    fake_wallpaper_storage_fail_sequence(
        &fixture.storage, failures,
        sizeof(failures) / sizeof(failures[0]));

    assert(wallpaper_repository_delete(
               &fixture.repository, item_id) ==
           WALLPAPER_REPOSITORY_DELETE_STORAGE_IO);
    assert(fixture.storage.discard_calls == 1U);
    assert(!fixture.storage.kv_set_pending);

    const eebadge_kv_store_t shared =
        fake_wallpaper_kv_store(&fixture.storage);
    assert(shared.commit(shared.ctx));
    reboot_fixture(&fixture, 3U);
    assert(fixture.repository.manifest.generation == 1U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(custom_at(&fixture, 0U)->item_id == item_id);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
}

static void test_discard_reopen_failure_closes_all_shared_kv_copies(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t item_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &item_id));
    static const fake_wallpaper_failure_t failures[] = {
        FAKE_WALLPAPER_FAIL_PUBLISH,
        FAKE_WALLPAPER_FAIL_DISCARD_REOPEN,
    };
    fake_wallpaper_storage_fail_sequence(
        &fixture.storage, failures,
        sizeof(failures) / sizeof(failures[0]));

    assert(wallpaper_repository_delete(
               &fixture.repository, item_id) ==
           WALLPAPER_REPOSITORY_DELETE_STORAGE_IO);
    assert(!fixture.storage.kv_open);
    const eebadge_kv_store_t shared =
        fake_wallpaper_kv_store(&fixture.storage);
    uint8_t byte = 0U;
    size_t length = sizeof(byte);
    assert(!shared.get(
        shared.ctx, "wp_manifest_0", &byte, &length));
    assert(!shared.set(
        shared.ctx, "owner", &byte, sizeof(byte)));
    assert(!shared.erase(shared.ctx, "owner"));
    assert(!shared.commit(shared.ctx));

    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(custom_at(&fixture, 0U)->item_id == item_id);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
}

static void test_failed_builtin_delete_is_not_committed_by_later_kv_commit(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    const uint32_t builtin_id =
        WALLPAPER_REPOSITORY_BUILTIN_ID_BASE + 1U;

    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_PUBLISH);
    assert(wallpaper_repository_delete(
               &fixture.repository, builtin_id) ==
           WALLPAPER_REPOSITORY_DELETE_STORAGE_IO);
    uint32_t item_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &item_id));

    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_total_count(&fixture.repository) == 5U);
    assert(wallpaper_repository_at(&fixture.repository, 0U)->item_id ==
           builtin_id);
}

static void test_delete_publishes_to_actual_inactive_manifest_slot(void)
{
    fixture_t fixture;
    fake_wallpaper_storage_init(&fixture.storage);
    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "wp_00000001.bin",
        (const uint8_t *)"one", 3U));

    wallpaper_manifest_t active;
    wallpaper_manifest_initialize(&active);
    active.generation = 5U;
    active.item_count = 1U;
    active.next_item_id = 2U;
    active.items[0].item_id = 1U;
    active.items[0].byte_length = CANONICAL_BLOB_BYTES;
    strcpy(active.items[0].title, "Active");
    strcpy(active.items[0].blob_key, "wp_00000001.bin");
    memcpy(active.items[0].digest, k_one_digest, 32U);
    seed_manifest(&fixture.storage, 0U, &active);

    wallpaper_manifest_t stale = active;
    stale.generation = 4U;
    strcpy(stale.items[0].title, "Stale");
    seed_manifest(&fixture.storage, 1U, &stale);
    assert(try_open_fixture(&fixture, 3U));
    assert(fixture.repository.active_manifest_slot == 0U);

    assert(wallpaper_repository_delete(
               &fixture.repository, 1U) ==
           WALLPAPER_REPOSITORY_DELETE_OK);
    assert(fixture.repository.active_manifest_slot == 1U);
    assert(fake_wallpaper_storage_corrupt_manifest(
        &fixture.storage, 1U, 0U));

    reboot_fixture(&fixture, 3U);
    assert(fixture.repository.manifest.generation == 5U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(custom_at(&fixture, 0U)->item_id == 1U);
}

static void test_custom_delete_cleanup_failure_is_committed_and_retried(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t item_id = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &item_id));
    char blob_key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
    memcpy(blob_key, custom_at(&fixture, 0U)->blob_key, sizeof(blob_key));

    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_EVICTED_DELETE);
    assert(wallpaper_repository_delete(
               &fixture.repository, item_id) ==
           WALLPAPER_REPOSITORY_DELETE_OK);
    assert(fixture.repository.cleanup_pending);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, blob_key));

    reboot_fixture(&fixture, 3U);
    assert(!fixture.repository.cleanup_pending);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, blob_key));
}

static void test_delete_missing_custom_id_returns_not_found(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    assert(wallpaper_repository_delete(
               &fixture.repository, UINT32_C(1234)) ==
           WALLPAPER_REPOSITORY_DELETE_NOT_FOUND);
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

static void test_repository_probe_error_fails_closed(void)
{
    fixture_t fixture;
    fake_wallpaper_storage_init(&fixture.storage);
    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_KV_PROBE);
    assert(!try_open_fixture(&fixture, 3U));
}

static void test_manifest_startup_matrix(void)
{
    fixture_t fixture;
    fake_wallpaper_storage_init(&fixture.storage);
    assert(try_open_fixture(&fixture, 3U));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 0U);

    fake_wallpaper_storage_init(&fixture.storage);
    wallpaper_manifest_t valid;
    wallpaper_manifest_initialize(&valid);
    valid.generation = 7U;
    seed_manifest(&fixture.storage, 0U, &valid);
    wallpaper_manifest_t corrupt;
    wallpaper_manifest_initialize(&corrupt);
    corrupt.generation = 8U;
    seed_manifest(&fixture.storage, 1U, &corrupt);
    assert(fake_wallpaper_storage_corrupt_manifest(
        &fixture.storage, 1U, WALLPAPER_MANIFEST_CRC_OFFSET));
    assert(try_open_fixture(&fixture, 3U));
    assert(fixture.repository.manifest.generation == 7U);

    fake_wallpaper_storage_init(&fixture.storage);
    seed_manifest(&fixture.storage, 0U, &corrupt);
    assert(fake_wallpaper_storage_corrupt_manifest(
        &fixture.storage, 0U, WALLPAPER_MANIFEST_CRC_OFFSET));
    assert(!try_open_fixture(&fixture, 3U));
}

static void test_v1_manifest_migrates_to_v2_after_media_commit(void)
{
    fixture_t fixture;
    fake_wallpaper_storage_init(&fixture.storage);
    assert(put_durable_zero_padded_blob(
        &fixture.storage, "wp_00000001.bin", "one"));
    seed_v1_static_manifest(
        &fixture.storage, 0U, 1U, 1U, "One", k_one_canonical_digest);
    assert(try_open_fixture(&fixture, 3U));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(custom_at(&fixture, 0U)->media.kind == WALLPAPER_MEDIA_STATIC);
    assert(custom_at(&fixture, 0U)->media.package_version == 0U);
    assert(custom_at(&fixture, 0U)->media.frame_count == 1U);
    assert(custom_at(&fixture, 0U)->media.duration_ticks == 0U);

    const eebadge_kv_store_t kv = fake_wallpaper_kv_store(&fixture.storage);
    uint8_t v1_bytes[TEST_V1_SERIALIZED_BYTES];
    size_t v1_length = sizeof(v1_bytes);
    assert(kv.get(kv.ctx, "wp_manifest_0", v1_bytes, &v1_length));
    assert(v1_length == sizeof(v1_bytes));

    const wallpaper_repository_media_t animation = {
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 1U,
        .frame_count = 2U,
        .duration_ticks = 200U,
    };
    stage_verified_blob(&fixture, WALLPAPER_REPOSITORY_STAGING_KEY, "two");
    uint32_t animation_id = 0U;
    assert(wallpaper_repository_commit_verified_media_staging(
        &fixture.repository, WALLPAPER_REPOSITORY_STAGING_KEY, "Blink",
        104U, k_two_digest, &animation, &animation_id));
    assert(animation_id == 2U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(WALLPAPER_MANIFEST_ITEM_BYTES == TEST_V1_ITEM_BYTES + 8U);
    assert(WALLPAPER_MANIFEST_SERIALIZED_BYTES ==
           TEST_V1_SERIALIZED_BYTES +
               WALLPAPER_MANIFEST_MAX_ITEMS * 8U);
    uint8_t v2_bytes[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t v2_length = sizeof(v2_bytes);
    assert(kv.get(kv.ctx, "wp_manifest_1", v2_bytes, &v2_length));
    assert(v2_length == sizeof(v2_bytes));
    assert(custom_at(&fixture, 1U)->media.kind == WALLPAPER_MEDIA_ANIMATION);
    assert(custom_at(&fixture, 1U)->media.package_version == 1U);
    assert(custom_at(&fixture, 1U)->media.frame_count == 2U);
    assert(custom_at(&fixture, 1U)->media.duration_ticks == 200U);

    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(custom_at(&fixture, 0U)->media.kind == WALLPAPER_MEDIA_STATIC);
    assert(custom_at(&fixture, 1U)->media.kind == WALLPAPER_MEDIA_ANIMATION);
}

static void test_mixed_media_fifo_and_v1_recovery_preserve_static_blob(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t ignored = 0U;
    assert(add(&fixture, "One", "one", k_one_digest, &ignored));

    const wallpaper_repository_media_t animation = {
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 1U,
        .frame_count = 2U,
        .duration_ticks = 200U,
    };
    stage_verified_blob(&fixture, WALLPAPER_REPOSITORY_STAGING_KEY, "two");
    assert(wallpaper_repository_commit_verified_media_staging(
        &fixture.repository, WALLPAPER_REPOSITORY_STAGING_KEY, "Blink",
        104U, k_two_digest, &animation, &ignored));
    assert(add(&fixture, "Three", "three", k_three_digest, &ignored));
    stage_verified_blob(&fixture, WALLPAPER_REPOSITORY_STAGING_KEY, "four");
    assert(wallpaper_repository_commit_verified_media_staging(
        &fixture.repository, WALLPAPER_REPOSITORY_STAGING_KEY, "Pulse",
        104U, k_four_digest, &animation, &ignored));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 3U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Blink") == 0);
    assert(custom_at(&fixture, 0U)->media.kind == WALLPAPER_MEDIA_ANIMATION);
    assert(strcmp(custom_at(&fixture, 1U)->title, "Three") == 0);
    assert(custom_at(&fixture, 1U)->media.kind == WALLPAPER_MEDIA_STATIC);
    assert(strcmp(custom_at(&fixture, 2U)->title, "Pulse") == 0);
    assert(custom_at(&fixture, 2U)->media.kind == WALLPAPER_MEDIA_ANIMATION);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));

    fixture_t recovery;
    fake_wallpaper_storage_init(&recovery.storage);
    assert(put_durable_zero_padded_blob(
        &recovery.storage, "wp_00000001.bin", "one"));
    seed_v1_static_manifest(
        &recovery.storage, 0U, 1U, 1U, "One", k_one_canonical_digest);
    assert(try_open_fixture(&recovery, 3U));
    stage_verified_blob(&recovery, WALLPAPER_REPOSITORY_STAGING_KEY, "two");
    assert(wallpaper_repository_commit_verified_media_staging(
        &recovery.repository, WALLPAPER_REPOSITORY_STAGING_KEY, "Blink",
        104U, k_two_digest, &animation, &ignored));
    assert(fake_wallpaper_storage_corrupt_manifest(&recovery.storage, 1U, 0U));
    reboot_fixture(&recovery, 3U);
    assert(wallpaper_repository_custom_count(&recovery.repository) == 1U);
    assert(strcmp(custom_at(&recovery, 0U)->title, "One") == 0);
    assert(custom_at(&recovery, 0U)->media.kind == WALLPAPER_MEDIA_STATIC);
    assert(fake_wallpaper_storage_blob_exists(
        &recovery.storage, "wp_00000001.bin"));
}

static void test_v1_open_normalization_is_manifest_read_only(void)
{
    fixture_t fixture;
    fake_wallpaper_storage_init(&fixture.storage);
    assert(put_durable_zero_padded_blob(
        &fixture.storage, "wp_00000001.bin", "one"));
    assert(put_durable_zero_padded_blob(
        &fixture.storage, "wp_00000002.bin", "two"));
    assert(put_durable_zero_padded_blob(
        &fixture.storage, "wp_00000003.bin", "three"));
    assert(put_durable_zero_padded_blob(
        &fixture.storage, "wp_00000004.bin", "four"));
    seed_v1_static_manifest_with_four_items(&fixture.storage, 0U);

    assert(try_open_fixture(&fixture, 3U));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 3U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Two") == 0);
    assert(strcmp(custom_at(&fixture, 1U)->title, "Three") == 0);
    assert(strcmp(custom_at(&fixture, 2U)->title, "Four") == 0);
    assert(custom_at(&fixture, 0U)->available);
    assert(custom_at(&fixture, 1U)->available);
    assert(custom_at(&fixture, 2U)->available);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));

    const eebadge_kv_store_t kv = fake_wallpaper_kv_store(&fixture.storage);
    uint8_t bytes[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t length = sizeof(bytes);
    assert(kv.get(kv.ctx, "wp_manifest_0", bytes, &length));
    assert(length == TEST_V1_SERIALIZED_BYTES);
    length = sizeof(bytes);
    assert(!kv.get(kv.ctx, "wp_manifest_1", bytes, &length));

    reboot_fixture(&fixture, 3U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 3U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Two") == 0);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    length = sizeof(bytes);
    assert(kv.get(kv.ctx, "wp_manifest_0", bytes, &length));
    assert(length == TEST_V1_SERIALIZED_BYTES);
    length = sizeof(bytes);
    assert(!kv.get(kv.ctx, "wp_manifest_1", bytes, &length));
}

static void test_v1_high_watermark_survives_read_only_reboot(void)
{
    fixture_t fixture;
    fake_wallpaper_storage_init(&fixture.storage);
    assert(put_durable_zero_padded_blob(
        &fixture.storage, "wp_00000001.bin", "one"));
    assert(fake_wallpaper_storage_put_blob(
        &fixture.storage, "wp_00000050.bin",
        (const uint8_t *)"orphan", 6U));
    seed_v1_static_manifest(
        &fixture.storage, 0U, 1U, 1U, "One", k_one_canonical_digest);

    assert(try_open_fixture(&fixture, 3U));
    assert(fixture.repository.manifest.next_item_id == 51U);
    assert(custom_at(&fixture, 0U)->available);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000050.bin"));

    const eebadge_kv_store_t kv = fake_wallpaper_kv_store(&fixture.storage);
    uint8_t bytes[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    size_t length = sizeof(bytes);
    assert(kv.get(kv.ctx, "wp_manifest_0", bytes, &length));
    assert(length == TEST_V1_SERIALIZED_BYTES);
    length = sizeof(bytes);
    assert(!kv.get(kv.ctx, "wp_manifest_1", bytes, &length));

    reboot_fixture(&fixture, 3U);
    assert(fixture.repository.manifest.next_item_id == 51U);
    assert(custom_at(&fixture, 0U)->available);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000050.bin"));
    length = sizeof(bytes);
    assert(kv.get(kv.ctx, "wp_manifest_0", bytes, &length));
    assert(length == TEST_V1_SERIALIZED_BYTES);
    length = sizeof(bytes);
    assert(!kv.get(kv.ctx, "wp_manifest_1", bytes, &length));

    uint32_t item_id = 0U;
    assert(add(&fixture, "Two", "two", k_two_digest, &item_id));
    assert(item_id == 51U);
    assert(strcmp(custom_at(&fixture, 1U)->blob_key, "wp_00000051.bin") == 0);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000050.bin"));
    length = sizeof(bytes);
    assert(kv.get(kv.ctx, "wp_manifest_1", bytes, &length));
    assert(length == WALLPAPER_MANIFEST_SERIALIZED_BYTES);

    reboot_fixture(&fixture, 3U);
    assert(custom_at(&fixture, 0U)->item_id == 1U);
    assert(custom_at(&fixture, 1U)->item_id == 51U);
}

static void test_runtime_capacity_and_reservation_boundaries(void)
{
    fixture_t fixture;
    open_fixture(&fixture, WALLPAPER_MANIFEST_MAX_ITEMS);

    wallpaper_repository_space_t space =
        wallpaper_repository_space(&fixture.repository, 0U);
    assert(space.total_bytes == UINT64_C(7) * 1024U * 1024U);
    assert(space.free_bytes == space.total_bytes);
    assert(space.max_acceptable_bytes == MAX_ANIMATION_BLOB_BYTES);
    assert(space.item_limit == WALLPAPER_MANIFEST_MAX_ITEMS);
    assert(space.item_count == 0U);

    assert(wallpaper_repository_reserve(
        &fixture.repository, MAX_ANIMATION_BLOB_BYTES,
        k_one_digest, 0U) == WALLPAPER_REPOSITORY_RESERVE_OK);
    space = wallpaper_repository_space(&fixture.repository, 0U);
    assert(space.reservation_active);
    assert(space.staging_expected_bytes == MAX_ANIMATION_BLOB_BYTES);
    assert(wallpaper_repository_release_reservation(&fixture.repository));
    assert(!wallpaper_repository_space(&fixture.repository, 0U)
                .reservation_active);

    fake_wallpaper_storage_set_geometry(
        &fixture.storage,
        MAX_ANIMATION_BLOB_BYTES + WALLPAPER_REPOSITORY_RESERVE_BYTES - 1U);
    assert(wallpaper_repository_reserve(
        &fixture.repository, MAX_ANIMATION_BLOB_BYTES,
        k_one_digest, 0U) ==
           WALLPAPER_REPOSITORY_RESERVE_FULL);
    fake_wallpaper_storage_set_geometry(
        &fixture.storage,
        MAX_ANIMATION_BLOB_BYTES + WALLPAPER_REPOSITORY_RESERVE_BYTES);
    assert(wallpaper_repository_reserve(
        &fixture.repository, MAX_ANIMATION_BLOB_BYTES,
        k_one_digest, 0U) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(wallpaper_repository_release_reservation(&fixture.repository));
    assert(wallpaper_repository_reserve(
        &fixture.repository, MAX_ANIMATION_BLOB_BYTES + 1U,
        k_one_digest, 0U) ==
           WALLPAPER_REPOSITORY_RESERVE_INVALID);

    fake_wallpaper_storage_set_geometry(
        &fixture.storage, UINT64_C(23) * 1024U * 1024U);
    space = wallpaper_repository_space(&fixture.repository, 0U);
    assert(space.total_bytes == UINT64_C(23) * 1024U * 1024U);
    assert(space.max_acceptable_bytes == MAX_ANIMATION_BLOB_BYTES);
    fake_wallpaper_storage_set_geometry(
        &fixture.storage, UINT64_C(27) * 1024U * 1024U);
    assert(wallpaper_repository_space(&fixture.repository, 0U)
               .total_bytes == UINT64_C(27) * 1024U * 1024U);
}

static uint32_t commit_large_animation(
    fixture_t *fixture, const char *title, uint32_t length)
{
    static const wallpaper_repository_media_t media = {
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 1U,
        .frame_count = 2U,
        .duration_ticks = 200U,
    };
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &fixture->storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        (const uint8_t *)"x", 1U, length));
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture->storage);
    assert(eebadge_blob_sync(
        &blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES];
    memcpy(digest, k_one_digest, sizeof(digest));
    for (size_t index = 0U; title[index] != '\0'; ++index) {
        digest[index % sizeof(digest)] ^= (uint8_t)title[index];
    }
    uint32_t item_id = 0U;
    assert(wallpaper_repository_commit_verified_media_staging(
        &fixture->repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        title, length, digest, &media, &item_id));
    return item_id;
}

static uint32_t commit_animation_with_content(
    fixture_t *fixture, const char *title, uint32_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES],
    const wallpaper_repository_media_t *media)
{
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &fixture->storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        (const uint8_t *)"x", 1U, length));
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture->storage);
    assert(eebadge_blob_sync(
        &blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    uint32_t item_id = 0U;
    assert(wallpaper_repository_commit_verified_media_staging(
        &fixture->repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        title, length, digest, media, &item_id));
    return item_id;
}

static void test_verified_static_reupload_is_idempotent(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t first_id = 0U;
    uint32_t repeated_id = 0U;
    assert(add(&fixture, "Original", "one", k_one_digest, &first_id));
    assert(add(&fixture, "Renamed", "one", k_one_digest, &repeated_id));
    assert(first_id == 1U);
    assert(repeated_id == first_id);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Renamed") == 0);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));

    const uint64_t generation = fixture.repository.manifest.generation;
    assert(add(&fixture, "Renamed", "one", k_one_digest, &repeated_id));
    assert(repeated_id == first_id);
    assert(fixture.repository.manifest.generation == generation);
}

static void test_verified_animation_reupload_is_idempotent_by_length_and_digest(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    const wallpaper_repository_media_t first_media = {
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 1U,
        .frame_count = 2U,
        .duration_ticks = 200U,
    };
    const wallpaper_repository_media_t latest_media = {
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 1U,
        .frame_count = 2U,
        .duration_ticks = 240U,
    };
    const uint32_t first = commit_animation_with_content(
        &fixture, "Pulse", 104U, k_animation_104_x_digest, &first_media);
    const uint32_t repeated = commit_animation_with_content(
        &fixture, "Pulse renamed", 104U,
        k_animation_104_x_digest, &latest_media);
    const uint32_t different_length = commit_animation_with_content(
        &fixture, "Longer", 105U,
        k_animation_104_x_digest, &latest_media);
    assert(first == 1U);
    assert(repeated == first);
    assert(different_length == 2U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Pulse renamed") == 0);
    assert(custom_at(&fixture, 0U)->media.duration_ticks == 240U);
}

static void test_static_duplicate_commit_rejects_missing_canonical(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t first_id = 0U;
    assert(add(&fixture, "Original", "one", k_one_digest, &first_id));
    assert(first_id == 1U);
    assert(fake_wallpaper_storage_remove_blob(
        &fixture.storage, "wp_00000001.bin"));
    reboot_fixture(&fixture, 3U);
    assert(!custom_at(&fixture, 0U)->available);
    assert(wallpaper_repository_reserve(
               &fixture.repository, CANONICAL_BLOB_BYTES,
               k_one_canonical_digest, 0U) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        (const uint8_t *)"one", 3U, CANONICAL_BLOB_BYTES));
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture.storage);
    assert(eebadge_blob_sync(
        &blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    const uint64_t generation = fixture.repository.manifest.generation;
    const uint32_t revision =
        wallpaper_repository_catalog_revision(&fixture.repository);
    const uint8_t active_slot = fixture.repository.active_manifest_slot;
    uint32_t item_id = UINT32_C(0xa5a5a5a5);

    assert(!wallpaper_repository_commit_verified_staging(
        &fixture.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Original", CANONICAL_BLOB_BYTES,
        k_one_canonical_digest, &item_id));

    assert(item_id == UINT32_C(0xa5a5a5a5));
    assert(fixture.repository.manifest.generation == generation);
    assert(wallpaper_repository_catalog_revision(
               &fixture.repository) == revision);
    assert(fixture.repository.active_manifest_slot == active_slot);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Original") == 0);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    assert(fixture.repository.reservation_active);
}

static void test_animation_duplicate_commit_rejects_corrupt_canonical(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    const wallpaper_repository_media_t original_media = {
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 1U,
        .frame_count = 2U,
        .duration_ticks = 200U,
    };
    const wallpaper_repository_media_t latest_media = {
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 1U,
        .frame_count = 2U,
        .duration_ticks = 240U,
    };
    const uint32_t first_id = commit_animation_with_content(
        &fixture, "Pulse", 104U,
        k_animation_104_x_digest, &original_media);
    assert(first_id == 1U);
    assert(fake_wallpaper_storage_corrupt_blob(
        &fixture.storage, "wp_00000001.bin", 0U));
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        (const uint8_t *)"x", 1U, 104U));
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture.storage);
    assert(eebadge_blob_sync(
        &blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    const uint64_t generation = fixture.repository.manifest.generation;
    const uint32_t revision =
        wallpaper_repository_catalog_revision(&fixture.repository);
    const uint8_t active_slot = fixture.repository.active_manifest_slot;
    uint32_t item_id = UINT32_C(0x5a5a5a5a);

    assert(!wallpaper_repository_commit_verified_media_staging(
        &fixture.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Pulse renamed", 104U, k_animation_104_x_digest,
        &latest_media, &item_id));

    assert(item_id == UINT32_C(0x5a5a5a5a));
    assert(fixture.repository.manifest.generation == generation);
    assert(wallpaper_repository_catalog_revision(
               &fixture.repository) == revision);
    assert(fixture.repository.active_manifest_slot == active_slot);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Pulse") == 0);
    assert(custom_at(&fixture, 0U)->media.duration_ticks == 200U);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
}

static const wallpaper_repository_media_t k_small_animation_media = {
    .kind = WALLPAPER_MEDIA_ANIMATION,
    .package_version = 1U,
    .frame_count = 2U,
    .duration_ticks = 200U,
};

static void seed_exact_victim_and_selected(
    fixture_t *fixture, uint32_t *exact_id, uint32_t *selected_id)
{
    open_fixture(fixture, WALLPAPER_MANIFEST_MAX_ITEMS);
    *exact_id = commit_animation_with_content(
        fixture, "Exact", 104U,
        k_animation_104_x_digest, &k_small_animation_media);
    const uint32_t victim_id = commit_animation_with_content(
        fixture, "Victim", 200U,
        k_two_digest, &k_small_animation_media);
    *selected_id = commit_animation_with_content(
        fixture, "Selected", 104U,
        k_three_digest, &k_small_animation_media);
    assert(*exact_id == 1U);
    assert(victim_id == 2U);
    assert(*selected_id == 3U);
}

static void test_reservation_protects_selected_and_exact_duplicate(void)
{
    fixture_t fixture;
    uint32_t exact_id = 0U;
    uint32_t selected_id = 0U;
    seed_exact_victim_and_selected(
        &fixture, &exact_id, &selected_id);
    fake_wallpaper_storage_set_geometry(
        &fixture.storage, UINT64_C(65908));

    assert(wallpaper_repository_reserve(
               &fixture.repository, 104U,
               k_animation_104_x_digest, selected_id) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);

    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(custom_at(&fixture, 0U)->item_id == exact_id);
    assert(custom_at(&fixture, 1U)->item_id == selected_id);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000003.bin"));
    assert(fixture.repository.reservation_protected_item_id == selected_id);
    assert(fixture.repository.reservation_duplicate_item_id == exact_id);
    assert(wallpaper_repository_release_reservation(&fixture.repository));
    assert_reservation_cleared(&fixture.repository);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
}

static void test_exact_duplicate_full_is_atomic_and_length_is_part_of_identity(void)
{
    fixture_t full;
    open_fixture(&full, WALLPAPER_MANIFEST_MAX_ITEMS);
    const uint32_t exact_id = commit_animation_with_content(
        &full, "Exact", 104U,
        k_animation_104_x_digest, &k_small_animation_media);
    const uint32_t selected_id = commit_animation_with_content(
        &full, "Selected", 104U,
        k_three_digest, &k_small_animation_media);
    assert(exact_id == 1U && selected_id == 2U);
    fake_wallpaper_storage_set_geometry(
        &full.storage, UINT64_C(65708));
    const uint64_t generation = full.repository.manifest.generation;
    const uint32_t revision =
        wallpaper_repository_catalog_revision(&full.repository);

    assert(wallpaper_repository_reserve(
               &full.repository, 104U,
               k_animation_104_x_digest, selected_id) ==
           WALLPAPER_REPOSITORY_RESERVE_FULL);

    assert(full.repository.manifest.generation == generation);
    assert(wallpaper_repository_catalog_revision(
               &full.repository) == revision);
    assert(wallpaper_repository_custom_count(&full.repository) == 2U);
    assert(fake_wallpaper_storage_blob_exists(
        &full.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &full.storage, "wp_00000002.bin"));
    assert_reservation_cleared(&full.repository);

    fixture_t different_length;
    open_fixture(&different_length, WALLPAPER_MANIFEST_MAX_ITEMS);
    assert(commit_animation_with_content(
               &different_length, "Exact", 104U,
               k_animation_104_x_digest,
               &k_small_animation_media) == 1U);
    fake_wallpaper_storage_set_geometry(
        &different_length.storage, UINT64_C(65744));
    assert(wallpaper_repository_reserve(
               &different_length.repository, 105U,
               k_animation_104_x_digest, 0U) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(wallpaper_repository_custom_count(
               &different_length.repository) == 0U);
    assert(!fake_wallpaper_storage_blob_exists(
        &different_length.storage, "wp_00000001.bin"));
    assert(different_length.repository.reservation_duplicate_item_id == 0U);
    assert(wallpaper_repository_release_reservation(
        &different_length.repository));
    assert_reservation_cleared(&different_length.repository);
}

static void test_constrained_duplicate_abort_and_retry_preserve_old_id(void)
{
    fixture_t aborted;
    uint32_t exact_id = 0U;
    uint32_t selected_id = 0U;
    seed_exact_victim_and_selected(
        &aborted, &exact_id, &selected_id);
    fake_wallpaper_storage_set_geometry(
        &aborted.storage, UINT64_C(65908));
    assert(wallpaper_repository_reserve(
               &aborted.repository, 104U,
               k_animation_104_x_digest, selected_id) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(wallpaper_repository_release_reservation(&aborted.repository));
    assert_reservation_cleared(&aborted.repository);
    assert(wallpaper_repository_custom_count(&aborted.repository) == 2U);
    assert(custom_at(&aborted, 0U)->item_id == exact_id);
    assert(fake_wallpaper_storage_blob_exists(
        &aborted.storage, "wp_00000001.bin"));

    fixture_t retried;
    seed_exact_victim_and_selected(
        &retried, &exact_id, &selected_id);
    fake_wallpaper_storage_set_geometry(
        &retried.storage, UINT64_C(65908));
    assert(wallpaper_repository_reserve(
               &retried.repository, 104U,
               k_animation_104_x_digest, selected_id) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &retried.storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        (const uint8_t *)"x", 1U, 104U));
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&retried.storage);
    assert(eebadge_blob_sync(
        &blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    uint32_t committed_id = 0U;
    assert(wallpaper_repository_commit_verified_media_staging(
        &retried.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Exact retried", 104U, k_animation_104_x_digest,
        &k_small_animation_media, &committed_id));
    assert(committed_id == exact_id);
    assert(wallpaper_repository_custom_count(&retried.repository) == 2U);
    assert(custom_at(&retried, 0U)->item_id == exact_id);
    assert(strcmp(custom_at(&retried, 0U)->title, "Exact retried") == 0);
    assert(fake_wallpaper_storage_blob_exists(
        &retried.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &retried.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
    assert_reservation_cleared(&retried.repository);
}

static void test_duplicate_commit_failures_preserve_retained_content(void)
{
    fixture_t publish_failure;
    open_fixture(&publish_failure, 3U);
    uint32_t item_id = 0U;
    assert(add(
        &publish_failure, "Original", "one", k_one_digest, &item_id));
    assert(wallpaper_repository_reserve(
               &publish_failure.repository, CANONICAL_BLOB_BYTES,
               k_one_canonical_digest, 0U) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &publish_failure.storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        (const uint8_t *)"one", 3U, CANONICAL_BLOB_BYTES));
    const eebadge_blob_store_t publish_blobs =
        fake_wallpaper_blob_store(&publish_failure.storage);
    assert(eebadge_blob_sync(
        &publish_blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    fake_wallpaper_storage_fail_once(
        &publish_failure.storage, FAKE_WALLPAPER_FAIL_MANIFEST_WRITE);
    assert(!wallpaper_repository_commit_verified_staging(
        &publish_failure.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Renamed", CANONICAL_BLOB_BYTES,
        k_one_canonical_digest, &item_id));
    assert(wallpaper_repository_custom_count(
               &publish_failure.repository) == 1U);
    assert(strcmp(custom_at(&publish_failure, 0U)->title, "Original") == 0);
    assert(fake_wallpaper_storage_blob_exists(
        &publish_failure.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &publish_failure.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
    assert(publish_failure.repository.reservation_active);
    assert(wallpaper_repository_commit_verified_staging(
        &publish_failure.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Renamed", CANONICAL_BLOB_BYTES,
        k_one_canonical_digest, &item_id));
    assert(item_id == 1U);
    assert(strcmp(custom_at(&publish_failure, 0U)->title, "Renamed") == 0);
    assert(!publish_failure.repository.reservation_active);

    fixture_t remove_failure;
    open_fixture(&remove_failure, 3U);
    assert(add(
        &remove_failure, "Original", "one", k_one_digest, &item_id));
    assert(wallpaper_repository_reserve(
               &remove_failure.repository, CANONICAL_BLOB_BYTES,
               k_one_canonical_digest, 0U) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &remove_failure.storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        (const uint8_t *)"one", 3U, CANONICAL_BLOB_BYTES));
    const eebadge_blob_store_t remove_blobs =
        fake_wallpaper_blob_store(&remove_failure.storage);
    assert(eebadge_blob_sync(
        &remove_blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    const uint64_t generation_before =
        remove_failure.repository.manifest.generation;
    const uint32_t revision_before =
        wallpaper_repository_catalog_revision(&remove_failure.repository);
    const uint8_t slot_before =
        remove_failure.repository.active_manifest_slot;
    fake_wallpaper_storage_fail_once(
        &remove_failure.storage, FAKE_WALLPAPER_FAIL_EVICTED_DELETE);
    item_id = UINT32_C(0xa5a5a5a5);
    assert(!wallpaper_repository_commit_verified_staging(
        &remove_failure.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Renamed", CANONICAL_BLOB_BYTES,
        k_one_canonical_digest, &item_id));
    assert(item_id == UINT32_C(0xa5a5a5a5));
    assert(wallpaper_repository_custom_count(
               &remove_failure.repository) == 1U);
    assert(strcmp(custom_at(&remove_failure, 0U)->title, "Renamed") == 0);
    assert(remove_failure.repository.manifest.generation ==
           generation_before + 1U);
    assert(wallpaper_repository_catalog_revision(
               &remove_failure.repository) == revision_before + 1U);
    assert(remove_failure.repository.active_manifest_slot != slot_before);
    assert(fake_wallpaper_storage_blob_exists(
        &remove_failure.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &remove_failure.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
    assert(remove_failure.repository.reservation_active);
    const uint64_t generation = remove_failure.repository.manifest.generation;
    const uint32_t revision =
        wallpaper_repository_catalog_revision(&remove_failure.repository);
    const uint8_t slot = remove_failure.repository.active_manifest_slot;
    item_id = UINT32_C(0x5a5a5a5a);
    assert(wallpaper_repository_commit_verified_staging(
        &remove_failure.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Renamed", CANONICAL_BLOB_BYTES,
        k_one_canonical_digest, &item_id));
    assert(item_id == 1U);
    assert(remove_failure.repository.manifest.generation == generation);
    assert(wallpaper_repository_catalog_revision(
               &remove_failure.repository) == revision);
    assert(remove_failure.repository.active_manifest_slot == slot);
    assert(!fake_wallpaper_storage_blob_exists(
        &remove_failure.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
    assert(!remove_failure.repository.reservation_active);
}

static void test_new_content_publish_failures_restore_exact_staging(void)
{
    static const fake_wallpaper_failure_t failures[] = {
        FAKE_WALLPAPER_FAIL_MANIFEST_WRITE,
        FAKE_WALLPAPER_FAIL_MANIFEST_READBACK,
        FAKE_WALLPAPER_FAIL_PUBLISH,
    };
    for (size_t failure = 0U;
         failure < sizeof(failures) / sizeof(failures[0]); ++failure) {
        fixture_t fixture;
        open_fixture(&fixture, 3U);
        const uint32_t old_id = commit_animation_with_content(
            &fixture, "Old", 104U, k_animation_104_x_digest,
            &k_small_animation_media);
        assert(old_id == 1U);
        const wallpaper_manifest_t manifest_before =
            fixture.repository.manifest;
        assert(wallpaper_repository_reserve(
                   &fixture.repository, CANONICAL_BLOB_BYTES,
                   k_canonical_zero_digest, old_id) ==
               WALLPAPER_REPOSITORY_RESERVE_OK);
        static const uint8_t zero_prefix[] = {0U};
        assert(fake_wallpaper_storage_stage_zero_padded_blob(
            &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY,
            zero_prefix, sizeof(zero_prefix), CANONICAL_BLOB_BYTES));
        const eebadge_blob_store_t blobs =
            fake_wallpaper_blob_store(&fixture.storage);
        assert(eebadge_blob_sync(
            &blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
        fake_wallpaper_storage_fail_once(
            &fixture.storage, failures[failure]);
        uint32_t item_id = 0U;

        assert(wallpaper_repository_commit_verified_staging_result(
                   &fixture.repository,
                   WALLPAPER_REPOSITORY_STAGING_KEY, "New",
                   CANONICAL_BLOB_BYTES, k_canonical_zero_digest,
                   &item_id) ==
               WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED);

        assert(item_id == 0U);
        assert(memcmp(
                   &fixture.repository.manifest, &manifest_before,
                   sizeof(manifest_before)) == 0);
        assert(wallpaper_repository_custom_count(
                   &fixture.repository) == 1U);
        assert(custom_at(&fixture, 0U)->item_id == old_id);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000001.bin"));
        assert(!fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000002.bin"));
        assert_exact_durable_staging(
            &fixture, zero_prefix, sizeof(zero_prefix),
            CANONICAL_BLOB_BYTES);
        assert(fixture.repository.reservation_active);
        assert(wallpaper_repository_release_reservation(
            &fixture.repository));
        assert_reservation_cleared(&fixture.repository);
    }
}

static void test_selected_only_full_slot_rejects_new_content_at_reserve(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 1U);
    const uint32_t selected_id = commit_animation_with_content(
        &fixture, "Selected", 104U, k_animation_104_x_digest,
        &k_small_animation_media);
    assert(selected_id == 1U);
    fake_wallpaper_storage_set_geometry(
        &fixture.storage, UINT64_C(7) * 1024U * 1024U);
    const wallpaper_manifest_t manifest_before =
        fixture.repository.manifest;

    assert(wallpaper_repository_reserve(
               &fixture.repository, CANONICAL_BLOB_BYTES,
               k_canonical_zero_digest, selected_id) ==
           WALLPAPER_REPOSITORY_RESERVE_FULL);

    assert(memcmp(
               &fixture.repository.manifest, &manifest_before,
               sizeof(manifest_before)) == 0);
    assert(wallpaper_repository_custom_count(
               &fixture.repository) == 1U);
    assert(custom_at(&fixture, 0U)->item_id == selected_id);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
    assert_reservation_cleared(&fixture.repository);

    assert(wallpaper_repository_reserve(
               &fixture.repository, 104U,
               k_animation_104_x_digest, selected_id) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(wallpaper_repository_release_reservation(
        &fixture.repository));
    assert(wallpaper_repository_reserve(
               &fixture.repository, 105U,
               k_animation_104_x_digest, selected_id) ==
           WALLPAPER_REPOSITORY_RESERVE_FULL);
    assert_reservation_cleared(&fixture.repository);
}

static void test_new_content_pre_adopt_defense_and_rollback_outcome(void)
{
    static const uint8_t zero_prefix[] = {0U};
    fixture_t no_victim;
    open_fixture(&no_victim, 1U);
    const uint32_t selected_id = commit_animation_with_content(
        &no_victim, "Selected", 104U, k_animation_104_x_digest,
        &k_small_animation_media);
    assert(selected_id == 1U);
    no_victim.repository.reservation_active = true;
    no_victim.repository.reservation_expected_bytes =
        CANONICAL_BLOB_BYTES;
    no_victim.repository.reservation_protected_item_id = selected_id;
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &no_victim.storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        zero_prefix, sizeof(zero_prefix), CANONICAL_BLOB_BYTES));
    eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&no_victim.storage);
    assert(eebadge_blob_sync(
        &blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    uint32_t item_id = 0U;
    assert(wallpaper_repository_commit_verified_staging_result(
               &no_victim.repository,
               WALLPAPER_REPOSITORY_STAGING_KEY, "New",
               CANONICAL_BLOB_BYTES, k_canonical_zero_digest,
               &item_id) ==
           WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED);
    assert(item_id == 0U);
    assert_exact_durable_staging(
        &no_victim, zero_prefix, sizeof(zero_prefix),
        CANONICAL_BLOB_BYTES);
    assert(!fake_wallpaper_storage_blob_exists(
        &no_victim.storage, "wp_00000002.bin"));

    fixture_t rollback_failure;
    open_fixture(&rollback_failure, 3U);
    const uint32_t old_id = commit_animation_with_content(
        &rollback_failure, "Old", 104U,
        k_animation_104_x_digest, &k_small_animation_media);
    assert(old_id == 1U);
    const wallpaper_manifest_t manifest_before =
        rollback_failure.repository.manifest;
    assert(wallpaper_repository_reserve(
               &rollback_failure.repository,
               CANONICAL_BLOB_BYTES, k_canonical_zero_digest,
               old_id) == WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &rollback_failure.storage,
        WALLPAPER_REPOSITORY_STAGING_KEY, zero_prefix,
        sizeof(zero_prefix), CANONICAL_BLOB_BYTES));
    blobs = fake_wallpaper_blob_store(&rollback_failure.storage);
    assert(eebadge_blob_sync(
        &blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    static const fake_wallpaper_failure_t failures[] = {
        FAKE_WALLPAPER_FAIL_PUBLISH,
        FAKE_WALLPAPER_FAIL_IMMUTABLE_RENAME,
    };
    fake_wallpaper_storage_fail_sequence(
        &rollback_failure.storage, failures,
        sizeof(failures) / sizeof(failures[0]));
    item_id = 0U;

    assert(wallpaper_repository_commit_verified_staging_result(
               &rollback_failure.repository,
               WALLPAPER_REPOSITORY_STAGING_KEY, "New",
               CANONICAL_BLOB_BYTES, k_canonical_zero_digest,
               &item_id) ==
           WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_UNCONFIRMED);

    assert(item_id == 0U);
    assert(memcmp(
               &rollback_failure.repository.manifest,
               &manifest_before, sizeof(manifest_before)) == 0);
    assert(wallpaper_repository_custom_count(
               &rollback_failure.repository) == 1U);
    assert(fake_wallpaper_storage_blob_exists(
        &rollback_failure.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &rollback_failure.storage,
        WALLPAPER_REPOSITORY_STAGING_KEY));
    const fake_wallpaper_blob_t *orphan = fixture_blob(
        &rollback_failure, "wp_00000002.bin");
    assert(orphan != NULL);
    assert(orphan->durable);
    assert(orphan->zero_padded);
    assert(orphan->length == CANONICAL_BLOB_BYTES);
    assert(orphan->stored_length == sizeof(zero_prefix));
    assert(memcmp(
               orphan->bytes, zero_prefix,
               sizeof(zero_prefix)) == 0);
    assert(wallpaper_repository_release_reservation(
        &rollback_failure.repository));
    reboot_fixture(&rollback_failure, 3U);
    assert(wallpaper_repository_custom_count(
               &rollback_failure.repository) == 1U);
    assert(!fake_wallpaper_storage_blob_exists(
        &rollback_failure.storage, "wp_00000002.bin"));
}

static void test_reservation_uses_actual_victim_sizes_before_eviction(void)
{
    static const size_t short_lengths[] = {0U, 50U};
    for (size_t scenario = 0U;
         scenario < sizeof(short_lengths) / sizeof(short_lengths[0]);
         ++scenario) {
        fixture_t fixture;
        open_fixture(&fixture, 3U);
        const uint32_t oldest = commit_animation_with_content(
            &fixture, "Oldest", 200U, k_one_digest,
            &k_small_animation_media);
        const uint32_t later = commit_animation_with_content(
            &fixture, "Later", 200U, k_two_digest,
            &k_small_animation_media);
        const uint32_t selected = commit_animation_with_content(
            &fixture, "Selected", 104U, k_three_digest,
            &k_small_animation_media);
        assert(oldest == 1U && later == 2U && selected == 3U);
        if (short_lengths[scenario] == 0U) {
            assert(fake_wallpaper_storage_remove_blob(
                &fixture.storage, "wp_00000001.bin"));
        } else {
            assert(fake_wallpaper_storage_resize_blob(
                &fixture.storage, "wp_00000001.bin",
                short_lengths[scenario]));
        }
        const uint64_t actual_used =
            (uint64_t)short_lengths[scenario] + 200U + 104U;
        const uint64_t required =
            104U + WALLPAPER_REPOSITORY_RESERVE_BYTES;
        fake_wallpaper_storage_set_geometry(
            &fixture.storage, actual_used + required - 300U);
        const wallpaper_manifest_t manifest_before =
            fixture.repository.manifest;

        assert(wallpaper_repository_reserve(
                   &fixture.repository, 104U, k_four_digest,
                   selected) == WALLPAPER_REPOSITORY_RESERVE_FULL);

        assert(memcmp(
                   &fixture.repository.manifest, &manifest_before,
                   sizeof(manifest_before)) == 0);
        assert(wallpaper_repository_custom_count(
                   &fixture.repository) == 3U);
        assert(custom_at(&fixture, 0U)->item_id == oldest);
        assert(custom_at(&fixture, 1U)->item_id == later);
        assert(custom_at(&fixture, 2U)->item_id == selected);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000002.bin"));
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000003.bin"));
        assert_reservation_cleared(&fixture.repository);
    }
}

static void test_duplicate_reverify_restores_runtime_availability(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    const uint32_t item_id = commit_animation_with_content(
        &fixture, "Pulse", 104U, k_animation_104_x_digest,
        &k_small_animation_media);
    assert(item_id == 1U);
    fake_wallpaper_storage_reboot(&fixture.storage);
    fake_wallpaper_storage_fail_once(
        &fixture.storage, FAKE_WALLPAPER_FAIL_DIGEST_READ);
    assert(try_open_fixture(&fixture, 3U));
    assert(!custom_at(&fixture, 0U)->available);
    const uint32_t revision_before =
        wallpaper_repository_catalog_revision(&fixture.repository);
    const uint64_t generation_before =
        fixture.repository.manifest.generation;
    assert(wallpaper_repository_reserve(
               &fixture.repository, 104U,
               k_animation_104_x_digest, item_id) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        (const uint8_t *)"x", 1U, 104U));
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&fixture.storage);
    assert(eebadge_blob_sync(
        &blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    uint32_t committed_id = 0U;

    assert(wallpaper_repository_commit_verified_media_staging(
        &fixture.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Pulse", 104U, k_animation_104_x_digest,
        &k_small_animation_media, &committed_id));

    assert(committed_id == item_id);
    assert(custom_at(&fixture, 0U)->available);
    assert(fixture.repository.manifest.generation == generation_before);
    assert(wallpaper_repository_catalog_revision(
               &fixture.repository) == revision_before + 1U);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
    assert_reservation_cleared(&fixture.repository);
}

static void test_nonduplicate_exhaustion_rejects_before_eviction(void)
{
    for (unsigned exhaustion = 0U; exhaustion < 2U; ++exhaustion) {
        fixture_t fixture;
        open_fixture(&fixture, 2U);
        const uint32_t old_id = commit_animation_with_content(
            &fixture, "Old", 200U, k_one_digest,
            &k_small_animation_media);
        assert(old_id == 1U);
        if (exhaustion == 0U) {
            fixture.repository.item_id_exhausted = true;
            fixture.repository.manifest.next_item_id = UINT32_MAX;
        } else {
            fixture.repository.manifest.generation = UINT64_MAX;
        }
        const wallpaper_manifest_t manifest_before =
            fixture.repository.manifest;
        const uint64_t required =
            104U + WALLPAPER_REPOSITORY_RESERVE_BYTES;
        fake_wallpaper_storage_set_geometry(
            &fixture.storage, 200U + required - 100U);

        assert(wallpaper_repository_reserve(
                   &fixture.repository, 104U, k_two_digest,
                   0U) == WALLPAPER_REPOSITORY_RESERVE_FULL);

        assert(memcmp(
                   &fixture.repository.manifest, &manifest_before,
                   sizeof(manifest_before)) == 0);
        assert(wallpaper_repository_custom_count(
                   &fixture.repository) == 1U);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000001.bin"));
        assert_reservation_cleared(&fixture.repository);

        fake_wallpaper_storage_set_geometry(
            &fixture.storage, UINT64_C(7) * 1024U * 1024U);
        assert(wallpaper_repository_reserve(
                   &fixture.repository, 200U, k_one_digest,
                   old_id) == WALLPAPER_REPOSITORY_RESERVE_OK);
        assert(wallpaper_repository_release_reservation(
            &fixture.repository));
    }
}

static void test_minimal_fifo_reservation_skips_protected_item(void)
{
    fixture_t fixture;
    open_fixture(&fixture, WALLPAPER_MANIFEST_MAX_ITEMS);
    const uint32_t oldest =
        commit_large_animation(&fixture, "Oldest", 2U * 1024U * 1024U);
    const uint32_t second =
        commit_large_animation(&fixture, "Second", 1024U * 1024U);
    const uint32_t third =
        commit_large_animation(&fixture, "Third", 1024U * 1024U);
    assert(oldest == 1U && second == 2U && third == 3U);
    fake_wallpaper_storage_set_geometry(
        &fixture.storage, UINT64_C(7) * 1024U * 1024U);

    assert(wallpaper_repository_reserve(
        &fixture.repository, 4U * 1024U * 1024U,
        k_four_digest, 0U) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(custom_at(&fixture, 0U)->item_id == second);
    assert(custom_at(&fixture, 1U)->item_id == third);
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    assert(wallpaper_repository_release_reservation(&fixture.repository));

    fixture_t protected_fixture;
    open_fixture(&protected_fixture, WALLPAPER_MANIFEST_MAX_ITEMS);
    const uint32_t protected_oldest = commit_large_animation(
        &protected_fixture, "Protected", 2U * 1024U * 1024U);
    (void)commit_large_animation(
        &protected_fixture, "Second", 1024U * 1024U);
    (void)commit_large_animation(
        &protected_fixture, "Third", 1024U * 1024U);
    fake_wallpaper_storage_set_geometry(
        &protected_fixture.storage, UINT64_C(7) * 1024U * 1024U);
    assert(wallpaper_repository_reserve(
        &protected_fixture.repository, 4U * 1024U * 1024U,
        k_four_digest, protected_oldest) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(wallpaper_repository_custom_count(
               &protected_fixture.repository) == 1U);
    assert(custom_at(&protected_fixture, 0U)->item_id == protected_oldest);
    assert(fake_wallpaper_storage_blob_exists(
        &protected_fixture.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &protected_fixture.storage, "wp_00000002.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &protected_fixture.storage, "wp_00000003.bin"));
    assert(wallpaper_repository_release_reservation(
        &protected_fixture.repository));
}

static void test_full_manifest_defers_replacement_and_protects_selection(void)
{
    fixture_t fixture;
    open_fixture(&fixture, WALLPAPER_MANIFEST_MAX_ITEMS);
    uint32_t ids[WALLPAPER_MANIFEST_MAX_ITEMS];
    char title[16];
    for (size_t index = 0U; index < WALLPAPER_MANIFEST_MAX_ITEMS; ++index) {
        (void)snprintf(title, sizeof(title), "Item %u", (unsigned)index);
        ids[index] = commit_large_animation(&fixture, title, 104U);
    }
    fake_wallpaper_storage_set_geometry(
        &fixture.storage, UINT64_C(23) * 1024U * 1024U);
    assert(wallpaper_repository_reserve(
        &fixture.repository, 104U, k_four_digest, ids[0]) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(wallpaper_repository_custom_count(&fixture.repository) ==
           WALLPAPER_MANIFEST_MAX_ITEMS);
    (void)commit_large_animation(&fixture, "Replacement", 104U);
    assert(wallpaper_repository_custom_count(&fixture.repository) ==
           WALLPAPER_MANIFEST_MAX_ITEMS);
    assert(custom_at(&fixture, 0U)->item_id == ids[0]);
    assert(custom_at(&fixture, 1U)->item_id == ids[2]);
    assert(!fixture.repository.reservation_active);
}

static void test_reservation_fault_injection_closes_power_loss_loop(void)
{
    static const fake_wallpaper_failure_t pre_durable_failures[] = {
        FAKE_WALLPAPER_FAIL_MANIFEST_WRITE,
        FAKE_WALLPAPER_FAIL_MANIFEST_READBACK,
        FAKE_WALLPAPER_FAIL_PUBLISH,
    };
    for (size_t failure = 0U;
         failure < sizeof(pre_durable_failures) /
                       sizeof(pre_durable_failures[0]);
         ++failure) {
        fixture_t fixture;
        open_fixture(&fixture, WALLPAPER_MANIFEST_MAX_ITEMS);
        (void)commit_large_animation(
            &fixture, "Oldest", 2U * 1024U * 1024U);
        (void)commit_large_animation(
            &fixture, "Second", 1024U * 1024U);
        (void)commit_large_animation(
            &fixture, "Third", 1024U * 1024U);
        fake_wallpaper_storage_set_geometry(
            &fixture.storage, UINT64_C(7) * 1024U * 1024U);
        fake_wallpaper_storage_fail_once(
            &fixture.storage, pre_durable_failures[failure]);
        assert(wallpaper_repository_reserve(
                   &fixture.repository, 4U * 1024U * 1024U,
                   k_four_digest, 0U) ==
               WALLPAPER_REPOSITORY_RESERVE_IO);
        assert(wallpaper_repository_custom_count(&fixture.repository) == 3U);
        assert(!fixture.repository.reservation_active);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000001.bin"));
        reboot_fixture(&fixture, WALLPAPER_MANIFEST_MAX_ITEMS);
        assert(wallpaper_repository_custom_count(&fixture.repository) == 3U);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.storage, "wp_00000001.bin"));
    }

    fixture_t after_publish;
    open_fixture(&after_publish, WALLPAPER_MANIFEST_MAX_ITEMS);
    (void)commit_large_animation(
        &after_publish, "Oldest", 2U * 1024U * 1024U);
    (void)commit_large_animation(
        &after_publish, "Second", 1024U * 1024U);
    (void)commit_large_animation(
        &after_publish, "Third", 1024U * 1024U);
    fake_wallpaper_storage_set_geometry(
        &after_publish.storage, UINT64_C(7) * 1024U * 1024U);
    fake_wallpaper_storage_fail_once(
        &after_publish.storage, FAKE_WALLPAPER_FAIL_EVICTED_DELETE);
    assert(wallpaper_repository_reserve(
               &after_publish.repository, 4U * 1024U * 1024U,
               k_four_digest, 0U) ==
           WALLPAPER_REPOSITORY_RESERVE_IO);
    assert(wallpaper_repository_custom_count(
               &after_publish.repository) == 2U);
    assert(after_publish.repository.cleanup_pending);
    assert(!after_publish.repository.reservation_active);
    assert(fake_wallpaper_storage_blob_exists(
        &after_publish.storage, "wp_00000001.bin"));
    reboot_fixture(&after_publish, WALLPAPER_MANIFEST_MAX_ITEMS);
    assert(wallpaper_repository_custom_count(
               &after_publish.repository) == 2U);
    assert(!fake_wallpaper_storage_blob_exists(
        &after_publish.storage, "wp_00000001.bin"));
}

static void test_reservation_is_exclusive_and_protected_full_is_atomic(void)
{
    fixture_t fixture;
    open_fixture(&fixture, WALLPAPER_MANIFEST_MAX_ITEMS);
    const uint32_t protected_item = commit_large_animation(
        &fixture, "Protected", 2U * 1024U * 1024U);
    fake_wallpaper_storage_set_geometry(
        &fixture.storage, UINT64_C(7) * 1024U * 1024U);
    assert(wallpaper_repository_reserve(
               &fixture.repository, MAX_ANIMATION_BLOB_BYTES,
               k_four_digest, protected_item) ==
           WALLPAPER_REPOSITORY_RESERVE_FULL);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));

    assert(wallpaper_repository_reserve(
               &fixture.repository, 1024U,
               k_four_digest, protected_item) ==
           WALLPAPER_REPOSITORY_RESERVE_OK);
    assert(wallpaper_repository_reserve(
               &fixture.repository, 1024U,
               k_four_digest, protected_item) ==
           WALLPAPER_REPOSITORY_RESERVE_BUSY);
    assert(wallpaper_repository_release_reservation(&fixture.repository));
    assert(!wallpaper_repository_release_reservation(&fixture.repository));
    fixture.repository.reservation_expected_bytes = 7U;
    fixture.repository.reservation_protected_item_id = 8U;
    fixture.repository.reservation_duplicate_item_id = 9U;
    assert(!wallpaper_repository_release_reservation(&fixture.repository));
    assert_reservation_cleared(&fixture.repository);
}

static void test_blob_failures_capture_enospc_at_each_write_phase(void)
{
    fake_wallpaper_storage_t storage;
    fake_wallpaper_storage_init(&storage);
    const eebadge_blob_store_t blobs =
        fake_wallpaper_blob_store(&storage);

    fake_wallpaper_storage_fail_once(
        &storage, FAKE_WALLPAPER_FAIL_OPEN_FULL);
    assert(!eebadge_blob_open_staging(&blobs, "upload.tmp", 1U));
    assert(eebadge_blob_last_error(&blobs) == EEBADGE_STORAGE_ERROR_FULL);

    const uint8_t byte = 0x5aU;
    assert(eebadge_blob_open_staging(&blobs, "upload.tmp", 1U));
    fake_wallpaper_storage_fail_once(
        &storage, FAKE_WALLPAPER_FAIL_APPEND_FULL);
    assert(!eebadge_blob_append(
        &blobs, "upload.tmp", 0U, &byte, sizeof(byte)));
    assert(eebadge_blob_last_error(&blobs) == EEBADGE_STORAGE_ERROR_FULL);
    assert(eebadge_blob_append(
        &blobs, "upload.tmp", 0U, &byte, sizeof(byte)));

    fake_wallpaper_storage_fail_once(
        &storage, FAKE_WALLPAPER_FAIL_SYNC_FULL);
    assert(!eebadge_blob_sync(&blobs, "upload.tmp"));
    assert(eebadge_blob_last_error(&blobs) == EEBADGE_STORAGE_ERROR_FULL);
    assert(eebadge_blob_sync(&blobs, "upload.tmp"));

    fake_wallpaper_storage_fail_once(
        &storage, FAKE_WALLPAPER_FAIL_ADOPT_FULL);
    assert(!eebadge_blob_adopt(
        &blobs, "upload.tmp", "wp_00000001.bin"));
    assert(eebadge_blob_last_error(&blobs) == EEBADGE_STORAGE_ERROR_FULL);

    assert(!eebadge_blob_open_staging(
        &blobs, "too-large.tmp", FAKE_WALLPAPER_BLOB_BYTES + 1U));
    assert(eebadge_blob_last_error(&blobs) == EEBADGE_STORAGE_ERROR_IO);
}

int main(void)
{
    test_manifest_duplicate_merge_keeps_oldest_identity_and_latest_metadata();
    test_boot_atomically_merges_duplicate_content();
    test_boot_duplicate_merge_is_power_loss_safe();
    test_boot_missing_oldest_duplicate_preserves_newer_valid_copy();
    test_boot_corrupt_oldest_duplicate_preserves_both_blobs();
    test_bad_oldest_duplicate_blocks_capacity_normalization();
    test_bad_oldest_duplicate_cannot_make_reservation_delete_good_copy();
    test_verified_static_reupload_is_idempotent();
    test_verified_animation_reupload_is_idempotent_by_length_and_digest();
    test_static_duplicate_commit_rejects_missing_canonical();
    test_animation_duplicate_commit_rejects_corrupt_canonical();
    test_duplicate_commit_failures_preserve_retained_content();
    test_reservation_protects_selected_and_exact_duplicate();
    test_selected_only_full_slot_rejects_new_content_at_reserve();
    test_new_content_pre_adopt_defense_and_rollback_outcome();
    test_new_content_publish_failures_restore_exact_staging();
    test_nonduplicate_exhaustion_rejects_before_eviction();
    test_duplicate_reverify_restores_runtime_availability();
    test_reservation_uses_actual_victim_sizes_before_eviction();
    test_boot_max_generation_duplicates_open_read_only();
    test_exact_duplicate_full_is_atomic_and_length_is_part_of_identity();
    test_constrained_duplicate_abort_and_retry_preserve_old_id();
    test_blob_failures_capture_enospc_at_each_write_phase();
    test_reservation_fault_injection_closes_power_loss_loop();
    test_reservation_is_exclusive_and_protected_full_is_atomic();
    test_runtime_capacity_and_reservation_boundaries();
    test_minimal_fifo_reservation_skips_protected_item();
    test_full_manifest_defers_replacement_and_protects_selection();
    test_storage_rejects_hostile_keys_before_backend_calls();
    test_four_product_builtins_have_stable_ids_and_asset_keys();
    test_visible_catalog_filters_without_changing_durable_counts();
    test_empty_repository_and_immutable_builtins();
    test_total_count_tracks_dynamic_custom_items();
    test_default_and_dynamic_capacity_append_order_and_ids();
    test_fifo_eviction_and_reboot_preserve_monotonic_ids();
    test_missing_blob_is_unavailable_not_dereferenced();
    test_manifest_crc_and_highest_generation_recovery();
    test_atomic_failure_matrix();
    test_staging_and_unreferenced_cleanup();
    test_internal_factory_reset();
    test_builtin_repository_id_is_stable();
    test_builtin_delete_persists_and_factory_reset_restores();
    test_builtin_delete_storage_failures_preserve_memory_and_disk();
    test_builtin_visibility_key_obeys_real_nvs_limit();
    test_custom_delete_publishes_generation_and_cleans_blob();
    test_custom_delete_publish_failures_preserve_item_and_blob();
    test_failed_custom_delete_is_not_committed_by_later_kv_commit();
    test_failed_delete_discards_pending_before_shared_commit();
    test_discard_reopen_failure_closes_all_shared_kv_copies();
    test_failed_builtin_delete_is_not_committed_by_later_kv_commit();
    test_delete_publishes_to_actual_inactive_manifest_slot();
    test_custom_delete_cleanup_failure_is_committed_and_retried();
    test_delete_missing_custom_id_returns_not_found();
    test_bad_digest_never_publishes();
    test_listing_cleanup_reset_epoch_and_directory_binding();
    test_capacity_downshift_normalizes_fifo();
    test_exact_blob_integrity_controls_availability();
    test_canonical_blob_recovery_uses_one_sequential_digest_session();
    test_repository_commit_rejects_invalid_media_tuples();
    test_crc_valid_manifest_rejects_invalid_media_tuples();
    test_crc_valid_v1_manifest_rejects_short_static_blob();
    test_three_max_animation_cold_open_is_header_bounded();
    test_manifest_serialization_rejects_malformed_and_ties_are_slot_zero();
    test_exhaustion_rejected_before_blob_io();
    test_listing_is_bounded();
    test_unsynced_staging_is_not_durable();
    test_recovery_cleanup_errors_fail_open_and_preserve_manifest();
    test_malformed_namespace_leaf_fails_closed();
    test_false_immutable_publish_is_cleaned_on_recovery();
    test_reset_requires_complete_cleanup_and_confirming_relist();
    test_committed_snapshot_survives_cleanup_errors();
    test_title_is_bounded_before_blob_io();
    test_verified_upload_is_adopted_without_copy_or_readback();
    test_verified_upload_with_optional_empty_name_uses_default_title();
    test_zero_digest_is_canonical_metadata();
    test_repository_probe_error_fails_closed();
    test_manifest_startup_matrix();
    test_v1_manifest_migrates_to_v2_after_media_commit();
    test_mixed_media_fifo_and_v1_recovery_preserve_static_blob();
    test_v1_open_normalization_is_manifest_read_only();
    test_v1_high_watermark_survives_read_only_reboot();
    puts("WALLPAPER_REPOSITORY_TESTS_OK cases=81 interruptions=29 recovery=partial-complete probe_error=closed");
    return 0;
}
