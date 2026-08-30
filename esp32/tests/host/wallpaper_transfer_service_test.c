#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eebadge/storage.h"
#include "fake_wallpaper_storage.h"
#include "wallpaper_repository.h"
#include "wallpaper_transfer_service.h"
#include "../../components/wallpaper_animation/include/eebadge/wallpaper_animation.h"
#include "../../components/app/providers/storage/wallpaper/wallpaper_manifest.h"

#define WALLPAPER_IO_WORKER_HOST_TEST 1
#include "../../components/app/services/wallpaper/wallpaper_io_worker.c"
#undef WALLPAPER_IO_WORKER_HOST_TEST

_Static_assert(
    WALLPAPER_TRANSFER_REPLAY_BUFFER_BYTES <= 256U,
    "BLE replay comparison must retain bounded worker stack use");

#define TEST_TRANSFER_ID UINT32_C(0x10203040)
#define SECOND_TRANSFER_ID UINT32_C(0x50607080)
#define TEST_ITEM_ID UINT32_C(0x11223344)
#define TEST_ANIMATION_FRAME_COUNT 2U
#define TEST_ANIMATION_TOTAL_LENGTH \
    (UINT32_C(64) + TEST_ANIMATION_FRAME_COUNT * UINT32_C(16) + \
     TEST_ANIMATION_FRAME_COUNT * WALLPAPER_CANONICAL_TOTAL_LENGTH)

static const uint8_t k_zero_digest[WALLPAPER_SHA256_BYTES] = {
    0x6c, 0xc9, 0x11, 0xec, 0x30, 0xcb, 0x65, 0xf8,
    0xbd, 0x34, 0x4e, 0x37, 0x32, 0x04, 0x39, 0xee,
    0xd8, 0xe6, 0x2f, 0xcb, 0x79, 0xc6, 0x01, 0x0e,
    0xc1, 0x25, 0xdd, 0x4e, 0xe9, 0x59, 0xee, 0x2a,
};
static const uint8_t k_eight_zero_digest[WALLPAPER_SHA256_BYTES] = {
    0xaf, 0x55, 0x70, 0xf5, 0xa1, 0x81, 0x0b, 0x7a,
    0xf7, 0x8c, 0xaf, 0x4b, 0xc7, 0x0a, 0x66, 0x0f,
    0x0d, 0xf5, 0x1e, 0x42, 0xba, 0xf9, 0x1d, 0x4d,
    0xe5, 0xb2, 0x32, 0x8d, 0xe0, 0xe8, 0x3d, 0xfc,
};
static const uint8_t k_animation_zero_digest[WALLPAPER_SHA256_BYTES] = {
    0x70, 0xce, 0x2e, 0x50, 0x04, 0x31, 0x1f, 0xc2,
    0x12, 0xcf, 0x8d, 0xc0, 0x1c, 0x8a, 0xc1, 0x26,
    0xb0, 0x9b, 0xec, 0x43, 0xe9, 0x74, 0x2b, 0x7a,
    0x95, 0xa9, 0xde, 0xdb, 0xc0, 0x6a, 0x35, 0x5b,
};
static const uint8_t k_animation_104_x_digest[WALLPAPER_SHA256_BYTES] = {
    0x15, 0xf7, 0x3d, 0x6b, 0x45, 0x06, 0x7a, 0xa0,
    0x86, 0x6d, 0x3f, 0x35, 0x29, 0x8d, 0x49, 0x2a,
    0x7a, 0xd7, 0xf2, 0x33, 0x1a, 0x53, 0xe6, 0x82,
    0x9e, 0x3e, 0x4d, 0xef, 0x11, 0x36, 0xff, 0x02,
};
static const uint8_t k_animation_canonical_x_digest[WALLPAPER_SHA256_BYTES] = {
    0x0f, 0x08, 0x78, 0x10, 0x32, 0xc3, 0x07, 0xee,
    0xa4, 0x26, 0xe5, 0xf9, 0x98, 0x64, 0x22, 0x6d,
    0x27, 0x43, 0x4d, 0xdc, 0x47, 0x56, 0x8f, 0x6b,
    0x48, 0x78, 0x52, 0xf3, 0x9b, 0x5d, 0xd9, 0x81,
};
static const uint8_t k_zero_prefix[] = {0U};
static const uint8_t k_x_prefix[] = {'x'};

static const uint8_t k_owner_a[] = {0x10, 0x20, 0x30, 0x40};
static const uint8_t k_owner_b[] = {0x50, 0x60, 0x70, 0x80};
static const uint8_t k_collision_a[] = {
    93U, 247U, 134U, 162U, 11U, 68U, 192U, 241U,
};
static const uint8_t k_collision_b[] = {
    9U, 175U, 34U, 252U, 232U, 166U, 184U, 145U,
};

typedef enum {
    FAKE_FAIL_NONE,
    FAKE_FAIL_BEGIN,
    FAKE_FAIL_APPEND,
    FAKE_FAIL_SYNC,
    FAKE_FAIL_READ,
    FAKE_FAIL_READ_SHORT,
    FAKE_FAIL_READ_OVERRUN,
    FAKE_FAIL_COMMIT,
    FAKE_FAIL_ABORT,
} fake_fail_phase_t;

typedef struct {
    uint8_t staging[TEST_ANIMATION_TOTAL_LENGTH];
    uint32_t length;
    uint32_t capacity;
    bool live;
    fake_fail_phase_t fail_phase;
    bool fail_abort;
    wallpaper_transfer_storage_error_t failure;
    uint32_t item_id;
    unsigned begin_calls;
    unsigned append_calls;
    unsigned sync_calls;
    unsigned read_calls;
    unsigned cooperate_calls;
    unsigned commit_calls;
    unsigned abort_calls;
    unsigned last_error_calls;
    unsigned validate_calls;
    wallpaper_media_validation_result_t validation_result;
    size_t maximum_read;
    char sequence[4096];
    size_t sequence_length;
    uint8_t begun_sha256[WALLPAPER_SHA256_BYTES];
    wallpaper_commit_metadata_t committed_metadata;
    uint16_t repository_count_truth;
    uint16_t repository_count_after_commit;
    bool publish_metadata_then_fail;
    bool published_metadata_visible;
    uint32_t catalog_revision;
    wallpaper_io_catalog_invalidation_t catalog_invalidation;
} fake_storage_t;

typedef struct {
    wallpaper_transfer_service_t service;
    fake_storage_t storage;
} fixture_t;

static void record_call(fake_storage_t *storage, char call)
{
    assert(storage->sequence_length < sizeof(storage->sequence));
    storage->sequence[storage->sequence_length++] = call;
}

static bool fake_begin(
    void *ctx, uint32_t transfer_id, uint32_t total_length,
    const uint8_t sha256[WALLPAPER_SHA256_BYTES])
{
    fake_storage_t *storage = ctx;
    record_call(storage, 'B');
    ++storage->begin_calls;
    assert(transfer_id != 0U);
    assert(total_length <= sizeof(storage->staging));
    assert(sha256 != NULL);
    memcpy(storage->begun_sha256, sha256, sizeof(storage->begun_sha256));
    if (storage->fail_phase == FAKE_FAIL_BEGIN) {
        return false;
    }
    storage->live = true;
    storage->length = 0U;
    storage->capacity = total_length;
    return true;
}

static bool fake_append(
    void *ctx, uint32_t offset, const uint8_t *bytes, uint16_t length)
{
    fake_storage_t *storage = ctx;
    record_call(storage, 'A');
    ++storage->append_calls;
    assert(storage->live);
    assert(bytes != NULL);
    assert(length != 0U);
    if (storage->fail_phase == FAKE_FAIL_APPEND) {
        return false;
    }
    assert(offset == storage->length);
    assert((uint32_t)length <= storage->capacity - storage->length);
    memcpy(&storage->staging[offset], bytes, length);
    storage->length += length;
    return true;
}

static bool fake_sync(void *ctx)
{
    fake_storage_t *storage = ctx;
    record_call(storage, 'S');
    ++storage->sync_calls;
    assert(storage->live);
    return storage->fail_phase != FAKE_FAIL_SYNC;
}

static size_t fake_read(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    fake_storage_t *storage = ctx;
    record_call(storage, 'R');
    ++storage->read_calls;
    assert(storage->live);
    assert(bytes != NULL);
    assert(length != 0U);
    if (length > storage->maximum_read) {
        storage->maximum_read = length;
    }
    if (storage->fail_phase == FAKE_FAIL_READ) {
        return 0U;
    }
    assert(offset <= storage->length);
    assert(length <= (size_t)(storage->length - offset));
    if (storage->fail_phase == FAKE_FAIL_READ_SHORT) {
        const size_t short_length = length - 1U;
        memcpy(bytes, &storage->staging[offset], short_length);
        return short_length;
    }
    if (storage->fail_phase == FAKE_FAIL_READ_OVERRUN) {
        return length + 1U;
    }
    memcpy(bytes, &storage->staging[offset], length);
    return length;
}

static void fake_cooperate(void *ctx)
{
    fake_storage_t *storage = ctx;
    ++storage->cooperate_calls;
}

static uint32_t fake_catalog_revision(void *ctx)
{
    return ((fake_storage_t *)ctx)->catalog_revision;
}

static bool fake_partial_commit_static(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    uint32_t *item_id)
{
    (void)ctx;
    (void)metadata;
    (void)item_id;
    assert(false && "partial metadata test must use animation media");
    return false;
}

static bool fake_partial_commit_media(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    const wallpaper_repository_media_t *media, uint32_t *item_id)
{
    fake_storage_t *storage = ctx;
    assert(metadata != NULL);
    assert(media != NULL);
    assert(item_id != NULL);
    assert(*item_id == 0U);
    storage->committed_metadata = *metadata;
    storage->published_metadata_visible = true;
    ++storage->catalog_revision;
    return false;
}

static wallpaper_transfer_storage_commit_result_t fake_commit(
    void *ctx, const wallpaper_commit_metadata_t *metadata, uint32_t *item_id)
{
    fake_storage_t *storage = ctx;
    record_call(storage, 'C');
    ++storage->commit_calls;
    assert(storage->live);
    assert(metadata != NULL);
    assert(item_id != NULL);
    if (storage->publish_metadata_then_fail) {
        const bool committed =
            wallpaper_io_commit_verified_media_observing_revision(
            metadata, storage, fake_partial_commit_static,
            fake_partial_commit_media, fake_catalog_revision,
            &storage->catalog_invalidation, item_id);
        return committed
                   ? WALLPAPER_TRANSFER_STORAGE_COMMIT_SUCCEEDED
                   : WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_PRESERVE_STAGING;
    }
    if (storage->fail_phase == FAKE_FAIL_COMMIT) {
        return WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_PRESERVE_STAGING;
    }
    storage->committed_metadata = *metadata;
    storage->live = false;
    storage->repository_count_truth =
        storage->repository_count_after_commit;
    *item_id = storage->item_id;
    return WALLPAPER_TRANSFER_STORAGE_COMMIT_SUCCEEDED;
}

static bool fake_abort(void *ctx)
{
    fake_storage_t *storage = ctx;
    record_call(storage, 'X');
    ++storage->abort_calls;
    if (storage->fail_phase == FAKE_FAIL_ABORT ||
        storage->fail_abort) {
        return false;
    }
    storage->live = false;
    storage->length = 0U;
    return true;
}

static wallpaper_transfer_storage_error_t fake_last_error(void *ctx)
{
    fake_storage_t *storage = ctx;
    ++storage->last_error_calls;
    return storage->failure;
}

static uint16_t fake_repository_count(void *ctx)
{
    return ((fake_storage_t *)ctx)->repository_count_truth;
}

static wallpaper_media_validation_result_t fake_validate_media(
    void *ctx, const wallpaper_commit_metadata_t *metadata)
{
    fake_storage_t *storage = ctx;
    ++storage->validate_calls;
    assert(metadata != NULL);
    assert(metadata->media_kind == WALLPAPER_PROTOCOL_MEDIA_ANIMATION);
    assert(metadata->total_length == TEST_ANIMATION_TOTAL_LENGTH);
    assert(metadata->frame_count == 2U);
    assert(metadata->package_version == WALLPAPER_ANIMATION_PACKAGE_VERSION);
    assert(metadata->total_duration_ticks == 200U);
    assert(storage->sync_calls != 0U);
    assert(storage->read_calls != 0U);
    assert(storage->commit_calls == 0U);
    return storage->validation_result;
}

static wallpaper_transfer_storage_port_t storage_port(fake_storage_t *storage)
{
    const wallpaper_transfer_storage_port_t port = {
        .begin = fake_begin,
        .append = fake_append,
        .sync = fake_sync,
        .read = fake_read,
        .cooperate = fake_cooperate,
        .commit = fake_commit,
        .abort = fake_abort,
        .last_error = fake_last_error,
        .repository_count = fake_repository_count,
        .ctx = storage,
    };
    return port;
}

static wallpaper_transfer_peer_t peer(
    const uint8_t *identity, size_t length, bool authenticated)
{
    wallpaper_transfer_peer_t value = {
        .authenticated = authenticated,
        .identity_length = (uint8_t)length,
    };
    assert(length <= sizeof(value.identity));
    if (length != 0U) {
        memcpy(value.identity, identity, length);
    }
    return value;
}

static wallpaper_transfer_peer_t owner_a(void)
{
    return peer(k_owner_a, sizeof(k_owner_a), true);
}

static wallpaper_transfer_peer_t owner_b(void)
{
    return peer(k_owner_b, sizeof(k_owner_b), true);
}

static wallpaper_begin_frame_t valid_begin(void)
{
    static const uint8_t name[] = "Owner wallpaper";
    const wallpaper_begin_frame_t frame = {
        .width = WALLPAPER_CANONICAL_WIDTH,
        .height = WALLPAPER_CANONICAL_HEIGHT,
        .stride = WALLPAPER_CANONICAL_STRIDE,
        .pixel_format = WALLPAPER_PIXEL_FORMAT_RGB565_LE,
        .total_length = WALLPAPER_CANONICAL_TOTAL_LENGTH,
        .sha256 = k_zero_digest,
        .name = {.bytes = name, .length = sizeof(name) - 1U},
    };
    return frame;
}

static wallpaper_begin_frame_t valid_animation_begin(void)
{
    static const uint8_t name[] = "Animation";
    const wallpaper_begin_frame_t frame = {
        .width = WALLPAPER_CANONICAL_WIDTH,
        .height = WALLPAPER_CANONICAL_HEIGHT,
        .pixel_format = WALLPAPER_PIXEL_FORMAT_RGB565_LE,
        .media_kind = WALLPAPER_PROTOCOL_MEDIA_ANIMATION,
        .total_length = TEST_ANIMATION_TOTAL_LENGTH,
        .frame_count = TEST_ANIMATION_FRAME_COUNT,
        .package_version = WALLPAPER_ANIMATION_PACKAGE_VERSION,
        .total_duration_ticks = 200U,
        .sha256 = k_animation_zero_digest,
        .name = {.bytes = name, .length = sizeof(name) - 1U},
    };
    return frame;
}

static uint32_t crc32_ieee(const uint8_t *bytes, size_t length)
{
    uint32_t crc = UINT32_MAX;
    for (size_t offset = 0U; offset < length; ++offset) {
        crc ^= bytes[offset];
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            const uint32_t mask = (uint32_t)-(int32_t)(crc & 1U);
            crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & mask);
        }
    }
    return ~crc;
}

static wallpaper_data_frame_t data_frame(
    uint32_t transfer_id, uint32_t offset,
    const uint8_t *bytes, size_t length)
{
    const wallpaper_data_frame_t frame = {
        .version = WALLPAPER_PROTOCOL_VERSION_V1,
        .transfer_id = transfer_id,
        .offset = offset,
        .crc32 = bytes == NULL ? 0U : crc32_ieee(bytes, length),
        .data = {.bytes = bytes, .length = length},
    };
    return frame;
}

static void initialize_fixture_with_window(
    fixture_t *fixture, uint16_t logical_window)
{
    memset(fixture, 0, sizeof(*fixture));
    fixture->storage.failure = WALLPAPER_TRANSFER_STORAGE_IO;
    fixture->storage.item_id = TEST_ITEM_ID;
    fixture->storage.repository_count_truth = 1U;
    fixture->storage.repository_count_after_commit = 2U;
    const wallpaper_transfer_storage_port_t port =
        storage_port(&fixture->storage);
    const wallpaper_transfer_config_t config = {
        .logical_window = logical_window,
        .repository_count = 1U,
        .repository_capacity = 4U,
        .media_validator = {
            .validate_media = fake_validate_media,
            .ctx = &fixture->storage,
        },
    };
    assert(wallpaper_transfer_service_init(
        &fixture->service, &port, &config));
    wallpaper_transfer_service_open(&fixture->service);
}

static void initialize_fixture(fixture_t *fixture)
{
    initialize_fixture_with_window(fixture, 4U);
}

static void assert_error(
    wallpaper_status_frame_t status, uint32_t transfer_id,
    wallpaper_error_code_t error, uint32_t next_offset)
{
    assert(status.opcode == WALLPAPER_OP_ERROR);
    assert(status.transfer_id == transfer_id);
    assert(status.state == WALLPAPER_STATE_ERROR);
    assert(status.error_code == error);
    assert(status.next_offset == next_offset);
    assert(status.logical_window == 0U);
    assert(status.item_id == 0U);
}

static wallpaper_status_frame_t require_status(
    wallpaper_transfer_result_t result)
{
    assert(result.status_ready);
    if (result.status.opcode == WALLPAPER_OP_ERROR) {
        assert(result.grant_token == 0U);
    }
    return result.status;
}

static wallpaper_status_frame_t require_data_status(
    wallpaper_transfer_result_t result)
{
    return require_status(result);
}

static void assert_data_accepted_without_status(
    wallpaper_transfer_result_t result)
{
    const wallpaper_status_frame_t empty = {0};
    assert(!result.status_ready);
    assert(result.grant_token == 0U);
    assert(memcmp(&result.status, &empty, sizeof(empty)) == 0);
}

static void publish_grant(
    fixture_t *fixture, wallpaper_transfer_result_t result)
{
    const wallpaper_status_frame_t status = require_status(result);
    assert(status.opcode == WALLPAPER_OP_ACCEPTED ||
           status.opcode == WALLPAPER_OP_PROGRESS);
    assert(status.logical_window == fixture->service.logical_window);
    assert(result.grant_token != 0U);
    assert(wallpaper_transfer_service_status_published(
        &fixture->service, result.grant_token,
        status.transfer_id, status.next_offset));
}

static wallpaper_status_frame_t begin_status(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    const wallpaper_begin_frame_t *frame, uint64_t now_seconds)
{
    return require_status(wallpaper_transfer_service_begin(
        service, peer, transfer_id, frame, now_seconds));
}

static wallpaper_status_frame_t query_status(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    uint64_t now_seconds)
{
    return require_status(wallpaper_transfer_service_query(
        service, peer, transfer_id, WALLPAPER_PROTOCOL_VERSION_V1,
        now_seconds));
}

static wallpaper_transfer_result_t query_version(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    uint8_t request_version, uint64_t now_seconds)
{
    return wallpaper_transfer_service_query(
        service, peer, transfer_id, request_version, now_seconds);
}

static void test_idle_v2_query_negotiates_exact_ready_and_resets(void)
{
    static const uint8_t expected_ready[WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0x80, 0x14, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    fixture_t fixture;
    initialize_fixture(&fixture);

    wallpaper_status_frame_t status = query_status(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, 0U);
    assert_error(
        status, TEST_TRANSFER_ID,
        WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V1);

    wallpaper_begin_frame_t animation = valid_animation_begin();
    status = begin_status(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, &animation, 0U);
    assert_error(
        status, TEST_TRANSFER_ID,
        WALLPAPER_ERROR_UNSUPPORTED_VERSION, 0U);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V1);
    assert(fixture.storage.begin_calls == 0U);

    const wallpaper_transfer_peer_t unauthenticated =
        peer(k_owner_a, sizeof(k_owner_a), false);
    status = require_status(query_version(
        &fixture.service, unauthenticated, 0U,
        WALLPAPER_PROTOCOL_VERSION_V2, 1U));
    assert_error(
        status, 0U, WALLPAPER_ERROR_AUTH_REQUIRED, 0U);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(fixture.service.negotiated_protocol_version ==
           WALLPAPER_PROTOCOL_VERSION_V1);

    status = require_status(query_version(
        &fixture.service, owner_a(), 0U,
        WALLPAPER_PROTOCOL_VERSION_V2, 1U));
    assert(status.opcode == WALLPAPER_OP_READY);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(status.transfer_id == 0U);
    assert(status.state == WALLPAPER_STATE_IDLE);
    assert(status.error_code == WALLPAPER_ERROR_NONE);
    assert(status.next_offset == 0U);
    assert(status.logical_window == 0U);
    assert(status.repository_count == 1U);
    assert(status.repository_capacity == 4U);
    assert(status.item_id == 0U);
    uint8_t encoded[WALLPAPER_STATUS_FRAME_BYTES];
    memset(encoded, 0xa5, sizeof(encoded));
    assert(wallpaper_protocol_encode_status(
               &status, encoded, sizeof(encoded)) == sizeof(encoded));
    assert(memcmp(encoded, expected_ready, sizeof(expected_ready)) == 0);

    const wallpaper_status_frame_t unknown = require_status(query_version(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V2, 1U));
    assert_error(
        unknown, TEST_TRANSFER_ID,
        WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);
    assert(unknown.version == WALLPAPER_PROTOCOL_VERSION_V2);

    const uint8_t negotiated = fixture.service.negotiated_protocol_version;
    const wallpaper_status_frame_t wrong = require_status(query_version(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V1, 2U));
    assert_error(
        wrong, TEST_TRANSFER_ID, WALLPAPER_ERROR_UNSUPPORTED_VERSION, 0U);
    assert(wrong.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(fixture.service.negotiated_protocol_version == negotiated);

    const wallpaper_status_frame_t unsupported = require_status(query_version(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, 3U, 3U));
    assert_error(
        unsupported, TEST_TRANSFER_ID,
        WALLPAPER_ERROR_UNSUPPORTED_VERSION, 0U);
    assert(unsupported.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(fixture.service.negotiated_protocol_version == negotiated);

    status = wallpaper_transfer_service_close(&fixture.service);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    wallpaper_transfer_service_open(&fixture.service);
    assert(fixture.service.negotiated_protocol_version ==
           WALLPAPER_PROTOCOL_VERSION_V1);
    status = query_status(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, 4U);
    assert_error(
        status, TEST_TRANSFER_ID,
        WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V1);
}

static void begin_transfer(
    fixture_t *fixture, uint32_t transfer_id,
    const wallpaper_begin_frame_t *frame)
{
    if (frame->media_kind == WALLPAPER_PROTOCOL_MEDIA_ANIMATION &&
        fixture->service.negotiated_protocol_version ==
            WALLPAPER_PROTOCOL_VERSION_V1) {
        const wallpaper_status_frame_t ready = require_status(query_version(
            &fixture->service, owner_a(), 0U,
            WALLPAPER_PROTOCOL_VERSION_V2, 9U));
        assert(ready.opcode == WALLPAPER_OP_READY);
        assert(ready.version == WALLPAPER_PROTOCOL_VERSION_V2);
        assert(ready.transfer_id == 0U);
    }
    const wallpaper_transfer_result_t result =
        wallpaper_transfer_service_begin(
            &fixture->service, owner_a(), transfer_id, frame, 10U);
    const wallpaper_status_frame_t status = require_status(result);
    assert(status.opcode == WALLPAPER_OP_ACCEPTED);
    assert(status.state == WALLPAPER_STATE_RECEIVING);
    assert(status.error_code == WALLPAPER_ERROR_NONE);
    assert(status.transfer_id == transfer_id);
    assert(status.next_offset == 0U);
    assert(status.logical_window == fixture->service.logical_window);
    assert(status.repository_count == fixture->service.repository_count);
    assert(status.repository_capacity == fixture->service.repository_capacity);
    publish_grant(fixture, result);
}

static void send_complete_zero_image(fixture_t *fixture, uint32_t transfer_id)
{
    static const uint8_t zeros[WALLPAPER_TRANSFER_MAX_DATA_BYTES] = {0};
    uint32_t offset = 0U;
    uint16_t frames_in_window = 0U;
    while (offset < WALLPAPER_CANONICAL_TOTAL_LENGTH) {
        uint32_t remaining = WALLPAPER_CANONICAL_TOTAL_LENGTH - offset;
        const uint16_t length =
            (uint16_t)(remaining > WALLPAPER_TRANSFER_MAX_DATA_BYTES
                           ? WALLPAPER_TRANSFER_MAX_DATA_BYTES
                           : remaining);
        const wallpaper_data_frame_t frame =
            data_frame(transfer_id, offset, zeros, length);
        const wallpaper_transfer_result_t result =
            wallpaper_transfer_service_data(
                &fixture->service, owner_a(), &frame, 20U);
        offset += length;
        ++frames_in_window;
        if (frames_in_window == fixture->service.logical_window) {
            const wallpaper_status_frame_t status =
                require_data_status(result);
            assert(status.opcode == WALLPAPER_OP_PROGRESS);
            assert(status.state == WALLPAPER_STATE_RECEIVING);
            assert(status.next_offset == offset);
            assert(status.logical_window == 4U);
            publish_grant(fixture, result);
            frames_in_window = 0U;
        } else {
            assert_data_accepted_without_status(result);
        }
    }
}

static wallpaper_status_frame_t commit_transfer(
    fixture_t *fixture, uint32_t transfer_id)
{
    return wallpaper_transfer_service_commit(
        &fixture->service, owner_a(), transfer_id,
        fixture->service.negotiated_protocol_version, 30U);
}

static void send_complete_zero_animation(
    fixture_t *fixture, uint32_t transfer_id)
{
    static const uint8_t zeros[WALLPAPER_TRANSFER_MAX_DATA_BYTES] = {0};
    uint32_t offset = fixture->service.next_offset;
    while (offset < TEST_ANIMATION_TOTAL_LENGTH) {
        uint32_t remaining = TEST_ANIMATION_TOTAL_LENGTH - offset;
        const uint16_t length =
            (uint16_t)(remaining > WALLPAPER_TRANSFER_MAX_DATA_BYTES
                           ? WALLPAPER_TRANSFER_MAX_DATA_BYTES
                           : remaining);
        wallpaper_data_frame_t frame =
            data_frame(transfer_id, offset, zeros, length);
        frame.version = WALLPAPER_PROTOCOL_VERSION_V2;
        const wallpaper_transfer_result_t result =
            wallpaper_transfer_service_data(
                &fixture->service, owner_a(), &frame, 20U);
        offset += length;
        if (result.status_ready) {
            const wallpaper_status_frame_t status =
                require_data_status(result);
            assert(status.opcode == WALLPAPER_OP_PROGRESS);
            assert(status.state == WALLPAPER_STATE_RECEIVING);
            assert(status.next_offset == offset);
            publish_grant(fixture, result);
        } else {
            assert_data_accepted_without_status(result);
        }
    }
}

static void complete_transfer_for_version(
    fixture_t *fixture, uint32_t transfer_id, uint8_t version)
{
    if (version == WALLPAPER_PROTOCOL_VERSION_V1) {
        send_complete_zero_image(fixture, transfer_id);
        return;
    }
    send_complete_zero_animation(fixture, transfer_id);
}

static void test_active_session_rejects_cross_version_mutations(void)
{
    enum {
        CROSS_VERSION_DATA,
        CROSS_VERSION_COMMIT,
        CROSS_VERSION_ABORT,
    };
    static const uint8_t versions[] = {
        WALLPAPER_PROTOCOL_VERSION_V1,
        WALLPAPER_PROTOCOL_VERSION_V2,
    };
    for (size_t version_index = 0U;
         version_index < sizeof(versions) / sizeof(versions[0]);
         ++version_index) {
        const uint8_t session_version = versions[version_index];
        const uint8_t wrong_version =
            session_version == WALLPAPER_PROTOCOL_VERSION_V1
                ? WALLPAPER_PROTOCOL_VERSION_V2
                : WALLPAPER_PROTOCOL_VERSION_V1;
        for (unsigned operation = CROSS_VERSION_DATA;
             operation <= CROSS_VERSION_ABORT; ++operation) {
            fixture_t fixture;
            initialize_fixture(&fixture);
            wallpaper_begin_frame_t begin =
                session_version == WALLPAPER_PROTOCOL_VERSION_V1
                    ? valid_begin()
                    : valid_animation_begin();
            begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
            assert(fixture.service.negotiated_protocol_version ==
                   session_version);

            if (operation == CROSS_VERSION_COMMIT) {
                complete_transfer_for_version(
                    &fixture, TEST_TRANSFER_ID, session_version);
            }
            const uint32_t next_offset = fixture.service.next_offset;
            const size_t append_calls = fixture.storage.append_calls;
            const size_t commit_calls = fixture.storage.commit_calls;
            const size_t abort_calls = fixture.storage.abort_calls;
            wallpaper_status_frame_t status;
            if (operation == CROSS_VERSION_DATA) {
                const uint8_t byte = 0U;
                wallpaper_data_frame_t frame =
                    data_frame(TEST_TRANSFER_ID, 0U, &byte, 1U);
                frame.version = wrong_version;
                status = require_data_status(
                    wallpaper_transfer_service_data(
                        &fixture.service, owner_a(), &frame, 21U));
            } else if (operation == CROSS_VERSION_COMMIT) {
                status = wallpaper_transfer_service_commit(
                    &fixture.service, owner_a(), TEST_TRANSFER_ID,
                    wrong_version, 21U);
            } else {
                status = wallpaper_transfer_service_abort(
                    &fixture.service, owner_a(), TEST_TRANSFER_ID,
                    wrong_version, 21U);
            }
            assert_error(
                status, TEST_TRANSFER_ID,
                WALLPAPER_ERROR_UNSUPPORTED_VERSION, next_offset);
            assert(status.version == session_version);
            assert(fixture.service.staging_live);
            assert(fixture.service.transfer_id == TEST_TRANSFER_ID);
            assert(fixture.service.next_offset == next_offset);
            assert(fixture.service.negotiated_protocol_version ==
                   session_version);
            assert(fixture.storage.append_calls == append_calls);
            assert(fixture.storage.commit_calls == commit_calls);
            assert(fixture.storage.abort_calls == abort_calls);

            status = wallpaper_transfer_service_abort(
                &fixture.service, owner_a(), TEST_TRANSFER_ID,
                session_version, 22U);
            assert(status.opcode == WALLPAPER_OP_ABORTED);
        }
    }
}

static void test_v2_bad_chunk_crc_preserves_wire_identity(void)
{
    static const uint8_t bad_crc[] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0x05, 0x10, 0x00,
        0x40, 0x30, 0x20, 0x10, 0x00, 0x00, 0x00, 0x00,
        0x04, 0x00, 0x00, 0x00, 0xcd, 0xfb, 0x3c, 0xb6,
        0x01, 0x02, 0x03, 0x05,
    };
    static const uint8_t expected[WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0xff, 0x14, 0x00,
        0x40, 0x30, 0x20, 0x10, 0x05, 0x00, 0x08, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    static const uint8_t expected_unrecognized[
        WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0xff, 0x14, 0x00,
        0x40, 0x30, 0x20, 0x10, 0x05, 0x00, 0x0e, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    static const uint8_t expected_v1_in_v2[
        WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0xff, 0x14, 0x00,
        0x40, 0x30, 0x20, 0x10, 0x05, 0x00, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    static const uint8_t expected_v2_in_v1[
        WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x01, 0xff, 0x14, 0x00,
        0x40, 0x30, 0x20, 0x10, 0x05, 0x00, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_animation_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    assert(fixture.service.negotiated_protocol_version ==
           WALLPAPER_PROTOCOL_VERSION_V2);

    wallpaper_data_frame_t frame;
    wallpaper_status_frame_t status;
    wallpaper_frame_header_t wire_header;
    assert(wallpaper_protocol_inspect_header(
        bad_crc, sizeof(bad_crc), &wire_header));
    wallpaper_protocol_result_t decode = wallpaper_protocol_decode_data(
        bad_crc, sizeof(bad_crc), &frame);
    assert(decode == WALLPAPER_PROTOCOL_CRC_MISMATCH);
    status = wallpaper_io_decoder_error_status(
        &fixture.service, true, &wire_header, decode,
        fixture.service.repository_count,
        fixture.service.repository_capacity);
    uint8_t encoded[WALLPAPER_STATUS_FRAME_BYTES];
    memset(encoded, 0xa5, sizeof(encoded));
    assert(wallpaper_protocol_encode_status(
               &status, encoded, sizeof(encoded)) == sizeof(encoded));
    assert(memcmp(encoded, expected, sizeof(expected)) == 0);
    assert(fixture.service.staging_live);
    assert(fixture.service.next_offset == 0U);
    assert(fixture.storage.append_calls == 0U);

    uint8_t unrecognized[sizeof(bad_crc)];
    memcpy(unrecognized, bad_crc, sizeof(unrecognized));
    unrecognized[0] = 0U;
    assert(!wallpaper_protocol_inspect_header(
        unrecognized, sizeof(unrecognized), &wire_header));
    decode = wallpaper_protocol_decode_data(
        unrecognized, sizeof(unrecognized), &frame);
    assert(decode == WALLPAPER_PROTOCOL_INVALID_MAGIC);
    status = wallpaper_io_decoder_error_status(
        &fixture.service, false, NULL, decode,
        fixture.service.repository_count,
        fixture.service.repository_capacity);
    memset(encoded, 0xa5, sizeof(encoded));
    assert(wallpaper_protocol_encode_status(
               &status, encoded, sizeof(encoded)) == sizeof(encoded));
    assert(memcmp(
               encoded, expected_unrecognized,
               sizeof(expected_unrecognized)) == 0);

    uint8_t cross_version[sizeof(bad_crc)];
    memcpy(cross_version, bad_crc, sizeof(cross_version));
    cross_version[4] = WALLPAPER_PROTOCOL_VERSION_V1;
    assert(wallpaper_protocol_inspect_header(
        cross_version, sizeof(cross_version), &wire_header));
    decode = wallpaper_protocol_decode_data(
        cross_version, sizeof(cross_version), &frame);
    assert(decode == WALLPAPER_PROTOCOL_CRC_MISMATCH);
    status = wallpaper_io_decoder_error_status(
        &fixture.service, true, &wire_header, decode,
        fixture.service.repository_count,
        fixture.service.repository_capacity);
    memset(encoded, 0xa5, sizeof(encoded));
    assert(wallpaper_protocol_encode_status(
               &status, encoded, sizeof(encoded)) == sizeof(encoded));
    assert(memcmp(encoded, expected_v1_in_v2, sizeof(expected_v1_in_v2)) == 0);
    assert(fixture.service.staging_live);
    assert(fixture.service.next_offset == 0U);
    assert(fixture.storage.append_calls == 0U);

    status = wallpaper_transfer_service_abort(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V2, 22U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);

    initialize_fixture(&fixture);
    begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    assert(fixture.service.negotiated_protocol_version ==
           WALLPAPER_PROTOCOL_VERSION_V1);
    assert(wallpaper_protocol_inspect_header(
        bad_crc, sizeof(bad_crc), &wire_header));
    decode = wallpaper_protocol_decode_data(
        bad_crc, sizeof(bad_crc), &frame);
    assert(decode == WALLPAPER_PROTOCOL_CRC_MISMATCH);
    status = wallpaper_io_decoder_error_status(
        &fixture.service, true, &wire_header, decode,
        fixture.service.repository_count,
        fixture.service.repository_capacity);
    memset(encoded, 0xa5, sizeof(encoded));
    assert(wallpaper_protocol_encode_status(
               &status, encoded, sizeof(encoded)) == sizeof(encoded));
    assert(memcmp(encoded, expected_v2_in_v1, sizeof(expected_v2_in_v1)) == 0);
    assert(fixture.service.staging_live);
    assert(fixture.service.next_offset == 0U);
    assert(fixture.storage.append_calls == 0U);

    status = wallpaper_transfer_service_abort(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V1, 22U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
}

static void test_negotiated_v2_decoder_errors_keep_session_identity(void)
{
    static const uint8_t malformed_v1[] = {
        0x45, 0x45, 0x50, 0x57, 0x01, 0x05, 0x10, 0x00,
        0x40, 0x30, 0x20, 0x10, 0x00, 0x00, 0x00, 0x00,
        0x04, 0x00, 0x00, 0x00, 0xcd, 0xfb, 0x3c, 0xb6,
        0x01, 0x02, 0x03, 0x05,
    };
    static const uint8_t expected_before_begin[
        WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0xff, 0x14, 0x00,
        0x40, 0x30, 0x20, 0x10, 0x05, 0x00, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    static const uint8_t expected_unsupported_active[
        WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0xff, 0x14, 0x00,
        0x40, 0x30, 0x20, 0x10, 0x05, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_status_frame_t status = require_status(query_version(
        &fixture.service, owner_a(), 0U,
        WALLPAPER_PROTOCOL_VERSION_V2, 1U));
    assert(status.opcode == WALLPAPER_OP_READY);
    assert(status.transfer_id == 0U);
    assert(!fixture.service.staging_live);

    wallpaper_frame_header_t header;
    wallpaper_data_frame_t frame;
    assert(wallpaper_protocol_inspect_header(
        malformed_v1, sizeof(malformed_v1), &header));
    wallpaper_protocol_result_t decode = wallpaper_protocol_decode_data(
        malformed_v1, sizeof(malformed_v1), &frame);
    assert(decode == WALLPAPER_PROTOCOL_CRC_MISMATCH);
    status = wallpaper_io_decoder_error_status(
        &fixture.service, true, &header, decode,
        fixture.service.repository_count,
        fixture.service.repository_capacity);
    uint8_t encoded[WALLPAPER_STATUS_FRAME_BYTES];
    memset(encoded, 0xa5, sizeof(encoded));
    assert(wallpaper_protocol_encode_status(
               &status, encoded, sizeof(encoded)) == sizeof(encoded));
    assert(memcmp(
               encoded, expected_before_begin,
               sizeof(expected_before_begin)) == 0);
    assert(!fixture.service.staging_live);

    wallpaper_begin_frame_t begin = valid_animation_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    static const uint8_t zeros[4] = {0};
    wallpaper_data_frame_t data =
        data_frame(TEST_TRANSFER_ID, 0U, zeros, sizeof(zeros));
    data.version = WALLPAPER_PROTOCOL_VERSION_V2;
    assert_data_accepted_without_status(wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &data, 20U));
    assert(fixture.service.next_offset == 4U);

    uint8_t unsupported[sizeof(malformed_v1)];
    memcpy(unsupported, malformed_v1, sizeof(unsupported));
    unsupported[4] = 3U;
    assert(wallpaper_protocol_inspect_header(
        unsupported, sizeof(unsupported), &header));
    decode = wallpaper_protocol_decode_data(
        unsupported, sizeof(unsupported), &frame);
    assert(decode == WALLPAPER_PROTOCOL_UNSUPPORTED_VERSION);
    status = wallpaper_io_decoder_error_status(
        &fixture.service, true, &header, decode,
        fixture.service.repository_count,
        fixture.service.repository_capacity);
    memset(encoded, 0xa5, sizeof(encoded));
    assert(wallpaper_protocol_encode_status(
               &status, encoded, sizeof(encoded)) == sizeof(encoded));
    assert(memcmp(
               encoded, expected_unsupported_active,
               sizeof(expected_unsupported_active)) == 0);
    assert(fixture.service.staging_live);
    assert(fixture.service.next_offset == 4U);
    assert(fixture.storage.append_calls == 1U);

    status = wallpaper_transfer_service_abort(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V2, 22U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
}

static void test_worker_owner_busy_status_uses_v2_request_identity(void)
{
    static const uint8_t expected_owner_busy[
        WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0xff, 0x14, 0x00,
        0x40, 0x30, 0x20, 0x10, 0x05, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_status_frame_t status = require_status(query_version(
        &fixture.service, owner_a(), 0U,
        WALLPAPER_PROTOCOL_VERSION_V2, 1U));
    assert(status.opcode == WALLPAPER_OP_READY);
    assert(status.transfer_id == 0U);

    const wallpaper_frame_header_t begin_request = {
        .version = WALLPAPER_PROTOCOL_VERSION_V2,
        .opcode = WALLPAPER_OP_BEGIN,
        .transfer_id = TEST_TRANSFER_ID,
    };
    status = wallpaper_io_local_error_status(
        &fixture.service, true, &begin_request, WALLPAPER_ERROR_BUSY,
        fixture.service.repository_count,
        fixture.service.repository_capacity);
    uint8_t encoded[WALLPAPER_STATUS_FRAME_BYTES];
    memset(encoded, 0xa5, sizeof(encoded));
    assert(wallpaper_protocol_encode_status(
               &status, encoded, sizeof(encoded)) == sizeof(encoded));
    assert(memcmp(encoded, expected_owner_busy, sizeof(expected_owner_busy)) == 0);
    assert(!fixture.service.staging_live);
}

static void test_worker_overflow_busy_uses_active_v2_transfer_identity(void)
{
    static const uint8_t expected_overflow_busy[
        WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0xff, 0x14, 0x00,
        0x40, 0x30, 0x20, 0x10, 0x05, 0x00, 0x04, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_status_frame_t status = require_status(query_version(
        &fixture.service, owner_a(), 0U,
        WALLPAPER_PROTOCOL_VERSION_V2, 1U));
    assert(status.opcode == WALLPAPER_OP_READY);
    assert(status.transfer_id == 0U);
    wallpaper_begin_frame_t begin = valid_animation_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    static const uint8_t zeros[4] = {0};
    wallpaper_data_frame_t data =
        data_frame(TEST_TRANSFER_ID, 0U, zeros, sizeof(zeros));
    data.version = WALLPAPER_PROTOCOL_VERSION_V2;
    assert_data_accepted_without_status(wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &data, 20U));
    assert(fixture.service.next_offset == 4U);

    status = wallpaper_io_local_error_status(
        &fixture.service, false, NULL, WALLPAPER_ERROR_BUSY,
        fixture.service.repository_count,
        fixture.service.repository_capacity);
    uint8_t encoded[WALLPAPER_STATUS_FRAME_BYTES];
    memset(encoded, 0xa5, sizeof(encoded));
    assert(wallpaper_protocol_encode_status(
               &status, encoded, sizeof(encoded)) == sizeof(encoded));
    assert(memcmp(
               encoded, expected_overflow_busy,
               sizeof(expected_overflow_busy)) == 0);
    assert(fixture.service.staging_live);
    assert(fixture.service.next_offset == 4U);
    assert(fixture.storage.append_calls == 1U);

    status = wallpaper_transfer_service_abort(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V2, 22U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
}

static void test_worker_reconnect_ready_uses_negotiated_v2(void)
{
    static const uint8_t expected_ready[WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0x80, 0x14, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_status_frame_t status = require_status(query_version(
        &fixture.service, owner_a(), 0U,
        WALLPAPER_PROTOCOL_VERSION_V2, 1U));
    assert(status.opcode == WALLPAPER_OP_READY);
    assert(status.transfer_id == 0U);
    wallpaper_begin_frame_t begin = valid_animation_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    assert(fixture.service.staging_live);

    status = wallpaper_io_ready_status(
        &fixture.service, true, fixture.service.repository_count,
        fixture.service.repository_capacity);
    uint8_t encoded[WALLPAPER_STATUS_FRAME_BYTES];
    memset(encoded, 0xa5, sizeof(encoded));
    assert(wallpaper_protocol_encode_status(
               &status, encoded, sizeof(encoded)) == sizeof(encoded));
    assert(memcmp(encoded, expected_ready, sizeof(expected_ready)) == 0);
    assert(fixture.service.staging_live);
    assert(fixture.service.next_offset == 0U);

    status = wallpaper_transfer_service_abort(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V2, 22U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
}

static void test_initialization_and_adversarial_values(void)
{
    wallpaper_transfer_service_t service;
    fake_storage_t storage = {0};
    wallpaper_transfer_storage_port_t port = storage_port(&storage);
    wallpaper_transfer_config_t config = {
        .logical_window = 4U,
        .repository_count = 1U,
        .repository_capacity = 4U,
    };
    assert(!wallpaper_transfer_service_init(NULL, &port, &config));
    assert(!wallpaper_transfer_service_init(&service, NULL, &config));
    assert(!wallpaper_transfer_service_init(&service, &port, NULL));
    config.logical_window = 0U;
    assert(!wallpaper_transfer_service_init(&service, &port, &config));
    config.logical_window = 4U;
    config.repository_count = 5U;
    assert(!wallpaper_transfer_service_init(&service, &port, &config));
    config.repository_count = 0U;
    assert(wallpaper_transfer_service_init(&service, &port, &config));
    config.repository_count = 1U;
    config.repository_capacity = 0U;
    assert(!wallpaper_transfer_service_init(&service, &port, &config));
    config.repository_count = 1U;
    config.repository_capacity = 4U;

    wallpaper_transfer_storage_port_t invalid = port;
    invalid.begin = NULL;
    assert(!wallpaper_transfer_service_init(&service, &invalid, &config));
    invalid = port;
    invalid.append = NULL;
    assert(!wallpaper_transfer_service_init(&service, &invalid, &config));
    invalid = port;
    invalid.sync = NULL;
    assert(!wallpaper_transfer_service_init(&service, &invalid, &config));
    invalid = port;
    invalid.read = NULL;
    assert(!wallpaper_transfer_service_init(&service, &invalid, &config));
    invalid = port;
    invalid.commit = NULL;
    assert(!wallpaper_transfer_service_init(&service, &invalid, &config));
    invalid = port;
    invalid.abort = NULL;
    assert(!wallpaper_transfer_service_init(&service, &invalid, &config));
    invalid = port;
    invalid.last_error = NULL;
    assert(!wallpaper_transfer_service_init(&service, &invalid, &config));

    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    assert_error(
        begin_status(
            NULL, owner_a(), TEST_TRANSFER_ID, &begin, 0U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_INTERNAL, 0U);
    assert_error(
        begin_status(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, NULL, 0U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_INVALID_LENGTH, 0U);
    wallpaper_data_frame_t data = data_frame(
        TEST_TRANSFER_ID, 0U, (const uint8_t *)"a", 1U);
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), NULL, 0U)),
        0U, WALLPAPER_ERROR_INVALID_LENGTH, 0U);
    data.data.bytes = NULL;
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &data, 0U)),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);

    wallpaper_transfer_peer_t oversized_identity = owner_a();
    oversized_identity.identity_length =
        WALLPAPER_TRANSFER_OWNER_ID_MAX_BYTES + 1U;
    assert_error(
        begin_status(
            &fixture.service, oversized_identity,
            TEST_TRANSFER_ID, &begin, 0U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_AUTH_REQUIRED, 0U);
}

static void test_empty_repository_initialization_and_runtime_count(void)
{
    fixture_t fixture;
    memset(&fixture, 0, sizeof(fixture));
    fixture.storage.failure = WALLPAPER_TRANSFER_STORAGE_IO;
    fixture.storage.item_id = TEST_ITEM_ID;
    const wallpaper_transfer_storage_port_t port = storage_port(&fixture.storage);
    const wallpaper_transfer_config_t config = {
        .logical_window = 4U,
        .repository_count = 0U,
        .repository_capacity = 4U,
    };
    assert(wallpaper_transfer_service_init(&fixture.service, &port, &config));
    assert(fixture.service.repository_count == 0U);
    wallpaper_transfer_service_open(&fixture.service);

    wallpaper_begin_frame_t begin = valid_begin();
    const wallpaper_status_frame_t status = begin_status(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 10U);
    assert(status.opcode == WALLPAPER_OP_ACCEPTED);
    assert(status.repository_count == 0U);

    assert(wallpaper_transfer_service_set_repository_count(
        &fixture.service, 0U));
    assert(fixture.service.repository_count == 0U);
    assert(!wallpaper_transfer_service_set_repository_count(
        &fixture.service,
        (uint16_t)(fixture.service.repository_capacity + 1U)));

    const wallpaper_status_frame_t reset =
        wallpaper_transfer_service_factory_reset(&fixture.service, 0U, 6U);
    assert(reset.opcode == WALLPAPER_OP_ABORTED);
    assert(reset.repository_count == 0U);
    assert(reset.repository_capacity == 6U);
}

static void test_delete_count_sync_is_visible_to_status_queries(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_transfer_service_open(&fixture.service);

    const uint16_t valid_count = fixture.service.repository_count;
    assert(!wallpaper_transfer_service_set_repository_count(
        &fixture.service,
        (uint16_t)(fixture.service.repository_capacity + 1U)));
    assert(fixture.service.repository_count == valid_count);
    assert(wallpaper_transfer_service_set_repository_count(
        &fixture.service, 0U));
    assert(fixture.service.repository_count == 0U);
    const wallpaper_transfer_result_t query =
        wallpaper_transfer_service_query(
            &fixture.service, owner_a(), 0U,
            WALLPAPER_PROTOCOL_VERSION_V1, 10U);
    const wallpaper_status_frame_t status = require_status(query);
    assert(status.repository_count == 0U);
}

static void test_active_transfer_is_authoritative_for_delete_exclusion(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_transfer_service_open(&fixture.service);
    wallpaper_begin_frame_t begin = valid_begin();

    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);

    assert(fixture.service.staging_live);
    assert(fixture.service.transfer_id == TEST_TRANSFER_ID);
}

static void test_commit_and_abort_are_terminal_protocol_states(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_transfer_service_open(&fixture.service);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    send_complete_zero_image(&fixture, TEST_TRANSFER_ID);

    const wallpaper_status_frame_t committed =
        commit_transfer(&fixture, TEST_TRANSFER_ID);
    assert(committed.state == WALLPAPER_STATE_COMMITTED);

    begin_transfer(&fixture, SECOND_TRANSFER_ID, &begin);
    const wallpaper_status_frame_t aborted =
        wallpaper_transfer_service_abort(
            &fixture.service, owner_a(), SECOND_TRANSFER_ID,
            fixture.service.negotiated_protocol_version, 200U);
    assert(aborted.state == WALLPAPER_STATE_ABORTED);
}

static void test_begin_format_matrix(void)
{
    typedef enum {
        BAD_WIDTH,
        BAD_HEIGHT,
        BAD_STRIDE,
        BAD_PIXEL_FORMAT,
        BAD_TOTAL_LENGTH,
        BAD_NAME_LENGTH,
        BAD_NAME_POINTER,
        BAD_NAME_UTF8,
        BAD_DIGEST
    } bad_field_t;
    static const uint8_t invalid_utf8[] = {0xc0U, 0x80U};
    for (bad_field_t field = BAD_WIDTH; field <= BAD_DIGEST; ++field) {
        fixture_t fixture;
        initialize_fixture(&fixture);
        wallpaper_begin_frame_t begin = valid_begin();
        wallpaper_error_code_t expected = WALLPAPER_ERROR_INVALID_FORMAT;
        switch (field) {
        case BAD_WIDTH:
            begin.width = WALLPAPER_CANONICAL_WIDTH - 1U;
            break;
        case BAD_HEIGHT:
            begin.height = WALLPAPER_CANONICAL_HEIGHT + 1U;
            break;
        case BAD_STRIDE:
            begin.stride = WALLPAPER_CANONICAL_STRIDE - 2U;
            break;
        case BAD_PIXEL_FORMAT:
            begin.pixel_format = 2U;
            break;
        case BAD_TOTAL_LENGTH:
            begin.total_length = WALLPAPER_CANONICAL_TOTAL_LENGTH - 1U;
            break;
        case BAD_NAME_LENGTH:
            begin.name.length = WALLPAPER_NAME_MAX_BYTES + 1U;
            expected = WALLPAPER_ERROR_INVALID_LENGTH;
            break;
        case BAD_NAME_POINTER:
            begin.name.bytes = NULL;
            expected = WALLPAPER_ERROR_INVALID_LENGTH;
            break;
        case BAD_NAME_UTF8:
            begin.name.bytes = invalid_utf8;
            begin.name.length = sizeof(invalid_utf8);
            break;
        case BAD_DIGEST:
            begin.sha256 = NULL;
            expected = WALLPAPER_ERROR_INVALID_LENGTH;
            break;
        }
        assert_error(
            begin_status(
                &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 0U),
            TEST_TRANSFER_ID, expected, 0U);
        assert(fixture.storage.begin_calls == 0U);
        assert(fixture.storage.abort_calls == 0U);
    }

    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t empty_name = valid_begin();
    empty_name.name.bytes = NULL;
    empty_name.name.length = 0U;
    begin_transfer(&fixture, TEST_TRANSFER_ID, &empty_name);
}

static void test_authentication_busy_query_abort_and_owner(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    wallpaper_transfer_peer_t unauthenticated =
        peer(k_owner_a, sizeof(k_owner_a), false);
    assert_error(
        begin_status(
            &fixture.service, unauthenticated, TEST_TRANSFER_ID, &begin, 0U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_AUTH_REQUIRED, 0U);
    assert(fixture.storage.begin_calls == 0U);

    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    assert_error(
        begin_status(
            &fixture.service, owner_a(), SECOND_TRANSFER_ID, &begin, 11U),
        SECOND_TRANSFER_ID, WALLPAPER_ERROR_BUSY, 0U);
    assert_error(
        query_status(
            &fixture.service, owner_b(), TEST_TRANSFER_ID, 11U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_NOT_OWNER, 0U);
    assert_error(
        query_status(
            &fixture.service, owner_a(), SECOND_TRANSFER_ID, 11U),
        SECOND_TRANSFER_ID, WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);

    wallpaper_status_frame_t status = query_status(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, 11U);
    assert(status.opcode == WALLPAPER_OP_PROGRESS);
    assert(status.state == WALLPAPER_STATE_RECEIVING);
    assert(status.next_offset == 0U);

    assert_error(
        wallpaper_transfer_service_abort(
            &fixture.service, owner_b(), TEST_TRANSFER_ID,
            fixture.service.negotiated_protocol_version, 12U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_NOT_OWNER, 0U);
    assert(fixture.storage.abort_calls == 0U);
    status = wallpaper_transfer_service_abort(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        fixture.service.negotiated_protocol_version, 12U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(status.state == WALLPAPER_STATE_ABORTED);
    assert(status.next_offset == 0U);
    assert(fixture.storage.abort_calls == 1U);
    assert_error(
        wallpaper_transfer_service_abort(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            fixture.service.negotiated_protocol_version, 13U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);
    assert(fixture.storage.abort_calls == 1U);
}

static void test_unauthorized_calls_do_not_observe_or_expire_transfer(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);

    const uint8_t byte = 0U;
    const wallpaper_data_frame_t first =
        data_frame(TEST_TRANSFER_ID, 0U, &byte, 1U);
    assert_data_accepted_without_status(
        wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &first, 11U));
    assert(fixture.service.next_offset == 1U);
    wallpaper_transfer_service_disconnect(
        &fixture.service, owner_a(), 100U);

    const wallpaper_transfer_peer_t unauthenticated =
        peer(k_owner_a, sizeof(k_owner_a), false);
    const wallpaper_data_frame_t wrong_transfer_data =
        data_frame(SECOND_TRANSFER_ID, 1U, &byte, 1U);
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, unauthenticated,
            &wrong_transfer_data, 401U)),
        SECOND_TRANSFER_ID, WALLPAPER_ERROR_AUTH_REQUIRED, 0U);
    assert_error(
        query_status(
            &fixture.service, unauthenticated,
            SECOND_TRANSFER_ID, 401U),
        SECOND_TRANSFER_ID, WALLPAPER_ERROR_AUTH_REQUIRED, 0U);
    assert_error(
        wallpaper_transfer_service_commit(
            &fixture.service, unauthenticated,
            SECOND_TRANSFER_ID,
            fixture.service.negotiated_protocol_version, 401U),
        SECOND_TRANSFER_ID, WALLPAPER_ERROR_AUTH_REQUIRED, 0U);
    assert_error(
        wallpaper_transfer_service_abort(
            &fixture.service, unauthenticated,
            SECOND_TRANSFER_ID,
            fixture.service.negotiated_protocol_version, 401U),
        SECOND_TRANSFER_ID, WALLPAPER_ERROR_AUTH_REQUIRED, 0U);

    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_b(), &wrong_transfer_data, 401U)),
        SECOND_TRANSFER_ID, WALLPAPER_ERROR_NOT_OWNER, 0U);
    assert_error(
        query_status(
            &fixture.service, owner_b(), SECOND_TRANSFER_ID, 401U),
        SECOND_TRANSFER_ID, WALLPAPER_ERROR_NOT_OWNER, 0U);
    assert_error(
        wallpaper_transfer_service_commit(
            &fixture.service, owner_b(), SECOND_TRANSFER_ID,
            fixture.service.negotiated_protocol_version, 401U),
        SECOND_TRANSFER_ID, WALLPAPER_ERROR_NOT_OWNER, 0U);
    assert_error(
        wallpaper_transfer_service_abort(
            &fixture.service, owner_b(), SECOND_TRANSFER_ID,
            fixture.service.negotiated_protocol_version, 401U),
        SECOND_TRANSFER_ID, WALLPAPER_ERROR_NOT_OWNER, 0U);

    assert(fixture.storage.abort_calls == 0U);
    assert(fixture.service.staging_live);
    const wallpaper_status_frame_t status =
        wallpaper_transfer_service_poll(&fixture.service, 401U);
    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_TIMEOUT, 1U);
    assert(fixture.storage.abort_calls == 1U);
}

static void test_owner_wrong_id_does_not_expire_active_transfer(void)
{
    enum { DATA_OPERATION, QUERY_OPERATION, COMMIT_OPERATION, ABORT_OPERATION };
    for (unsigned operation = DATA_OPERATION;
         operation <= ABORT_OPERATION; ++operation) {
        fixture_t fixture;
        initialize_fixture(&fixture);
        wallpaper_begin_frame_t begin = valid_begin();
        begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
        const uint8_t byte = 0U;
        const wallpaper_data_frame_t first =
            data_frame(TEST_TRANSFER_ID, 0U, &byte, 1U);
        assert_data_accepted_without_status(
            wallpaper_transfer_service_data(
                &fixture.service, owner_a(), &first, 11U));
        wallpaper_transfer_service_disconnect(
            &fixture.service, owner_a(), 100U);

        wallpaper_status_frame_t wrong;
        if (operation == DATA_OPERATION) {
            const wallpaper_data_frame_t wrong_data =
                data_frame(SECOND_TRANSFER_ID, 1U, &byte, 1U);
            wrong = require_data_status(
                wallpaper_transfer_service_data(
                    &fixture.service, owner_a(), &wrong_data, 401U));
        } else if (operation == QUERY_OPERATION) {
            wrong = query_status(
                &fixture.service, owner_a(), SECOND_TRANSFER_ID, 401U);
        } else if (operation == COMMIT_OPERATION) {
            wrong = wallpaper_transfer_service_commit(
                &fixture.service, owner_a(), SECOND_TRANSFER_ID,
                fixture.service.negotiated_protocol_version, 401U);
        } else {
            wrong = wallpaper_transfer_service_abort(
                &fixture.service, owner_a(), SECOND_TRANSFER_ID,
                fixture.service.negotiated_protocol_version, 401U);
        }
        assert_error(
            wrong, SECOND_TRANSFER_ID,
            WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);
        assert(fixture.storage.abort_calls == 0U);
        assert(fixture.service.staging_live);
        assert(fixture.service.next_offset == 1U);

        const wallpaper_status_frame_t expired = query_status(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, 401U);
        assert_error(
            expired, TEST_TRANSFER_ID, WALLPAPER_ERROR_TIMEOUT, 1U);
        assert(fixture.storage.abort_calls == 1U);
    }
}

static void test_grant_tokens_reject_stale_aba_and_skip_zero(void)
{
    fixture_t fixture;
    initialize_fixture_with_window(&fixture, 2U);
    wallpaper_begin_frame_t begin = valid_begin();

    const wallpaper_transfer_result_t first =
        wallpaper_transfer_service_begin(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 10U);
    const wallpaper_status_frame_t first_status = require_status(first);
    assert(first.grant_token != 0U);
    const wallpaper_status_frame_t aborted =
        wallpaper_transfer_service_abort(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            fixture.service.negotiated_protocol_version, 11U);
    assert(aborted.opcode == WALLPAPER_OP_ABORTED);

    const wallpaper_transfer_result_t second =
        wallpaper_transfer_service_begin(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 12U);
    const wallpaper_status_frame_t second_status = require_status(second);
    assert(second.grant_token != 0U);
    assert(second.grant_token != first.grant_token);
    assert(!wallpaper_transfer_service_status_published(
        &fixture.service, first.grant_token,
        first_status.transfer_id, first_status.next_offset));
    const uint8_t byte = 0U;
    const wallpaper_data_frame_t frame =
        data_frame(TEST_TRANSFER_ID, 0U, &byte, 1U);
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &frame, 13U)),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_BUSY, 0U);
    assert(wallpaper_transfer_service_status_published(
        &fixture.service, second.grant_token,
        second_status.transfer_id, second_status.next_offset));
    assert(!wallpaper_transfer_service_status_published(
        &fixture.service, second.grant_token,
        second_status.transfer_id, second_status.next_offset));

    const wallpaper_transfer_result_t query =
        wallpaper_transfer_service_query(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            WALLPAPER_PROTOCOL_VERSION_V1, 14U);
    const wallpaper_status_frame_t query_value = require_status(query);
    assert(query.grant_token != 0U);
    assert(query.grant_token != second.grant_token);
    assert(!wallpaper_transfer_service_status_published(
        &fixture.service, second.grant_token,
        second_status.transfer_id, second_status.next_offset));
    assert(wallpaper_transfer_service_status_published(
        &fixture.service, query.grant_token,
        query_value.transfer_id, query_value.next_offset));

    wallpaper_transfer_service_abort(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        fixture.service.negotiated_protocol_version, 15U);
    fixture.service.grant_token_counter = UINT64_MAX;
    const wallpaper_transfer_result_t wrapped =
        wallpaper_transfer_service_begin(
            &fixture.service, owner_a(), SECOND_TRANSFER_ID, &begin, 16U);
    assert(require_status(wrapped).opcode == WALLPAPER_OP_ACCEPTED);
    assert(wrapped.grant_token == UINT64_C(1));
}

static void test_window_credit_publication_query_and_duplicates(void)
{
    fixture_t fixture;
    initialize_fixture_with_window(&fixture, 2U);
    wallpaper_begin_frame_t begin = valid_begin();
    const wallpaper_transfer_result_t accepted_result =
        wallpaper_transfer_service_begin(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 10U);
    const wallpaper_status_frame_t accepted =
        require_status(accepted_result);
    assert(accepted.opcode == WALLPAPER_OP_ACCEPTED);
    assert(accepted.logical_window == 2U);
    assert(accepted_result.grant_token != 0U);

    static const uint8_t bytes[] = {0U, 1U, 2U, 3U, 4U};
    wallpaper_data_frame_t frames[sizeof(bytes)];
    for (size_t index = 0U; index < sizeof(bytes); ++index) {
        frames[index] = data_frame(
            TEST_TRANSFER_ID, (uint32_t)index, &bytes[index], 1U);
    }

    wallpaper_transfer_result_t result =
        wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &frames[0], 11U);
    assert_error(
        require_data_status(result), TEST_TRANSFER_ID,
        WALLPAPER_ERROR_BUSY, 0U);
    assert(fixture.storage.append_calls == 0U);

    assert(wallpaper_transfer_service_status_published(
        &fixture.service, accepted_result.grant_token,
        accepted.transfer_id, accepted.next_offset));
    assert(!wallpaper_transfer_service_status_published(
        &fixture.service, accepted_result.grant_token,
        accepted.transfer_id, accepted.next_offset));

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[0], 12U);
    assert_data_accepted_without_status(result);
    assert(fixture.storage.append_calls == 1U);

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[0], 13U);
    const wallpaper_status_frame_t repeated_partial =
        require_data_status(result);
    assert(repeated_partial.opcode == WALLPAPER_OP_PROGRESS);
    assert(repeated_partial.next_offset == 1U);
    assert(repeated_partial.logical_window == 1U);
    assert(result.grant_token == 0U);
    assert(fixture.storage.append_calls == 1U);

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[1], 14U);
    wallpaper_status_frame_t boundary = require_data_status(result);
    assert(boundary.opcode == WALLPAPER_OP_PROGRESS);
    assert(boundary.next_offset == 2U);
    assert(boundary.logical_window == 2U);
    const uint64_t boundary_token = result.grant_token;
    assert(boundary_token != 0U);
    assert(fixture.storage.append_calls == 2U);

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[2], 15U);
    assert_error(
        require_data_status(result), TEST_TRANSFER_ID,
        WALLPAPER_ERROR_BUSY, 2U);
    assert(fixture.storage.append_calls == 2U);

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[1], 16U);
    const wallpaper_status_frame_t repeated_pending =
        require_data_status(result);
    assert(repeated_pending.opcode == WALLPAPER_OP_PROGRESS);
    assert(repeated_pending.next_offset == 2U);
    assert(result.grant_token == boundary_token);
    assert(fixture.storage.append_calls == 2U);

    assert(wallpaper_transfer_service_status_published(
        &fixture.service, result.grant_token,
        repeated_pending.transfer_id,
        repeated_pending.next_offset));
    assert(!wallpaper_transfer_service_status_published(
        &fixture.service, boundary_token,
        boundary.transfer_id, boundary.next_offset));

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[1], 17U);
    const wallpaper_status_frame_t repeated_published =
        require_data_status(result);
    assert(repeated_published.opcode == WALLPAPER_OP_PROGRESS);
    assert(repeated_published.next_offset == 2U);
    assert(repeated_published.logical_window == 2U);
    assert(result.grant_token == 0U);
    assert(!wallpaper_transfer_service_status_published(
        &fixture.service, result.grant_token,
        repeated_published.transfer_id,
        repeated_published.next_offset));

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[2], 18U);
    assert_data_accepted_without_status(result);
    assert(fixture.storage.append_calls == 3U);

    const wallpaper_transfer_result_t partial_result =
        wallpaper_transfer_service_query(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            WALLPAPER_PROTOCOL_VERSION_V1, 19U);
    const wallpaper_status_frame_t partial =
        require_status(partial_result);
    assert(partial.opcode == WALLPAPER_OP_PROGRESS);
    assert(partial.next_offset == 3U);
    assert(partial.logical_window == 2U);
    assert(partial_result.grant_token != 0U);

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[2], 20U);
    const wallpaper_status_frame_t repeated_query =
        require_data_status(result);
    assert(repeated_query.opcode == WALLPAPER_OP_PROGRESS);
    assert(repeated_query.next_offset == 3U);
    assert(result.grant_token == partial_result.grant_token);

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[3], 21U);
    assert_error(
        require_data_status(result), TEST_TRANSFER_ID,
        WALLPAPER_ERROR_BUSY, 3U);
    assert(fixture.storage.append_calls == 3U);

    assert(wallpaper_transfer_service_status_published(
        &fixture.service, partial_result.grant_token,
        partial.transfer_id, partial.next_offset));
    assert(!wallpaper_transfer_service_status_published(
        &fixture.service, partial_result.grant_token,
        partial.transfer_id, partial.next_offset));

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[3], 22U);
    assert_data_accepted_without_status(result);
    assert(fixture.storage.append_calls == 4U);
    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frames[4], 23U);
    boundary = require_data_status(result);
    assert(boundary.opcode == WALLPAPER_OP_PROGRESS);
    assert(boundary.next_offset == 5U);
    assert(result.grant_token != 0U);
    assert(fixture.storage.append_calls == 5U);
}

static void test_offsets_crc_and_exact_duplicate(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);

    wallpaper_data_frame_t first = data_frame(
        TEST_TRANSFER_ID, 0U, k_collision_a, sizeof(k_collision_a));
    wallpaper_transfer_result_t result =
        wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &first, 12U);
    assert_data_accepted_without_status(result);
    assert(fixture.service.next_offset == sizeof(k_collision_a));
    assert(fixture.storage.append_calls == 1U);

    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &first, 13U);
    const wallpaper_status_frame_t repeated =
        require_data_status(result);
    assert(repeated.opcode == WALLPAPER_OP_PROGRESS);
    assert(repeated.next_offset == sizeof(k_collision_a));
    assert(repeated.logical_window == fixture.service.window_credits);
    assert(result.grant_token == 0U);
    assert(fixture.service.next_offset == sizeof(k_collision_a));
    assert(fixture.storage.append_calls == 1U);
    assert(fixture.storage.read_calls != 0U);

    wallpaper_data_frame_t changed_same_crc = data_frame(
        TEST_TRANSFER_ID, 0U, k_collision_b, sizeof(k_collision_b));
    assert(changed_same_crc.crc32 == first.crc32);
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &changed_same_crc, 14U)),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_INVALID_OFFSET,
        sizeof(k_collision_a));

    wallpaper_data_frame_t wrong_crc = data_frame(
        TEST_TRANSFER_ID, sizeof(k_collision_a),
        k_collision_a, sizeof(k_collision_a));
    wrong_crc.crc32 ^= UINT32_C(0x01000000);
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &wrong_crc, 14U)),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_CHUNK_CRC_MISMATCH,
        sizeof(k_collision_a));
    assert(fixture.storage.append_calls == 1U);

    const wallpaper_data_frame_t second = data_frame(
        TEST_TRANSFER_ID, sizeof(k_collision_a),
        k_collision_b, sizeof(k_collision_b));
    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &second, 15U);
    assert_data_accepted_without_status(result);
    assert(fixture.service.next_offset ==
           sizeof(k_collision_a) + sizeof(k_collision_b));

    const wallpaper_data_frame_t old_not_last = data_frame(
        TEST_TRANSFER_ID, 0U, k_collision_a, sizeof(k_collision_a));
    const wallpaper_data_frame_t old_different_length = data_frame(
        TEST_TRANSFER_ID, 0U, k_collision_a, sizeof(k_collision_a) - 1U);
    const wallpaper_data_frame_t overlap = data_frame(
        TEST_TRANSFER_ID, 12U, k_collision_a, sizeof(k_collision_a));
    const wallpaper_data_frame_t future = data_frame(
        TEST_TRANSFER_ID, 99U, k_collision_a, sizeof(k_collision_a));
    const wallpaper_data_frame_t wrong_transfer = data_frame(
        SECOND_TRANSFER_ID, 16U, k_collision_a, sizeof(k_collision_a));
    const wallpaper_data_frame_t shapes[] = {
        old_not_last, old_different_length, overlap, future, wrong_transfer,
    };
    const wallpaper_error_code_t errors[] = {
        WALLPAPER_ERROR_INVALID_OFFSET,
        WALLPAPER_ERROR_INVALID_OFFSET,
        WALLPAPER_ERROR_INVALID_OFFSET,
        WALLPAPER_ERROR_INVALID_OFFSET,
        WALLPAPER_ERROR_TRANSFER_NOT_FOUND,
    };
    const uint32_t next_offsets[] = {
        16U, 16U, 16U, 16U, 0U,
    };
    for (size_t index = 0U; index < sizeof(shapes) / sizeof(shapes[0]);
         ++index) {
        assert_error(
            require_data_status(wallpaper_transfer_service_data(
                &fixture.service, owner_a(), &shapes[index], 16U)),
            shapes[index].transfer_id, errors[index],
            next_offsets[index]);
    }

    wallpaper_data_frame_t zero_length = {
        .version = WALLPAPER_PROTOCOL_VERSION_V1,
        .transfer_id = TEST_TRANSFER_ID,
        .offset = 16U,
        .crc32 = 0U,
        .data = {.bytes = k_collision_a, .length = 0U},
    };
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &zero_length, 16U)),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_INVALID_LENGTH, 16U);
    static const uint8_t overlong[
        WALLPAPER_TRANSFER_MAX_DATA_BYTES + 1U] = {0};
    wallpaper_data_frame_t protocol_overlong = data_frame(
        TEST_TRANSFER_ID, 16U, overlong, sizeof(overlong));
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &protocol_overlong, 16U)),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_INVALID_LENGTH, 16U);
    wallpaper_data_frame_t huge_length = {
        .version = WALLPAPER_PROTOCOL_VERSION_V1,
        .transfer_id = TEST_TRANSFER_ID,
        .offset = UINT32_MAX - 3U,
        .crc32 = 0U,
        .data = {.bytes = k_collision_a, .length = SIZE_MAX},
    };
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &huge_length, 16U)),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_INVALID_LENGTH, 16U);
    wallpaper_data_frame_t overflow = data_frame(
        TEST_TRANSFER_ID, UINT32_MAX - 3U, k_collision_a,
        sizeof(k_collision_a));
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &overflow, 16U)),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_INVALID_OFFSET, 16U);
}

static void test_disconnect_resume_boundary_timeout_and_lifecycle(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    wallpaper_transfer_service_disconnect(
        &fixture.service, owner_b(), 100U);
    assert_error(
        query_status(
            &fixture.service, owner_b(), TEST_TRANSFER_ID, 101U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_NOT_OWNER, 0U);

    wallpaper_transfer_service_disconnect(
        &fixture.service, owner_a(), 100U);
    const uint8_t byte = 0U;
    const wallpaper_data_frame_t before_resume =
        data_frame(TEST_TRANSFER_ID, 0U, &byte, 1U);
    assert_error(
        require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &before_resume, 101U)),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_BUSY, 0U);
    assert(fixture.storage.append_calls == 0U);
    const wallpaper_transfer_result_t resume_result =
        wallpaper_transfer_service_query(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V1,
        100U + WALLPAPER_RESUME_LIMIT_SECONDS);
    wallpaper_status_frame_t status = require_status(resume_result);
    assert(status.opcode == WALLPAPER_OP_PROGRESS);
    assert(status.next_offset == 0U);
    assert(fixture.storage.abort_calls == 0U);
    publish_grant(&fixture, resume_result);

    wallpaper_transfer_service_disconnect(
        &fixture.service, owner_a(), 1000U);
    status = wallpaper_transfer_service_poll(
        &fixture.service,
        1000U + WALLPAPER_RESUME_LIMIT_SECONDS + 1U);
    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_TIMEOUT, 0U);
    assert(fixture.storage.abort_calls == 1U);
    assert_error(
        query_status(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, 2000U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);
    assert(fixture.storage.abort_calls == 1U);

    begin_transfer(&fixture, SECOND_TRANSFER_ID, &begin);
    status = wallpaper_transfer_service_close(&fixture.service);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(status.transfer_id == SECOND_TRANSFER_ID);
    assert(fixture.storage.abort_calls == 2U);
    assert_error(
        begin_status(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 3000U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);

    wallpaper_transfer_service_open(&fixture.service);
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    const wallpaper_transfer_peer_t authenticated_owner = owner_a();
    assert(wallpaper_transfer_service_authentication_failed(
        &fixture.service, authenticated_owner.identity,
        authenticated_owner.identity_length, &status));
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(fixture.storage.abort_calls == 3U);

    begin_transfer(&fixture, SECOND_TRANSFER_ID, &begin);
    status = wallpaper_transfer_service_factory_reset(
        &fixture.service, 1U, 6U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(fixture.storage.abort_calls == 4U);
    wallpaper_transfer_service_open(&fixture.service);
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    status = query_status(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, 4000U);
    assert(status.repository_count == 1U);
    assert(status.repository_capacity == 6U);
}

static void test_invalid_factory_reset_snapshot_still_invalidates_staging(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);

    wallpaper_status_frame_t status =
        wallpaper_transfer_service_factory_reset(&fixture.service, 2U, 1U);
    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_INTERNAL, 0U);
    assert(status.repository_count == 1U);
    assert(status.repository_capacity == 4U);
    assert(fixture.storage.abort_calls == 1U);
    assert(!fixture.storage.live);
    assert(!fixture.service.staging_live);
    assert_error(
        query_status(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, 20U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);

    status = wallpaper_transfer_service_factory_reset(
        &fixture.service, 0U, 0U);
    assert_error(status, 0U, WALLPAPER_ERROR_INTERNAL, 0U);
    assert(fixture.storage.abort_calls == 1U);
}

static void test_caller_data_pointer_is_not_retained(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    uint8_t mutable_chunk[sizeof(k_collision_a)];
    memcpy(mutable_chunk, k_collision_a, sizeof(mutable_chunk));
    wallpaper_data_frame_t frame = data_frame(
        TEST_TRANSFER_ID, 0U, mutable_chunk, sizeof(mutable_chunk));
    wallpaper_transfer_result_t result =
        wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &frame, 11U);
    assert_data_accepted_without_status(result);
    memcpy(mutable_chunk, k_collision_b, sizeof(mutable_chunk));
    const wallpaper_data_frame_t exact_from_fresh_memory = data_frame(
        TEST_TRANSFER_ID, 0U, k_collision_a, sizeof(k_collision_a));
    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &exact_from_fresh_memory, 12U);
    const wallpaper_status_frame_t repeated =
        require_data_status(result);
    assert(repeated.opcode == WALLPAPER_OP_PROGRESS);
    assert(repeated.next_offset == sizeof(k_collision_a));
    assert(result.grant_token == 0U);
    assert(fixture.service.next_offset == sizeof(k_collision_a));
    assert(fixture.storage.append_calls == 1U);
}

static void test_repeated_disconnect_does_not_extend_deadline(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    wallpaper_transfer_service_disconnect(
        &fixture.service, owner_a(), 100U);
    wallpaper_transfer_service_disconnect(
        &fixture.service, owner_a(), 399U);
    const wallpaper_status_frame_t status =
        wallpaper_transfer_service_poll(&fixture.service, 401U);
    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_TIMEOUT, 0U);
    assert(fixture.storage.abort_calls == 1U);
}

static void test_commit_before_complete_and_sha_mismatch(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    assert_error(
        commit_transfer(&fixture, TEST_TRANSFER_ID),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_INVALID_LENGTH, 0U);
    assert(fixture.storage.sync_calls == 0U);
    assert(fixture.storage.abort_calls == 0U);

    send_complete_zero_image(&fixture, TEST_TRANSFER_ID);
    fixture.storage.staging[100U] = 1U;
    assert_error(
        commit_transfer(&fixture, TEST_TRANSFER_ID),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_IMAGE_SHA_MISMATCH,
        WALLPAPER_CANONICAL_TOTAL_LENGTH);
    assert(fixture.storage.sync_calls == 1U);
    assert(fixture.storage.commit_calls == 0U);
    assert(fixture.storage.abort_calls == 1U);
}

static void test_valid_commit_sequence_metadata_lifetime_and_publication(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    uint8_t mutable_digest[WALLPAPER_SHA256_BYTES];
    uint8_t mutable_name[] = "Mutable title";
    memcpy(mutable_digest, k_zero_digest, sizeof(mutable_digest));
    wallpaper_begin_frame_t begin = valid_begin();
    begin.sha256 = mutable_digest;
    begin.name.bytes = mutable_name;
    begin.name.length = sizeof(mutable_name) - 1U;
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    assert(memcmp(
        fixture.storage.begun_sha256,
        k_zero_digest, sizeof(k_zero_digest)) == 0);
    memset(mutable_digest, 0xa5, sizeof(mutable_digest));
    memset(mutable_name, 'X', sizeof(mutable_name) - 1U);

    send_complete_zero_image(&fixture, TEST_TRANSFER_ID);
    const wallpaper_status_frame_t status =
        commit_transfer(&fixture, TEST_TRANSFER_ID);
    assert(status.opcode == WALLPAPER_OP_COMMITTED);
    assert(status.state == WALLPAPER_STATE_COMMITTED);
    assert(status.error_code == WALLPAPER_ERROR_NONE);
    assert(status.next_offset == WALLPAPER_CANONICAL_TOTAL_LENGTH);
    assert(status.logical_window == 0U);
    assert(status.repository_count == 2U);
    assert(status.repository_capacity == 4U);
    assert(status.item_id == TEST_ITEM_ID);
    assert(fixture.storage.sync_calls == 1U);
    assert(fixture.storage.commit_calls == 1U);
    assert(fixture.storage.validate_calls == 0U);
    assert(fixture.storage.abort_calls == 0U);
    assert(fixture.storage.last_error_calls == 0U);
    assert(fixture.storage.read_calls <= 128U);
    assert(fixture.storage.cooperate_calls == fixture.storage.read_calls);
    assert(fixture.storage.maximum_read <=
           WALLPAPER_TRANSFER_VERIFY_BUFFER_BYTES);
    assert(fixture.storage.committed_metadata.transfer_id == TEST_TRANSFER_ID);
    assert(fixture.storage.committed_metadata.total_length ==
           WALLPAPER_CANONICAL_TOTAL_LENGTH);
    assert(memcmp(
        fixture.storage.committed_metadata.sha256,
        k_zero_digest, sizeof(k_zero_digest)) == 0);
    assert(fixture.storage.committed_metadata.name_length ==
           sizeof("Mutable title") - 1U);
    assert(memcmp(
        fixture.storage.committed_metadata.name,
        "Mutable title", sizeof("Mutable title") - 1U) == 0);
    assert(fixture.storage.sequence[0] == 'B');
    assert(fixture.storage.sequence[fixture.storage.sequence_length - 1U] ==
           'C');
    const char *sync = memchr(
        fixture.storage.sequence, 'S', fixture.storage.sequence_length);
    const char *read = memchr(
        fixture.storage.sequence, 'R', fixture.storage.sequence_length);
    const char *commit = memchr(
        fixture.storage.sequence, 'C', fixture.storage.sequence_length);
    assert(sync != NULL && read != NULL && commit != NULL);
    assert(sync < read && read < commit);
}

static void test_committed_status_uses_repository_truth_after_eviction(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    fixture.service.repository_count = 6U;
    fixture.service.repository_capacity = 9U;
    fixture.storage.repository_count_after_commit = 3U;
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    send_complete_zero_image(&fixture, TEST_TRANSFER_ID);
    const wallpaper_status_frame_t status =
        commit_transfer(&fixture, TEST_TRANSFER_ID);
    assert(status.opcode == WALLPAPER_OP_COMMITTED);
    assert(status.repository_count == 3U);
    assert(fixture.service.repository_count == 3U);
}

static void test_identity_scoped_authentication_loss(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_animation_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    const wallpaper_transfer_peer_t owner = owner_a();
    const wallpaper_transfer_peer_t other = owner_b();
    wallpaper_status_frame_t status;
    memset(&status, 0xa5, sizeof(status));
    wallpaper_status_frame_t unchanged = status;

    assert(!wallpaper_transfer_service_authentication_failed(
        &fixture.service, other.identity, other.identity_length, &status));
    assert(memcmp(&status, &unchanged, sizeof(status)) == 0);
    assert(fixture.service.staging_live);
    assert(fixture.storage.abort_calls == 0U);

    assert(wallpaper_transfer_service_authentication_failed(
        &fixture.service, owner.identity, owner.identity_length, &status));
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(status.transfer_id == TEST_TRANSFER_ID);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(!fixture.service.staging_live);
    assert(fixture.storage.abort_calls == 1U);

    unchanged = status;
    assert(!wallpaper_transfer_service_authentication_failed(
        &fixture.service, owner.identity, owner.identity_length, &status));
    assert(memcmp(&status, &unchanged, sizeof(status)) == 0);
    assert(fixture.storage.abort_calls == 1U);

    begin_transfer(&fixture, SECOND_TRANSFER_ID, &begin);
    wallpaper_transfer_service_disconnect(
        &fixture.service, owner, 100U);
    const uint64_t disconnected_at =
        fixture.service.disconnected_at_seconds;
    unchanged = status;
    assert(!wallpaper_transfer_service_authentication_failed(
        &fixture.service, other.identity, other.identity_length, &status));
    assert(memcmp(&status, &unchanged, sizeof(status)) == 0);
    assert(fixture.service.staging_live);
    assert(fixture.service.disconnected);
    assert(fixture.service.disconnected_at_seconds == disconnected_at);
    assert(fixture.storage.abort_calls == 1U);
    assert(wallpaper_transfer_service_authentication_failed(
        &fixture.service, owner.identity, owner.identity_length, &status));
    assert(fixture.storage.abort_calls == 2U);
}

static void test_begin_error_status_uses_repository_truth_after_eviction(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    fixture.service.repository_count = 6U;
    fixture.service.repository_capacity = 9U;
    fixture.storage.repository_count_truth = 3U;
    fixture.storage.fail_phase = FAKE_FAIL_BEGIN;
    fixture.storage.failure = WALLPAPER_TRANSFER_STORAGE_FULL;
    wallpaper_begin_frame_t begin = valid_begin();
    const wallpaper_status_frame_t status = begin_status(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 0U);
    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_FLASH_FULL, 0U);
    assert(status.repository_count == 3U);
    assert(fixture.service.repository_count == 3U);
}

static void test_v2_validation_status_and_playback_gate(void)
{
    static fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t animation = valid_animation_begin();

    wallpaper_transfer_service_set_playback_active(&fixture.service, true);
    wallpaper_transfer_result_t result = wallpaper_transfer_service_begin(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, &animation, 10U);
    wallpaper_status_frame_t status = require_status(result);
    assert_error(status, TEST_TRANSFER_ID, WALLPAPER_ERROR_BUSY, 0U);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(fixture.storage.begin_calls == 0U);
    assert(!fixture.service.staging_live);

    wallpaper_transfer_service_set_playback_active(&fixture.service, false);
    begin_transfer(&fixture, TEST_TRANSFER_ID, &animation);
    const uint16_t credits_before_wrong_query =
        fixture.service.window_credits;
    const uint64_t token_before_wrong_query =
        fixture.service.pending_grant_token;
    status = require_status(query_version(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V1, 11U));
    assert_error(
        status, TEST_TRANSFER_ID,
        WALLPAPER_ERROR_UNSUPPORTED_VERSION, 0U);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(fixture.service.window_credits == credits_before_wrong_query);
    assert(fixture.service.pending_grant_token == token_before_wrong_query);
    assert(fixture.service.staging_live);
    result = wallpaper_transfer_service_query(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V2, 11U);
    status = require_status(result);
    assert(status.opcode == WALLPAPER_OP_PROGRESS);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    publish_grant(&fixture, result);

    const uint8_t zeros[8] = {0};
    wallpaper_data_frame_t frame = data_frame(
        TEST_TRANSFER_ID, 0U, zeros, sizeof(zeros));
    frame.version = WALLPAPER_PROTOCOL_VERSION_V2;
    assert_data_accepted_without_status(wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frame, 12U));
    result = wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &frame, 13U);
    status = require_data_status(result);
    assert(status.opcode == WALLPAPER_OP_PROGRESS);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(fixture.storage.append_calls == 1U);

    wallpaper_transfer_service_disconnect(
        &fixture.service, owner_a(), 100U);
    wallpaper_transfer_service_set_playback_active(&fixture.service, true);
    result = wallpaper_transfer_service_query(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V2,
        100U + WALLPAPER_RESUME_LIMIT_SECONDS);
    status = require_status(result);
    assert(status.opcode == WALLPAPER_OP_PROGRESS);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(!fixture.service.disconnected);
    publish_grant(&fixture, result);

    send_complete_zero_animation(&fixture, TEST_TRANSFER_ID);
    status = commit_transfer(&fixture, TEST_TRANSFER_ID);
    assert(status.opcode == WALLPAPER_OP_COMMITTED);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(fixture.storage.validate_calls == 1U);
    assert(fixture.storage.commit_calls == 1U);

    const wallpaper_media_validation_result_t validation_results[] = {
        WALLPAPER_MEDIA_INVALID,
        WALLPAPER_MEDIA_RESOURCE_LIMIT,
        WALLPAPER_MEDIA_IO,
        WALLPAPER_MEDIA_INTERNAL,
    };
    const wallpaper_error_code_t validation_errors[] = {
        WALLPAPER_ERROR_INVALID_ANIMATION,
        WALLPAPER_ERROR_RESOURCE_LIMIT,
        WALLPAPER_ERROR_FLASH_IO,
        WALLPAPER_ERROR_INTERNAL,
    };
    for (size_t index = 0U;
         index < sizeof(validation_results) / sizeof(validation_results[0]);
         ++index) {
        static fixture_t failing;
        initialize_fixture(&failing);
        failing.storage.validation_result = validation_results[index];
        begin_transfer(&failing, TEST_TRANSFER_ID, &animation);
        frame = data_frame(TEST_TRANSFER_ID, 0U, zeros, sizeof(zeros));
        frame.version = WALLPAPER_PROTOCOL_VERSION_V2;
        assert_data_accepted_without_status(wallpaper_transfer_service_data(
            &failing.service, owner_a(), &frame, 12U));
        send_complete_zero_animation(&failing, TEST_TRANSFER_ID);
        status = commit_transfer(&failing, TEST_TRANSFER_ID);
        assert_error(
            status, TEST_TRANSFER_ID, validation_errors[index],
            TEST_ANIMATION_TOTAL_LENGTH);
        assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
        assert(failing.storage.validate_calls == 1U);
        assert(failing.storage.commit_calls == 0U);
        assert(failing.storage.abort_calls == 1U);
        assert(failing.service.repository_count == 1U);
    }

    static fixture_t mismatch;
    initialize_fixture(&mismatch);
    status = require_status(query_version(
        &mismatch.service, owner_a(), 0U,
        WALLPAPER_PROTOCOL_VERSION_V2, 9U));
    assert(status.opcode == WALLPAPER_OP_READY);
    assert(status.transfer_id == 0U);
    animation.total_length = TEST_ANIMATION_TOTAL_LENGTH - 1U;
    assert_error(begin_status(
        &mismatch.service, owner_a(), TEST_TRANSFER_ID, &animation, 10U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_INVALID_ANIMATION, 0U);
    assert(mismatch.storage.begin_calls == 0U);

    animation = valid_animation_begin();
    animation.package_version = 1U;
    assert_error(begin_status(
        &mismatch.service, owner_a(), TEST_TRANSFER_ID, &animation, 10U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_INVALID_ANIMATION, 0U);
    assert(mismatch.storage.begin_calls == 0U);

    static fixture_t aborting;
    initialize_fixture(&aborting);
    animation = valid_animation_begin();
    begin_transfer(&aborting, TEST_TRANSFER_ID, &animation);
    wallpaper_transfer_service_set_playback_active(&aborting.service, true);
    status = wallpaper_transfer_service_abort(
        &aborting.service, owner_a(), TEST_TRANSFER_ID,
        aborting.service.negotiated_protocol_version, 15U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);

    static fixture_t terminal;
    initialize_fixture(&terminal);
    begin_transfer(&terminal, TEST_TRANSFER_ID, &animation);
    status = wallpaper_transfer_service_close(&terminal.service);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);

    wallpaper_transfer_service_open(&terminal.service);
    begin_transfer(&terminal, TEST_TRANSFER_ID, &animation);
    const wallpaper_transfer_peer_t terminal_owner = owner_a();
    assert(wallpaper_transfer_service_authentication_failed(
        &terminal.service, terminal_owner.identity,
        terminal_owner.identity_length, &status));
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);

    begin_transfer(&terminal, TEST_TRANSFER_ID, &animation);
    status = wallpaper_transfer_service_factory_reset(
        &terminal.service, 1U, 4U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);

    static fixture_t missing_validator;
    initialize_fixture(&missing_validator);
    missing_validator.service.media_validator.validate_media = NULL;
    begin_transfer(&missing_validator, TEST_TRANSFER_ID, &animation);
    frame = data_frame(TEST_TRANSFER_ID, 0U, zeros, sizeof(zeros));
    frame.version = WALLPAPER_PROTOCOL_VERSION_V2;
    assert_data_accepted_without_status(wallpaper_transfer_service_data(
        &missing_validator.service, owner_a(), &frame, 12U));
    send_complete_zero_animation(&missing_validator, TEST_TRANSFER_ID);
    status = commit_transfer(&missing_validator, TEST_TRANSFER_ID);
    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_INTERNAL,
        TEST_ANIMATION_TOTAL_LENGTH);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(missing_validator.storage.commit_calls == 0U);
    assert(missing_validator.storage.abort_calls == 1U);
    assert(missing_validator.service.repository_count == 1U);

    static fixture_t static_without_validator;
    initialize_fixture(&static_without_validator);
    static_without_validator.service.media_validator.validate_media = NULL;
    wallpaper_begin_frame_t static_begin = valid_begin();
    begin_transfer(
        &static_without_validator, TEST_TRANSFER_ID, &static_begin);
    send_complete_zero_image(&static_without_validator, TEST_TRANSFER_ID);
    status = commit_transfer(&static_without_validator, TEST_TRANSFER_ID);
    assert(status.opcode == WALLPAPER_OP_COMMITTED);
    assert(status.version == WALLPAPER_PROTOCOL_VERSION_V1);
    assert(static_without_validator.storage.validate_calls == 0U);
}

static bool test_animation_item(void *ctx, uint32_t item_id)
{
    const uint32_t expected = *(const uint32_t *)ctx;
    return item_id == expected;
}

static void test_worker_playback_seam_preserves_staging(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    const uint32_t animation_id = 77U;
    wallpaper_io_playback_gate_t gate;

    assert(wallpaper_io_playback_start(
        &fixture.service, test_animation_item, (void *)&animation_id,
        animation_id, 41U, &gate));
    assert(gate.allowed);
    assert(gate.item_id == animation_id);
    assert(gate.request_sequence == 41U);
    wallpaper_io_playback_gate_delivery_complete(
        &fixture.service, &gate, false);
    assert(!fixture.service.playback_active);

    assert(wallpaper_io_playback_start(
        &fixture.service, test_animation_item, (void *)&animation_id,
        animation_id, 41U, &gate));
    wallpaper_io_playback_gate_delivery_complete(
        &fixture.service, &gate, true);
    assert(fixture.service.playback_active);
    wallpaper_begin_frame_t begin = valid_animation_begin();
    assert_error(begin_status(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 1U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_BUSY, 0U);

    wallpaper_io_playback_stop(&fixture.service);
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    assert(fixture.service.staging_live);
    assert(wallpaper_io_playback_start(
        &fixture.service, test_animation_item, (void *)&animation_id,
        animation_id, 42U, &gate));
    assert(!gate.allowed);
    assert(fixture.service.staging_live);
    assert(require_status(wallpaper_transfer_service_query(
               &fixture.service, owner_a(), TEST_TRANSFER_ID,
               WALLPAPER_PROTOCOL_VERSION_V2, 2U))
               .opcode == WALLPAPER_OP_PROGRESS);
    assert(wallpaper_transfer_service_abort(
               &fixture.service, owner_a(), TEST_TRANSFER_ID,
               fixture.service.negotiated_protocol_version, 3U)
               .opcode == WALLPAPER_OP_ABORTED);

    wallpaper_transfer_service_set_playback_active(&fixture.service, true);
    wallpaper_io_playback_stop(&fixture.service);
    assert(!fixture.service.playback_active);
    wallpaper_transfer_service_set_playback_active(&fixture.service, true);
    wallpaper_io_playback_close(&fixture.service);
    assert(fixture.service.playback_active);
    wallpaper_io_playback_radio_stop(&fixture.service);
    assert(fixture.service.playback_active);
    wallpaper_io_playback_session_replace(&fixture.service);
    assert(fixture.service.playback_active);
    wallpaper_io_playback_teardown(&fixture.service);
    assert(!fixture.service.playback_active);
}

static void test_upload_storage_gate_never_blocks_catalog_or_playback(void)
{
    assert(wallpaper_io_storage_gate_allows(
        WALLPAPER_IO_STORAGE_SCOPE_CATALOG, false));
    assert(wallpaper_io_storage_gate_allows(
        WALLPAPER_IO_STORAGE_SCOPE_PLAYBACK, false));
    assert(!wallpaper_io_storage_gate_allows(
        WALLPAPER_IO_STORAGE_SCOPE_UPLOAD, false));
    assert(wallpaper_io_storage_gate_allows(
        WALLPAPER_IO_STORAGE_SCOPE_UPLOAD, true));

    assert(!wallpaper_io_conservative_upload_capacity(
        UINT64_C(7077888), UINT64_C(3103990), UINT64_C(3182572)));
    assert(wallpaper_io_conservative_upload_capacity(
        UINT64_C(7077888), UINT64_C(1000000), UINT64_C(3182572)));
    assert(!wallpaper_io_conservative_upload_capacity(
        UINT64_C(100), UINT64_C(76), UINT64_C(1)));
}

static void test_worker_progress_uses_staging_total_length(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    const wallpaper_status_frame_t receiving = {
        .state = WALLPAPER_STATE_RECEIVING,
    };
    const wallpaper_status_frame_t verifying = {
        .state = WALLPAPER_STATE_VERIFYING,
    };
    const wallpaper_status_frame_t idle = {
        .state = WALLPAPER_STATE_IDLE,
    };
    fixture.service.staging_live = true;
    fixture.service.metadata.total_length = UINT32_C(3145728);
    assert(wallpaper_io_transfer_total_bytes(
               &fixture.service, &receiving) == UINT32_C(3145728));
    assert(wallpaper_io_transfer_total_bytes(
               &fixture.service, &verifying) == UINT32_C(3145728));
    assert(wallpaper_io_transfer_total_bytes(
               &fixture.service, &idle) == 0U);
    fixture.service.staging_live = false;
    assert(wallpaper_io_transfer_total_bytes(
               &fixture.service, &receiving) == 0U);
}

typedef struct {
    unsigned allocations;
    unsigned releases;
    size_t allocation_sizes[1];
    bool allocation_psram[1];
    unsigned fail_allocation;
    wallpaper_animation_status_t status;
    uint16_t validated_frame_count;
    uint16_t header_frame_count;
    unsigned reads;
    uint32_t read_offsets[4];
    size_t read_lengths[4];
} worker_validator_spy_t;

static void *worker_test_allocate(
    void *ctx, size_t bytes, bool psram)
{
    worker_validator_spy_t *spy = ctx;
    assert(spy->allocations < 1U);
    spy->allocation_sizes[spy->allocations] = bytes;
    spy->allocation_psram[spy->allocations] = psram;
    ++spy->allocations;
    return spy->fail_allocation == spy->allocations ? NULL : malloc(bytes);
}

static void worker_test_release(void *ctx, void *memory, bool psram)
{
    worker_validator_spy_t *spy = ctx;
    (void)psram;
    ++spy->releases;
    free(memory);
}

static size_t worker_test_read(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    worker_validator_spy_t *spy = ctx;
    if (spy->reads < 4U) {
        spy->read_offsets[spy->reads] = offset;
        spy->read_lengths[spy->reads] = length;
    }
    ++spy->reads;
    memset(bytes, 0, length);
    uint8_t header[64] = {0};
    memcpy(header, "EEPA", 4U);
    header[4] = WALLPAPER_ANIMATION_PACKAGE_VERSION;
    header[5] = WALLPAPER_PIXEL_FORMAT_RGB565_LE;
    header[8] = 0xd2U;
    header[9] = 0x01U;
    header[10] = 0xd2U;
    header[11] = 0x01U;
    header[12] = (uint8_t)spy->header_frame_count;
    header[14] = 16U;
    header[16] = 200U;
    header[20] = 64U;
    const uint32_t payload_offset =
        UINT32_C(64) + (uint32_t)spy->header_frame_count * UINT32_C(16);
    const uint32_t total_length =
        payload_offset + (uint32_t)spy->header_frame_count *
                             WALLPAPER_CANONICAL_TOTAL_LENGTH;
    header[24] = (uint8_t)payload_offset;
    header[25] = (uint8_t)(payload_offset >> 8);
    header[26] = (uint8_t)(payload_offset >> 16);
    header[27] = (uint8_t)(payload_offset >> 24);
    header[28] = (uint8_t)total_length;
    header[29] = (uint8_t)(total_length >> 8);
    header[30] = (uint8_t)(total_length >> 16);
    header[31] = (uint8_t)(total_length >> 24);
    header[32] = 0x88U;
    header[33] = 0xa0U;
    header[34] = 0x06U;
    const uint32_t header_crc = crc32_ieee(header, 36U);
    header[36] = (uint8_t)header_crc;
    header[37] = (uint8_t)(header_crc >> 8);
    header[38] = (uint8_t)(header_crc >> 16);
    header[39] = (uint8_t)(header_crc >> 24);
    if (offset < sizeof(header)) {
        size_t header_length = sizeof(header) - offset;
        if (header_length > length) {
            header_length = length;
        }
        memcpy(bytes, header + offset, header_length);
    }
    return length;
}

static wallpaper_animation_status_t worker_test_validate(
    const wallpaper_animation_source_t *source, uint8_t *frame,
    size_t frame_length,
    uint16_t *validated_frame_count)
{
    worker_validator_spy_t *spy = source->ctx;
    assert(frame != NULL && frame_length == WALLPAPER_ANIMATION_FRAME_BYTES);
    uint8_t byte;
    assert(source->read_at(source->ctx, 0U, &byte, sizeof(byte)) == 1U);
    *validated_frame_count = spy->validated_frame_count;
    return spy->status;
}

static void test_worker_validator_seam_budgets_maps_and_releases(void)
{
    wallpaper_commit_metadata_t metadata = {
        .media_kind = WALLPAPER_PROTOCOL_MEDIA_ANIMATION,
        .total_length = TEST_ANIMATION_TOTAL_LENGTH,
        .frame_count = 2U,
        .package_version = WALLPAPER_ANIMATION_PACKAGE_VERSION,
        .total_duration_ticks = 200U,
    };
    worker_validator_spy_t spy = {
        .status = WALLPAPER_ANIMATION_OK,
        .validated_frame_count = 2U,
        .header_frame_count = 2U,
    };
    const wallpaper_animation_source_t source = {
        .read_at = worker_test_read,
        .ctx = &spy,
        .length = TEST_ANIMATION_TOTAL_LENGTH,
    };
    assert(wallpaper_io_validate_animation(
               &metadata, &source, worker_test_allocate,
               worker_test_release, &spy, worker_test_validate) ==
           WALLPAPER_MEDIA_VALID);
    assert(spy.allocations == 1U && spy.releases == 1U);
    assert(spy.allocation_sizes[0] == 434312U &&
           spy.allocation_psram[0]);
    assert(spy.reads == 2U);

    memset(&spy, 0, sizeof(spy));
    spy.status = WALLPAPER_ANIMATION_OK;
    spy.validated_frame_count = 2U;
    spy.header_frame_count = 2U;
    metadata.total_duration_ticks = 201U;
    assert(wallpaper_io_validate_animation(
               &metadata, &source, worker_test_allocate,
               worker_test_release, &spy, worker_test_validate) ==
           WALLPAPER_MEDIA_INVALID);
    assert(spy.allocations == 1U && spy.releases == 1U);
    metadata.total_duration_ticks = 200U;

    memset(&spy, 0, sizeof(spy));
    spy.status = WALLPAPER_ANIMATION_OK;
    spy.validated_frame_count = 2U;
    spy.header_frame_count = 2U;
    metadata.package_version = 1U;
    assert(wallpaper_io_validate_animation(
               &metadata, &source, worker_test_allocate,
               worker_test_release, &spy, worker_test_validate) ==
           WALLPAPER_MEDIA_INVALID);
    assert(spy.allocations == 1U && spy.releases == 1U);
    metadata.package_version = WALLPAPER_ANIMATION_PACKAGE_VERSION;

    memset(&spy, 0, sizeof(spy));
    spy.status = WALLPAPER_ANIMATION_OK;
    spy.validated_frame_count = 2U;
    spy.header_frame_count = 2U;
    metadata.total_length = TEST_ANIMATION_TOTAL_LENGTH - 1U;
    assert(wallpaper_io_validate_animation(
               &metadata, &source, worker_test_allocate,
               worker_test_release, &spy, worker_test_validate) ==
           WALLPAPER_MEDIA_INVALID);
    assert(spy.allocations == 1U && spy.releases == 1U);
    metadata.total_length = TEST_ANIMATION_TOTAL_LENGTH;

    memset(&spy, 0, sizeof(spy));
    spy.status = WALLPAPER_ANIMATION_OK;
    spy.validated_frame_count = 1U;
    spy.header_frame_count = 2U;
    assert(wallpaper_io_validate_animation(
               &metadata, &source, worker_test_allocate,
               worker_test_release, &spy, worker_test_validate) ==
           WALLPAPER_MEDIA_INVALID);
    assert(spy.allocations == 1U && spy.releases == 1U);

    memset(&spy, 0, sizeof(spy));
    spy.status = WALLPAPER_ANIMATION_OK;
    spy.validated_frame_count = 2U;
    spy.header_frame_count = 3U;
    const wallpaper_animation_source_t header_frame_mismatch_source = {
        .read_at = worker_test_read,
        .ctx = &spy,
        .length = UINT32_C(64) + UINT32_C(3) * UINT32_C(16) +
                  UINT32_C(3) * WALLPAPER_CANONICAL_TOTAL_LENGTH,
    };
    assert(wallpaper_io_validate_animation(
               &metadata, &header_frame_mismatch_source,
               worker_test_allocate, worker_test_release, &spy,
               worker_test_validate) == WALLPAPER_MEDIA_INVALID);
    assert(spy.validated_frame_count == 2U);
    assert(spy.allocations == 1U && spy.releases == 1U);

    const wallpaper_animation_status_t statuses[] = {
        WALLPAPER_ANIMATION_HEADER_INVALID,
        WALLPAPER_ANIMATION_READ_FAILED,
        WALLPAPER_ANIMATION_INVALID_ARGUMENT,
    };
    const wallpaper_media_validation_result_t expected[] = {
        WALLPAPER_MEDIA_INVALID,
        WALLPAPER_MEDIA_IO,
        WALLPAPER_MEDIA_INTERNAL,
    };
    for (size_t index = 0U; index < 3U; ++index) {
        memset(&spy, 0, sizeof(spy));
        spy.status = statuses[index];
        assert(wallpaper_io_validate_animation(
                   &metadata, &source, worker_test_allocate,
                   worker_test_release, &spy, worker_test_validate) ==
               expected[index]);
        assert(spy.allocations == 1U && spy.releases == 1U);
    }
    memset(&spy, 0, sizeof(spy));
    spy.fail_allocation = 1U;
    assert(wallpaper_io_validate_animation(
               &metadata, &source, worker_test_allocate,
               worker_test_release, &spy, worker_test_validate) ==
           WALLPAPER_MEDIA_RESOURCE_LIMIT);
    assert(spy.releases == 0U);
}

typedef struct {
    unsigned static_commits;
    unsigned media_commits;
    wallpaper_repository_media_t media;
} worker_commit_spy_t;

static bool worker_commit_static(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    uint32_t *item_id)
{
    worker_commit_spy_t *spy = ctx;
    ++spy->static_commits;
    assert(metadata->media_kind == WALLPAPER_PROTOCOL_MEDIA_STATIC);
    *item_id = 1U;
    return true;
}

static bool worker_commit_media(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    const wallpaper_repository_media_t *media, uint32_t *item_id)
{
    worker_commit_spy_t *spy = ctx;
    ++spy->media_commits;
    assert(metadata->media_kind == WALLPAPER_PROTOCOL_MEDIA_ANIMATION);
    spy->media = *media;
    *item_id = 2U;
    return true;
}

static void test_worker_commit_seam_routes_v1_and_verified_v2_media(void)
{
    wallpaper_commit_metadata_t metadata = {
        .media_kind = WALLPAPER_PROTOCOL_MEDIA_STATIC,
        .total_length = WALLPAPER_CANONICAL_TOTAL_LENGTH,
    };
    worker_commit_spy_t spy = {0};
    uint32_t item_id = 0U;
    assert(wallpaper_io_commit_verified_media(
        &metadata, &spy, worker_commit_static, worker_commit_media,
        &item_id));
    assert(spy.static_commits == 1U && spy.media_commits == 0U);
    metadata.media_kind = WALLPAPER_PROTOCOL_MEDIA_ANIMATION;
    metadata.package_version = WALLPAPER_ANIMATION_PACKAGE_VERSION;
    metadata.frame_count = 2U;
    metadata.total_duration_ticks = 200U;
    assert(wallpaper_io_commit_verified_media(
        &metadata, &spy, worker_commit_static, worker_commit_media,
        &item_id));
    assert(spy.static_commits == 1U && spy.media_commits == 1U);
    assert(spy.media.kind == WALLPAPER_MEDIA_ANIMATION);
    assert(spy.media.package_version == WALLPAPER_ANIMATION_PACKAGE_VERSION);
    assert(spy.media.frame_count == 2U && spy.media.duration_ticks == 200U);
}

static void test_successful_commit_with_zero_item_id_is_not_published(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    fixture.storage.item_id = 0U;
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    send_complete_zero_image(&fixture, TEST_TRANSFER_ID);

    const wallpaper_status_frame_t status =
        commit_transfer(&fixture, TEST_TRANSFER_ID);
    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_INTERNAL,
        WALLPAPER_CANONICAL_TOTAL_LENGTH);
    assert(status.repository_count == 1U);
    assert(status.repository_capacity == 4U);
    assert(fixture.storage.commit_calls == 1U);
    assert(fixture.storage.abort_calls == 0U);
    assert(fixture.storage.last_error_calls == 0U);
    assert(!fixture.storage.live);
    assert(!fixture.service.staging_live);
    assert_error(
        query_status(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, 31U),
        TEST_TRANSFER_ID, WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);
}

static wallpaper_status_frame_t run_failure(
    fake_fail_phase_t phase,
    wallpaper_transfer_storage_error_t failure)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    fixture.storage.fail_phase = phase;
    fixture.storage.failure = failure;
    wallpaper_begin_frame_t begin = valid_begin();
    const wallpaper_transfer_result_t begin_result =
        wallpaper_transfer_service_begin(
        &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 0U);
    wallpaper_status_frame_t status = require_status(begin_result);
    if (phase == FAKE_FAIL_BEGIN) {
        assert(fixture.storage.abort_calls == 0U);
        assert(fixture.storage.last_error_calls == 1U);
        return status;
    }

    assert(status.opcode == WALLPAPER_OP_ACCEPTED);
    publish_grant(&fixture, begin_result);
    if (phase == FAKE_FAIL_APPEND) {
        const uint8_t byte = 0U;
        const wallpaper_data_frame_t frame =
            data_frame(TEST_TRANSFER_ID, 0U, &byte, 1U);
        status = require_data_status(wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &frame, 1U));
    } else {
        fixture.storage.fail_phase = FAKE_FAIL_NONE;
        send_complete_zero_image(&fixture, TEST_TRANSFER_ID);
        fixture.storage.fail_phase = phase;
        status = commit_transfer(&fixture, TEST_TRANSFER_ID);
    }
    assert(fixture.storage.last_error_calls == 1U);
    if (phase == FAKE_FAIL_COMMIT) {
        assert(fixture.storage.abort_calls == 0U);
        assert(fixture.storage.live);
        assert(!fixture.service.staging_live);
        assert(!fixture.service.cleanup_pending);
    } else {
        assert(fixture.storage.abort_calls == 1U);
        assert(!fixture.storage.live);
    }
    return status;
}

static void test_storage_failure_mapping_at_every_phase(void)
{
    const fake_fail_phase_t phases[] = {
        FAKE_FAIL_BEGIN,
        FAKE_FAIL_APPEND,
        FAKE_FAIL_SYNC,
        FAKE_FAIL_READ,
        FAKE_FAIL_COMMIT,
    };
    const wallpaper_transfer_storage_error_t failures[] = {
        WALLPAPER_TRANSFER_STORAGE_FULL,
        WALLPAPER_TRANSFER_STORAGE_IO,
    };
    for (size_t phase = 0U; phase < sizeof(phases) / sizeof(phases[0]);
         ++phase) {
        for (size_t failure = 0U;
             failure < sizeof(failures) / sizeof(failures[0]); ++failure) {
            const wallpaper_status_frame_t status =
                run_failure(phases[phase], failures[failure]);
            assert_error(
                status, TEST_TRANSFER_ID,
                failures[failure] == WALLPAPER_TRANSFER_STORAGE_FULL
                    ? WALLPAPER_ERROR_FLASH_FULL
                    : WALLPAPER_ERROR_FLASH_IO,
                phases[phase] == FAKE_FAIL_BEGIN ||
                        phases[phase] == FAKE_FAIL_APPEND
                    ? 0U
                    : WALLPAPER_CANONICAL_TOTAL_LENGTH);
        }
    }

    const wallpaper_status_frame_t unknown =
        run_failure(FAKE_FAIL_BEGIN,
                    (wallpaper_transfer_storage_error_t)UINT8_MAX);
    assert_error(
        unknown, TEST_TRANSFER_ID, WALLPAPER_ERROR_INTERNAL, 0U);
}

static void test_sized_read_short_and_overrun_results_fail_safely(void)
{
    const fake_fail_phase_t phases[] = {
        FAKE_FAIL_READ_SHORT,
        FAKE_FAIL_READ_OVERRUN,
    };
    const wallpaper_error_code_t errors[] = {
        WALLPAPER_ERROR_FLASH_IO,
        WALLPAPER_ERROR_INTERNAL,
    };
    for (size_t index = 0U;
         index < sizeof(phases) / sizeof(phases[0]); ++index) {
        fixture_t fixture;
        initialize_fixture(&fixture);
        wallpaper_begin_frame_t begin = valid_begin();
        begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
        send_complete_zero_image(&fixture, TEST_TRANSFER_ID);
        fixture.storage.fail_phase = phases[index];
        fixture.storage.failure = WALLPAPER_TRANSFER_STORAGE_FULL;

        const wallpaper_status_frame_t status =
            commit_transfer(&fixture, TEST_TRANSFER_ID);
        assert_error(
            status, TEST_TRANSFER_ID, errors[index],
            WALLPAPER_CANONICAL_TOTAL_LENGTH);
        assert(fixture.storage.read_calls == 1U);
        assert(fixture.storage.last_error_calls == 0U);
        assert(fixture.storage.abort_calls == 1U);
        assert(!fixture.service.staging_live);
    }
}

static void test_committed_item_survives_later_transfer_errors(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    send_complete_zero_image(&fixture, TEST_TRANSFER_ID);
    wallpaper_status_frame_t status =
        commit_transfer(&fixture, TEST_TRANSFER_ID);
    assert(status.opcode == WALLPAPER_OP_COMMITTED);
    assert(status.repository_count == 2U);
    status = wallpaper_transfer_service_close(&fixture.service);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(fixture.storage.abort_calls == 0U);
    wallpaper_transfer_service_open(&fixture.service);

    begin_transfer(&fixture, SECOND_TRANSFER_ID, &begin);
    const uint8_t byte = 0U;
    wallpaper_data_frame_t invalid =
        data_frame(SECOND_TRANSFER_ID, 0U, &byte, 1U);
    invalid.crc32 ^= 1U;
    status = require_data_status(wallpaper_transfer_service_data(
        &fixture.service, owner_a(), &invalid, 100U));
    assert_error(
        status, SECOND_TRANSFER_ID,
        WALLPAPER_ERROR_CHUNK_CRC_MISMATCH, 0U);
    assert(status.repository_count == 2U);
    assert(fixture.storage.abort_calls == 0U);
    status = wallpaper_transfer_service_abort(
        &fixture.service, owner_a(), SECOND_TRANSFER_ID,
        fixture.service.negotiated_protocol_version, 101U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(status.repository_count == 2U);
    assert(fixture.storage.abort_calls == 1U);
}

static void test_staging_only_abort_preserves_open_playback_and_repository(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_transfer_service_open(&fixture.service);

    wallpaper_begin_frame_t begin = valid_begin();
    const wallpaper_transfer_result_t accepted =
        wallpaper_transfer_service_begin(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 10U);
    assert(accepted.status_ready);
    assert(accepted.status.opcode == WALLPAPER_OP_ACCEPTED);
    assert(accepted.grant_token != 0U);
    wallpaper_transfer_service_set_playback_active(&fixture.service, true);
    const uint16_t repository_count = fixture.service.repository_count;
    const uint16_t repository_capacity = fixture.service.repository_capacity;
    assert(fixture.service.staging_live);
    assert(fixture.service.grant_pending);
    assert(fixture.service.pending_grant_token != 0U);
    assert(fixture.service.repository_count == repository_count);
    assert(fixture.service.repository_capacity == repository_capacity);

    assert(wallpaper_transfer_service_abort_staging_only(
        &fixture.service));

    assert(fixture.storage.abort_calls == 1U);
    assert(!fixture.storage.live);
    assert(!fixture.service.staging_live);
    assert(!fixture.service.grant_pending);
    assert(fixture.service.pending_grant_token == 0U);
    assert(fixture.service.transfer_id == 0U);
    assert(fixture.service.next_offset == 0U);
    assert(fixture.service.owner_identity_length == 0U);
    assert(fixture.service.metadata.total_length == 0U);
    assert(fixture.service.wallpaper_open);
    assert(fixture.service.playback_active);
    assert(fixture.service.repository_count == repository_count);
    assert(fixture.service.repository_capacity == repository_capacity);

    assert(wallpaper_transfer_service_abort_staging_only(
        &fixture.service));
    assert(fixture.storage.abort_calls == 2U);
    assert(fixture.service.wallpaper_open);
    assert(fixture.service.playback_active);
    assert(fixture.service.repository_count == repository_count);
    assert(fixture.service.repository_capacity == repository_capacity);
}

static void test_catalog_invalidation_latch_coalesces_until_delivery(void)
{
    wallpaper_io_catalog_invalidation_t invalidation = {0};
    assert(!wallpaper_io_catalog_invalidation_pending(&invalidation));

    wallpaper_io_catalog_invalidation_latch(
        &invalidation,
        WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION, 7U);
    assert(wallpaper_io_catalog_invalidation_pending(&invalidation));
    assert(invalidation.reason ==
           WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION);
    assert(invalidation.catalog_revision == 7U);
    wallpaper_io_catalog_commit_delivery_complete(
        &invalidation, 7U, true);
    assert(!wallpaper_io_catalog_invalidation_pending(&invalidation));

    wallpaper_io_catalog_invalidation_latch(
        &invalidation,
        WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION, 7U);

    wallpaper_io_catalog_invalidation_latch(
        &invalidation,
        WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION, 9U);
    assert(invalidation.catalog_revision == 9U);
    wallpaper_io_catalog_commit_delivery_complete(
        &invalidation, 12U, false);
    assert(invalidation.reason ==
           WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT);
    assert(invalidation.catalog_revision == 12U);
    wallpaper_io_catalog_invalidation_latch(
        &invalidation,
        WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET, 10U);
    wallpaper_io_catalog_invalidation_latch(
        &invalidation,
        WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION, 11U);
    assert(invalidation.reason ==
           WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET);
    assert(invalidation.catalog_revision == 10U);

    wallpaper_io_catalog_invalidation_delivered(&invalidation);
    assert(!wallpaper_io_catalog_invalidation_pending(&invalidation));

    wallpaper_io_catalog_commit_delivery_complete(
        &invalidation, 13U, true);
    assert(!wallpaper_io_catalog_invalidation_pending(&invalidation));

    wallpaper_io_catalog_commit_delivery_complete(
        &invalidation, 14U, false);
    assert(wallpaper_io_catalog_invalidation_pending(&invalidation));
    wallpaper_io_catalog_commit_delivery_complete(
        &invalidation, 14U, true);
    assert(!wallpaper_io_catalog_invalidation_pending(&invalidation));

    wallpaper_io_catalog_invalidation_latch(
        &invalidation,
        WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION, 20U);
    wallpaper_io_catalog_commit_delivery_complete(
        &invalidation, 19U, true);
    assert(invalidation.reason ==
           WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION);
    assert(invalidation.catalog_revision == 20U);
    wallpaper_io_catalog_commit_delivery_complete(
        &invalidation, 19U, false);
    assert(invalidation.reason ==
           WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION);
    assert(invalidation.catalog_revision == 20U);
    wallpaper_io_catalog_invalidation_latch(
        &invalidation,
        WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET, 21U);
    wallpaper_io_catalog_commit_delivery_complete(
        &invalidation, 22U, true);
    assert(invalidation.reason ==
           WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET);
    assert(invalidation.catalog_revision == 21U);
}

typedef struct {
    unsigned calls;
    wallpaper_io_catalog_invalidation_reason_t reason;
    uint32_t catalog_revision;
} catalog_invalidation_spy_t;

static bool capture_catalog_invalidation(
    void *ctx, wallpaper_io_catalog_invalidation_reason_t reason,
    uint32_t catalog_revision)
{
    catalog_invalidation_spy_t *spy = ctx;
    ++spy->calls;
    spy->reason = reason;
    spy->catalog_revision = catalog_revision;
    return true;
}

static void test_partial_duplicate_commit_error_immediately_invalidates_catalog(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    fixture.storage.publish_metadata_then_fail = true;
    fixture.storage.fail_abort = true;
    fixture.storage.catalog_revision = 41U;
    fixture.storage.failure = WALLPAPER_TRANSFER_STORAGE_IO;
    wallpaper_begin_frame_t begin = valid_animation_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    complete_transfer_for_version(
        &fixture, TEST_TRANSFER_ID, WALLPAPER_PROTOCOL_VERSION_V2);

    const wallpaper_status_frame_t status =
        commit_transfer(&fixture, TEST_TRANSFER_ID);

    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_FLASH_IO,
        begin.total_length);
    assert(fixture.storage.commit_calls == 1U);
    assert(fixture.storage.abort_calls == 0U);
    assert(!fixture.service.staging_live);
    assert(!fixture.service.cleanup_pending);
    assert(fixture.storage.live);
    assert(fixture.storage.published_metadata_visible);
    assert(fixture.storage.catalog_revision == 42U);
    assert(fixture.storage.committed_metadata.name_length ==
           begin.name.length);
    assert(memcmp(
               fixture.storage.committed_metadata.name,
               begin.name.bytes, begin.name.length) == 0);
    assert(wallpaper_io_catalog_invalidation_pending(
        &fixture.storage.catalog_invalidation));
    assert(fixture.storage.catalog_invalidation.reason ==
           WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT);
    assert(fixture.storage.catalog_invalidation.catalog_revision == 42U);

    catalog_invalidation_spy_t emitted = {0};
    assert(wallpaper_io_catalog_commit_response_complete(
        &status, &fixture.storage.catalog_invalidation,
        capture_catalog_invalidation, &emitted));
    assert(emitted.calls == 1U);
    assert(emitted.reason == WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT);
    assert(emitted.catalog_revision == 42U);
    assert(!wallpaper_io_catalog_invalidation_pending(
        &fixture.storage.catalog_invalidation));
}

static void test_staging_only_abort_failure_is_retryable_across_reboot(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_transfer_service_open(&fixture.service);
    wallpaper_begin_frame_t begin = valid_begin();
    const wallpaper_transfer_result_t accepted =
        wallpaper_transfer_service_begin(
            &fixture.service, owner_a(), TEST_TRANSFER_ID, &begin, 10U);
    assert(accepted.status_ready);
    assert(fixture.service.staging_live);
    assert(fixture.storage.live);

    fixture.storage.fail_phase = FAKE_FAIL_ABORT;
    assert(!wallpaper_transfer_service_abort_staging_only(
        &fixture.service));
    assert(fixture.service.staging_live);
    assert(fixture.storage.live);

    fixture.storage.fail_phase = FAKE_FAIL_NONE;
    assert(wallpaper_transfer_service_abort_staging_only(
        &fixture.service));
    assert(!fixture.service.staging_live);
    assert(!fixture.storage.live);

    /* Reboot loses the volatile staging bit while the physical tmp remains. */
    fixture.storage.live = true;
    fixture.service.staging_live = false;
    assert(wallpaper_transfer_service_abort_staging_only(
        &fixture.service));
    assert(!fixture.storage.live);
}

static void test_close_abort_failure_retains_staging_until_poll_retry(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_transfer_service_open(&fixture.service);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);

    fixture.storage.fail_phase = FAKE_FAIL_ABORT;
    wallpaper_status_frame_t status =
        wallpaper_transfer_service_close(&fixture.service);
    assert(status.error_code != WALLPAPER_ERROR_NONE);
    assert(fixture.service.staging_live);
    assert(fixture.storage.live);
    assert(!fixture.service.wallpaper_open);

    status = wallpaper_transfer_service_poll(&fixture.service, 20U);
    assert(status.error_code != WALLPAPER_ERROR_NONE);
    assert(fixture.service.staging_live);
    assert(fixture.storage.live);

    fixture.storage.fail_phase = FAKE_FAIL_NONE;
    status = wallpaper_transfer_service_poll(&fixture.service, 21U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(status.transfer_id == TEST_TRANSFER_ID);
    assert(status.error_code == WALLPAPER_ERROR_NONE);
    assert(!fixture.service.staging_live);
    assert(!fixture.storage.live);
}

static void test_auth_loss_abort_failure_retries_without_auth_peer(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_transfer_service_open(&fixture.service);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);

    fixture.storage.fail_phase = FAKE_FAIL_ABORT;
    wallpaper_status_frame_t status = {0};
    const wallpaper_transfer_peer_t owner = owner_a();
    assert(!wallpaper_transfer_service_authentication_failed(
        &fixture.service, owner.identity,
        owner.identity_length, &status));
    assert(fixture.service.staging_live);
    assert(fixture.storage.live);

    wallpaper_transfer_service_disconnect(
        &fixture.service,
        peer(owner.identity, owner.identity_length, false), 20U);
    status = wallpaper_transfer_service_poll(&fixture.service, 21U);
    assert(status.error_code != WALLPAPER_ERROR_NONE);
    assert(fixture.service.staging_live);

    fixture.storage.fail_phase = FAKE_FAIL_NONE;
    status = wallpaper_transfer_service_poll(&fixture.service, 22U);
    assert(status.opcode == WALLPAPER_OP_ABORTED);
    assert(status.transfer_id == TEST_TRANSFER_ID);
    assert(status.error_code == WALLPAPER_ERROR_NONE);
    assert(!fixture.service.staging_live);
    assert(!fixture.storage.live);
}

static void test_terminal_cleanup_pending_cannot_be_revived(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    static const uint8_t byte = 0x5aU;
    const wallpaper_data_frame_t frame =
        data_frame(TEST_TRANSFER_ID, 0U, &byte, 1U);

    fixture.storage.fail_phase = FAKE_FAIL_APPEND;
    fixture.storage.fail_abort = true;
    const wallpaper_status_frame_t failed = require_data_status(
        wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &frame, 20U));
    assert(failed.opcode == WALLPAPER_OP_ERROR);
    assert(fixture.service.cleanup_pending);
    assert(fixture.service.staging_live);
    const wallpaper_status_frame_t original_terminal =
        fixture.service.pending_cleanup_status;
    const unsigned append_calls = fixture.storage.append_calls;
    const unsigned sync_calls = fixture.storage.sync_calls;
    const unsigned commit_calls = fixture.storage.commit_calls;
    const unsigned abort_calls = fixture.storage.abort_calls;

    fixture.storage.fail_phase = FAKE_FAIL_NONE;
    wallpaper_status_frame_t blocked = require_data_status(
        wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &frame, 21U));
    assert_error(
        blocked, TEST_TRANSFER_ID, WALLPAPER_ERROR_BUSY, 0U);
    assert(fixture.storage.append_calls == append_calls);

    fixture.service.disconnected = true;
    const wallpaper_transfer_result_t query =
        wallpaper_transfer_service_query(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            WALLPAPER_PROTOCOL_VERSION_V1, 22U);
    blocked = require_status(query);
    assert_error(
        blocked, TEST_TRANSFER_ID, WALLPAPER_ERROR_BUSY, 0U);
    assert(query.grant_token == 0U);
    assert(fixture.service.disconnected);
    assert(!wallpaper_transfer_service_status_published(
        &fixture.service, UINT64_C(1), TEST_TRANSFER_ID, 0U));

    blocked = wallpaper_transfer_service_commit(
        &fixture.service, owner_a(), TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V1, 23U);
    assert_error(
        blocked, TEST_TRANSFER_ID, WALLPAPER_ERROR_BUSY, 0U);
    assert(fixture.storage.sync_calls == sync_calls);
    assert(fixture.storage.commit_calls == commit_calls);
    assert(fixture.storage.abort_calls == abort_calls);
    assert(memcmp(
               &fixture.service.pending_cleanup_status,
               &original_terminal, sizeof(original_terminal)) == 0);

    blocked = wallpaper_transfer_service_poll(
        &fixture.service, 24U);
    assert(blocked.opcode == WALLPAPER_OP_ERROR);
    assert(fixture.service.cleanup_pending);
    assert(fixture.storage.abort_calls == abort_calls + 1U);
    assert(memcmp(
               &fixture.service.pending_cleanup_status,
               &original_terminal, sizeof(original_terminal)) == 0);

    fixture.storage.fail_abort = false;
    const bool staging_was_live = fixture.service.staging_live;
    const wallpaper_status_frame_t terminal =
        wallpaper_transfer_service_poll(&fixture.service, 25U);
    assert(memcmp(
               &terminal, &original_terminal,
               sizeof(original_terminal)) == 0);
    assert(!fixture.service.cleanup_pending);
    assert(!fixture.service.staging_live);
    assert(fixture.service.owner_identity_length == 0U);
    assert(fixture.service.transfer_id == 0U);
    assert(!fixture.storage.live);
    assert(wallpaper_io_transfer_cleanup_requires_refresh(
        staging_was_live, &fixture.service, &terminal));
}

static void test_complete_staging_cannot_commit_after_abort_cleanup_failure(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_animation_begin();
    begin_transfer(&fixture, TEST_TRANSFER_ID, &begin);
    complete_transfer_for_version(
        &fixture, TEST_TRANSFER_ID, WALLPAPER_PROTOCOL_VERSION_V2);
    assert(fixture.service.next_offset == begin.total_length);

    fixture.storage.fail_abort = true;
    const wallpaper_status_frame_t abort_failure =
        wallpaper_transfer_service_abort(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            WALLPAPER_PROTOCOL_VERSION_V2, 30U);
    assert(abort_failure.opcode == WALLPAPER_OP_ERROR);
    assert(fixture.service.cleanup_pending);
    const unsigned sync_calls = fixture.storage.sync_calls;
    const unsigned read_calls = fixture.storage.read_calls;
    const unsigned commit_calls = fixture.storage.commit_calls;

    const wallpaper_status_frame_t commit =
        wallpaper_transfer_service_commit(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            WALLPAPER_PROTOCOL_VERSION_V2, 31U);
    assert_error(
        commit, TEST_TRANSFER_ID, WALLPAPER_ERROR_BUSY, 0U);
    assert(fixture.storage.sync_calls == sync_calls);
    assert(fixture.storage.read_calls == read_calls);
    assert(fixture.storage.commit_calls == commit_calls);
    assert(fixture.service.cleanup_pending);
    assert(fixture.service.staging_live);

    fixture.storage.fail_abort = false;
    const wallpaper_status_frame_t terminal =
        wallpaper_transfer_service_poll(&fixture.service, 32U);
    assert(terminal.opcode == WALLPAPER_OP_ABORTED);
    assert(terminal.error_code == WALLPAPER_ERROR_NONE);
    assert(!fixture.service.staging_live);
}

static void test_cleanup_failure_revokes_exact_unpublished_grant(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    wallpaper_begin_frame_t begin = valid_begin();
    const wallpaper_transfer_result_t accepted =
        wallpaper_transfer_service_begin(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            &begin, 10U);
    const wallpaper_status_frame_t accepted_status =
        require_status(accepted);
    assert(accepted_status.opcode == WALLPAPER_OP_ACCEPTED);
    assert(accepted.grant_token != 0U);
    assert(fixture.service.grant_pending);

    fixture.storage.fail_abort = true;
    const wallpaper_status_frame_t abort_failure =
        wallpaper_transfer_service_abort(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            WALLPAPER_PROTOCOL_VERSION_V1, 11U);
    assert(abort_failure.opcode == WALLPAPER_OP_ERROR);
    assert(fixture.service.cleanup_pending);
    assert(!fixture.service.grant_pending);
    assert(fixture.service.pending_grant_token == 0U);
    assert(fixture.service.window_credits == 0U);
    assert(!wallpaper_transfer_service_status_published(
        &fixture.service, accepted.grant_token,
        TEST_TRANSFER_ID, 0U));

    fixture.storage.fail_abort = false;
    const wallpaper_status_frame_t terminal =
        wallpaper_transfer_service_poll(&fixture.service, 12U);
    assert(terminal.opcode == WALLPAPER_OP_ABORTED);
    assert(!fixture.service.staging_live);
}

typedef struct {
    fake_wallpaper_storage_t backend;
    eebadge_blob_store_t blobs;
    wallpaper_repository_t repository;
    wallpaper_transfer_service_t service;
    uint32_t selected_item_id;
    wallpaper_transfer_storage_error_t last_error;
    wallpaper_io_catalog_invalidation_t catalog_invalidation;
    const uint8_t *upload_prefix;
    size_t upload_prefix_length;
    uint32_t upload_offset;
    char event_sequence[32];
    size_t event_sequence_length;
    unsigned wire_emissions;
    unsigned transfer_emissions;
    unsigned invalidation_attempts;
    unsigned invalidation_deliveries;
    unsigned finalizations;
    unsigned refreshes;
    wallpaper_io_catalog_invalidation_reason_t emitted_reason;
    uint32_t emitted_revision;
    bool invalidation_delivery_allowed;
    wallpaper_transfer_storage_commit_result_t storage_commit_result;
} repository_transfer_fixture_t;

static bool repository_stream_close(void *ctx)
{
    (void)ctx;
    return true;
}

static bool repository_stream_open(
    void *ctx, const char *key, uint32_t total_length)
{
    repository_transfer_fixture_t *fixture = ctx;
    if (!fake_wallpaper_storage_stage_zero_padded_blob(
            &fixture->backend, key,
            fixture->upload_prefix, fixture->upload_prefix_length,
            total_length)) {
        return false;
    }
    fixture->upload_offset = 0U;
    return true;
}

static bool repository_stream_append(
    void *ctx, uint32_t offset, const uint8_t *bytes, uint16_t length)
{
    repository_transfer_fixture_t *fixture = ctx;
    if (offset != fixture->upload_offset || bytes == NULL) {
        fixture->last_error = WALLPAPER_TRANSFER_STORAGE_IO;
        return false;
    }
    for (uint16_t index = 0U; index < length; ++index) {
        const uint32_t position = offset + index;
        const uint8_t expected =
            position < fixture->upload_prefix_length
                ? fixture->upload_prefix[position]
                : 0U;
        if (bytes[index] != expected) {
            fixture->last_error = WALLPAPER_TRANSFER_STORAGE_IO;
            return false;
        }
    }
    if ((uint32_t)length > UINT32_MAX - fixture->upload_offset) {
        return false;
    }
    fixture->upload_offset += length;
    return true;
}

static bool repository_stream_sync(void *ctx)
{
    repository_transfer_fixture_t *fixture = ctx;
    return eebadge_blob_sync(
        &fixture->blobs, WALLPAPER_IO_UPLOAD_KEY);
}

static bool repository_stream_read(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    repository_transfer_fixture_t *fixture = ctx;
    return eebadge_blob_read(
        &fixture->blobs, WALLPAPER_IO_UPLOAD_KEY,
        offset, bytes, length);
}

static wallpaper_io_storage_adapter_t repository_storage_adapter(
    repository_transfer_fixture_t *fixture)
{
    return (wallpaper_io_storage_adapter_t){
        .repository = &fixture->repository,
        .blobs = &fixture->blobs,
        .catalog_invalidation = &fixture->catalog_invalidation,
        .last_error = &fixture->last_error,
        .staging_key = WALLPAPER_IO_UPLOAD_KEY,
        .close = repository_stream_close,
        .open = repository_stream_open,
        .append = repository_stream_append,
        .sync = repository_stream_sync,
        .read = repository_stream_read,
        .stream_ctx = fixture,
    };
}

static bool repository_storage_begin(
    void *ctx, uint32_t transfer_id, uint32_t total_length,
    const uint8_t sha256[WALLPAPER_SHA256_BYTES])
{
    (void)transfer_id;
    repository_transfer_fixture_t *fixture = ctx;
    wallpaper_io_storage_adapter_t adapter =
        repository_storage_adapter(fixture);
    return wallpaper_io_storage_begin_adapter(
        &adapter, total_length, sha256, fixture->selected_item_id);
}

static bool repository_storage_append(
    void *ctx, uint32_t offset, const uint8_t *bytes, uint16_t length)
{
    repository_transfer_fixture_t *fixture = ctx;
    wallpaper_io_storage_adapter_t adapter =
        repository_storage_adapter(fixture);
    return wallpaper_io_storage_append_adapter(
        &adapter, offset, bytes, length);
}

static bool repository_storage_sync(void *ctx)
{
    repository_transfer_fixture_t *fixture = ctx;
    wallpaper_io_storage_adapter_t adapter =
        repository_storage_adapter(fixture);
    return wallpaper_io_storage_sync_adapter(&adapter);
}

static size_t repository_storage_read(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    repository_transfer_fixture_t *fixture = ctx;
    wallpaper_io_storage_adapter_t adapter =
        repository_storage_adapter(fixture);
    return wallpaper_io_storage_read_adapter(
        &adapter, offset, bytes, length);
}

static void repository_storage_cooperate(void *ctx)
{
    (void)ctx;
}

static wallpaper_transfer_storage_commit_result_t repository_storage_commit(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    uint32_t *item_id)
{
    repository_transfer_fixture_t *fixture = ctx;
    wallpaper_io_storage_adapter_t adapter =
        repository_storage_adapter(fixture);
    fixture->storage_commit_result = wallpaper_io_storage_commit_adapter(
        &adapter, metadata, item_id);
    return fixture->storage_commit_result;
}

static bool repository_storage_abort(void *ctx)
{
    repository_transfer_fixture_t *fixture = ctx;
    wallpaper_io_storage_adapter_t adapter =
        repository_storage_adapter(fixture);
    return wallpaper_io_storage_abort_adapter(&adapter);
}

static wallpaper_transfer_storage_error_t repository_storage_last_error(
    void *ctx)
{
    return ((repository_transfer_fixture_t *)ctx)->last_error;
}

static uint16_t repository_storage_count(void *ctx)
{
    const size_t count = wallpaper_repository_total_count(
        &((repository_transfer_fixture_t *)ctx)->repository);
    assert(count <= UINT16_MAX);
    return (uint16_t)count;
}

static void repository_event_record(
    repository_transfer_fixture_t *fixture, char event)
{
    assert(fixture->event_sequence_length <
           sizeof(fixture->event_sequence));
    fixture->event_sequence[fixture->event_sequence_length++] = event;
}

static bool repository_event_emit_invalidation(
    void *ctx, wallpaper_io_catalog_invalidation_reason_t reason,
    uint32_t catalog_revision)
{
    repository_transfer_fixture_t *fixture = ctx;
    repository_event_record(fixture, 'I');
    ++fixture->invalidation_attempts;
    fixture->emitted_reason = reason;
    fixture->emitted_revision = catalog_revision;
    if (!fixture->invalidation_delivery_allowed) {
        return false;
    }
    ++fixture->invalidation_deliveries;
    return true;
}

static bool repository_event_emit_wire(
    void *ctx, const wallpaper_status_frame_t *status)
{
    repository_transfer_fixture_t *fixture = ctx;
    assert(status != NULL);
    repository_event_record(fixture, 'W');
    ++fixture->wire_emissions;
    return true;
}

static void repository_event_emit_transfer(
    void *ctx, const wallpaper_status_frame_t *status)
{
    repository_transfer_fixture_t *fixture = ctx;
    assert(status != NULL);
    repository_event_record(fixture, 'T');
    ++fixture->transfer_emissions;
    wallpaper_io_catalog_committed_status_complete(
        status,
        wallpaper_repository_catalog_revision(&fixture->repository),
        &fixture->catalog_invalidation,
        repository_event_emit_invalidation, fixture);
}

static void repository_event_finalize(void *ctx)
{
    repository_transfer_fixture_t *fixture = ctx;
    repository_event_record(fixture, 'F');
    ++fixture->finalizations;
}

static bool repository_event_refresh(void *ctx)
{
    repository_transfer_fixture_t *fixture = ctx;
    repository_event_record(fixture, 'R');
    ++fixture->refreshes;
    return true;
}

static void repository_event_reset(
    repository_transfer_fixture_t *fixture)
{
    memset(fixture->event_sequence, 0,
           sizeof(fixture->event_sequence));
    fixture->event_sequence_length = 0U;
    fixture->wire_emissions = 0U;
    fixture->transfer_emissions = 0U;
    fixture->invalidation_attempts = 0U;
    fixture->invalidation_deliveries = 0U;
    fixture->finalizations = 0U;
    fixture->refreshes = 0U;
    fixture->emitted_reason =
        WALLPAPER_IO_CATALOG_INVALIDATION_NONE;
    fixture->emitted_revision = 0U;
}

static wallpaper_status_frame_t repository_handle_commit(
    repository_transfer_fixture_t *fixture, uint32_t transfer_id,
    uint8_t request_version, uint64_t now_seconds_value)
{
    return wallpaper_io_handle_commit_event(
        &fixture->service, owner_a(), transfer_id,
        request_version, now_seconds_value,
        &fixture->catalog_invalidation,
        repository_event_emit_wire,
        repository_event_emit_transfer,
        repository_event_emit_invalidation,
        repository_event_finalize, repository_event_refresh,
        fixture);
}

static wallpaper_media_validation_result_t repository_validate_media(
    void *ctx, const wallpaper_commit_metadata_t *metadata)
{
    (void)ctx;
    assert(metadata != NULL);
    assert(metadata->media_kind == WALLPAPER_PROTOCOL_MEDIA_ANIMATION);
    return WALLPAPER_MEDIA_VALID;
}

static uint32_t repository_seed_animation(
    repository_transfer_fixture_t *fixture, const char *title,
    uint8_t prefix, uint32_t length,
    const uint8_t digest[WALLPAPER_SHA256_BYTES])
{
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &fixture->backend, WALLPAPER_REPOSITORY_STAGING_KEY,
        &prefix, sizeof(prefix), length));
    assert(eebadge_blob_sync(
        &fixture->blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    const wallpaper_repository_media_t media = {
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = WALLPAPER_REPOSITORY_ANIMATION_PACKAGE_VERSION,
        .frame_count = 2U,
        .duration_ticks = 200U,
    };
    uint32_t item_id = 0U;
    assert(wallpaper_repository_commit_verified_media_staging(
        &fixture->repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        title, length, digest, &media, &item_id));
    return item_id;
}

static uint32_t repository_seed_static_zero(
    repository_transfer_fixture_t *fixture, const char *title)
{
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &fixture->backend, WALLPAPER_REPOSITORY_STAGING_KEY,
        k_zero_prefix, sizeof(k_zero_prefix),
        WALLPAPER_CANONICAL_TOTAL_LENGTH));
    assert(eebadge_blob_sync(
        &fixture->blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    uint32_t item_id = 0U;
    assert(wallpaper_repository_commit_verified_staging(
        &fixture->repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        title, WALLPAPER_CANONICAL_TOTAL_LENGTH,
        k_zero_digest, &item_id));
    return item_id;
}

static const fake_wallpaper_blob_t *repository_blob(
    const repository_transfer_fixture_t *fixture, const char *key)
{
    for (size_t index = 0U;
         index < FAKE_WALLPAPER_BLOB_LIMIT; ++index) {
        const fake_wallpaper_blob_t *blob =
            &fixture->backend.blobs[index];
        if (blob->occupied && strcmp(blob->key, key) == 0) {
            return blob;
        }
    }
    return NULL;
}

static void assert_repository_staging_durable(
    const repository_transfer_fixture_t *fixture,
    const uint8_t *prefix, size_t prefix_length,
    size_t total_length)
{
    const fake_wallpaper_blob_t *staging = repository_blob(
        fixture, WALLPAPER_IO_UPLOAD_KEY);
    assert(staging != NULL);
    assert(staging->durable);
    assert(staging->zero_padded);
    assert(staging->length == total_length);
    assert(staging->stored_length == prefix_length);
    assert(memcmp(staging->bytes, prefix, prefix_length) == 0);
}

static void initialize_repository_fixture(
    repository_transfer_fixture_t *fixture)
{
    memset(fixture, 0, sizeof(*fixture));
    fake_wallpaper_storage_init(&fixture->backend);
    fixture->blobs = fake_wallpaper_blob_store(&fixture->backend);
    const eebadge_kv_store_t kv =
        fake_wallpaper_kv_store(&fixture->backend);
    const wallpaper_repository_config_t repository_config = {
        .custom_capacity = WALLPAPER_MANIFEST_MAX_ITEMS,
        .blob_directory = "/wallpapers",
    };
    assert(wallpaper_repository_open(
        &fixture->repository, &fixture->blobs, &kv,
        &repository_config));
    fixture->last_error = WALLPAPER_TRANSFER_STORAGE_IO;
    fixture->upload_prefix = k_x_prefix;
    fixture->upload_prefix_length = sizeof(k_x_prefix);
    fixture->invalidation_delivery_allowed = true;
}

static void initialize_repository_transfer_service(
    repository_transfer_fixture_t *fixture)
{
    const wallpaper_transfer_storage_port_t port = {
        .begin = repository_storage_begin,
        .append = repository_storage_append,
        .sync = repository_storage_sync,
        .read = repository_storage_read,
        .cooperate = repository_storage_cooperate,
        .commit = repository_storage_commit,
        .abort = repository_storage_abort,
        .last_error = repository_storage_last_error,
        .repository_count = repository_storage_count,
        .ctx = fixture,
    };
    const wallpaper_transfer_config_t transfer_config = {
        .logical_window = 4U,
        .repository_count = repository_storage_count(fixture),
        .repository_capacity =
            WALLPAPER_REPOSITORY_BUILTIN_COUNT +
            WALLPAPER_MANIFEST_MAX_ITEMS,
        .media_validator = {
            .validate_media = repository_validate_media,
            .ctx = fixture,
        },
    };
    assert(wallpaper_transfer_service_init(
        &fixture->service, &port, &transfer_config));
    wallpaper_transfer_service_open(&fixture->service);
}

static void initialize_repository_transfer_fixture(
    repository_transfer_fixture_t *fixture)
{
    initialize_repository_fixture(fixture);
    assert(repository_seed_animation(
               fixture, "Exact", 'x', TEST_ANIMATION_TOTAL_LENGTH,
               k_animation_canonical_x_digest) == 1U);
    assert(repository_seed_animation(
               fixture, "Victim", 'y', 200U,
               k_eight_zero_digest) == 2U);
    fixture->selected_item_id = repository_seed_animation(
        fixture, "Selected", 'z', 104U, k_zero_digest);
    assert(fixture->selected_item_id == 3U);
    fake_wallpaper_storage_set_geometry(
        &fixture->backend, UINT64_C(65908));
    initialize_repository_transfer_service(fixture);
}

static wallpaper_begin_frame_t repository_duplicate_begin(void)
{
    static const uint8_t name[] = "Exact retry";
    const wallpaper_begin_frame_t frame = {
        .width = WALLPAPER_CANONICAL_WIDTH,
        .height = WALLPAPER_CANONICAL_HEIGHT,
        .pixel_format = WALLPAPER_PIXEL_FORMAT_RGB565_LE,
        .media_kind = WALLPAPER_PROTOCOL_MEDIA_ANIMATION,
        .total_length = TEST_ANIMATION_TOTAL_LENGTH,
        .frame_count = 2U,
        .package_version = WALLPAPER_ANIMATION_PACKAGE_VERSION,
        .total_duration_ticks = 200U,
        .sha256 = k_animation_canonical_x_digest,
        .name = {.bytes = name, .length = sizeof(name) - 1U},
    };
    return frame;
}

static wallpaper_begin_frame_t repository_unchanged_duplicate_begin(void)
{
    static const uint8_t name[] = "Exact";
    wallpaper_begin_frame_t frame = repository_duplicate_begin();
    frame.name.bytes = name;
    frame.name.length = sizeof(name) - 1U;
    return frame;
}

static wallpaper_status_frame_t repository_begin_and_publish(
    repository_transfer_fixture_t *fixture, uint32_t transfer_id,
    const wallpaper_begin_frame_t *begin, uint64_t now_seconds)
{
    const wallpaper_transfer_result_t result =
        wallpaper_transfer_service_begin(
            &fixture->service, owner_a(), transfer_id,
            begin, now_seconds);
    const wallpaper_status_frame_t status = require_status(result);
    assert(status.opcode == WALLPAPER_OP_ACCEPTED);
    assert(wallpaper_transfer_service_status_published(
        &fixture->service, result.grant_token,
        transfer_id, status.next_offset));
    return status;
}

static void repository_send_upload(
    repository_transfer_fixture_t *fixture, uint32_t transfer_id,
    uint32_t total_length, bool x_prefix)
{
    static const uint8_t zeros[WALLPAPER_TRANSFER_MAX_DATA_BYTES] = {0};
    static const uint8_t x_then_zeros[
        WALLPAPER_TRANSFER_MAX_DATA_BYTES] = {'x'};
    uint32_t offset = 0U;
    uint16_t frames_in_window = 0U;
    while (offset < total_length) {
        const uint32_t remaining = total_length - offset;
        const uint16_t length =
            (uint16_t)(remaining > WALLPAPER_TRANSFER_MAX_DATA_BYTES
                           ? WALLPAPER_TRANSFER_MAX_DATA_BYTES
                           : remaining);
        const uint8_t *bytes = x_prefix && offset == 0U
                                   ? x_then_zeros : zeros;
        wallpaper_data_frame_t frame =
            data_frame(transfer_id, offset, bytes, length);
        frame.version = fixture->service.negotiated_protocol_version;
        const wallpaper_transfer_result_t result =
            wallpaper_transfer_service_data(
                &fixture->service, owner_a(), &frame, 15U);
        offset += length;
        ++frames_in_window;
        if (frames_in_window == fixture->service.logical_window) {
            const wallpaper_status_frame_t progress =
                require_data_status(result);
            assert(progress.opcode == WALLPAPER_OP_PROGRESS);
            assert(progress.next_offset == offset);
            assert(wallpaper_transfer_service_status_published(
                &fixture->service, result.grant_token,
                transfer_id, offset));
            frames_in_window = 0U;
        } else {
            assert_data_accepted_without_status(result);
        }
    }
}

static void assert_repository_reservation_cleared(
    const wallpaper_repository_t *repository)
{
    assert(!repository->reservation_active);
    assert(repository->reservation_expected_bytes == 0U);
    assert(repository->reservation_protected_item_id == 0U);
    assert(repository->reservation_duplicate_item_id == 0U);
}

static void test_service_repository_disconnect_abort_retry_preserves_duplicate(void)
{
    repository_transfer_fixture_t fixture;
    initialize_repository_transfer_fixture(&fixture);
    const wallpaper_begin_frame_t begin = repository_duplicate_begin();
    const wallpaper_transfer_result_t ready =
        wallpaper_transfer_service_query(
            &fixture.service, owner_a(), 0U,
            WALLPAPER_PROTOCOL_VERSION_V2, 9U);
    const wallpaper_status_frame_t ready_status = require_status(ready);
    assert(ready_status.opcode == WALLPAPER_OP_READY);
    assert(ready_status.transfer_id == 0U);

    (void)repository_begin_and_publish(
        &fixture, TEST_TRANSFER_ID, &begin, 10U);

    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(wallpaper_repository_custom_at(
               &fixture.repository, 0U)->item_id == 1U);
    assert(wallpaper_repository_custom_at(
               &fixture.repository, 1U)->item_id == 3U);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000002.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000003.bin"));
    assert(fixture.repository.reservation_protected_item_id == 3U);
    assert(fixture.repository.reservation_duplicate_item_id == 1U);

    wallpaper_transfer_service_disconnect(
        &fixture.service, owner_a(), 11U);
    assert(fixture.repository.reservation_active);
    const wallpaper_transfer_result_t resumed =
        wallpaper_transfer_service_query(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            WALLPAPER_PROTOCOL_VERSION_V2, 12U);
    const wallpaper_status_frame_t progress = require_status(resumed);
    assert(progress.opcode == WALLPAPER_OP_PROGRESS);
    assert(wallpaper_transfer_service_status_published(
        &fixture.service, resumed.grant_token,
        TEST_TRANSFER_ID, progress.next_offset));
    const wallpaper_status_frame_t aborted =
        wallpaper_transfer_service_abort(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            WALLPAPER_PROTOCOL_VERSION_V2, 13U);
    assert(aborted.opcode == WALLPAPER_OP_ABORTED);
    assert_repository_reservation_cleared(&fixture.repository);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000003.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.backend, WALLPAPER_IO_UPLOAD_KEY));

    (void)repository_begin_and_publish(
        &fixture, SECOND_TRANSFER_ID, &begin, 14U);
    static const uint8_t content[104] = {'x'};
    wallpaper_data_frame_t data = data_frame(
        SECOND_TRANSFER_ID, 0U, content, sizeof(content));
    data.version = WALLPAPER_PROTOCOL_VERSION_V2;
    assert_data_accepted_without_status(
        wallpaper_transfer_service_data(
            &fixture.service, owner_a(), &data, 15U));
    repository_event_reset(&fixture);
    const wallpaper_status_frame_t committed = repository_handle_commit(
        &fixture, SECOND_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V2, 16U);

    assert(committed.opcode == WALLPAPER_OP_COMMITTED);
    assert(committed.error_code == WALLPAPER_ERROR_NONE);
    assert(committed.item_id == 1U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(wallpaper_repository_custom_at(
               &fixture.repository, 0U)->item_id == 1U);
    assert(strcmp(
               wallpaper_repository_custom_at(
                   &fixture.repository, 0U)->title,
               "Exact retry") == 0);
    assert(wallpaper_repository_custom_at(
               &fixture.repository, 1U)->item_id == 3U);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000002.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000003.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.backend, WALLPAPER_IO_UPLOAD_KEY));
    assert_repository_reservation_cleared(&fixture.repository);
    assert(fixture.event_sequence_length == 5U);
    assert(memcmp(fixture.event_sequence, "WTIFR", 5U) == 0);
}

static void test_real_worker_partial_duplicate_commit_preserves_retry_staging(void)
{
    repository_transfer_fixture_t fixture;
    initialize_repository_transfer_fixture(&fixture);
    fake_wallpaper_storage_set_geometry(
        &fixture.backend, UINT64_C(7) * 1024U * 1024U);
    const wallpaper_status_frame_t ready = require_status(
        wallpaper_transfer_service_query(
            &fixture.service, owner_a(), 0U,
            WALLPAPER_PROTOCOL_VERSION_V2, 9U));
    assert(ready.opcode == WALLPAPER_OP_READY);
    assert(ready.transfer_id == 0U);
    wallpaper_begin_frame_t begin = repository_duplicate_begin();
    (void)repository_begin_and_publish(
        &fixture, TEST_TRANSFER_ID, &begin, 10U);
    repository_send_upload(
        &fixture, TEST_TRANSFER_ID, begin.total_length, true);
    const uint32_t revision_before =
        wallpaper_repository_catalog_revision(&fixture.repository);
    const wallpaper_manifest_t manifest_before =
        fixture.repository.manifest;
    fake_wallpaper_storage_fail_once(
        &fixture.backend, FAKE_WALLPAPER_FAIL_EVICTED_DELETE);

    fixture.invalidation_delivery_allowed = false;
    repository_event_reset(&fixture);
    const wallpaper_status_frame_t status = repository_handle_commit(
        &fixture, TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V2, 16U);

    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_FLASH_IO,
        begin.total_length);
    assert(status.item_id == 0U);
    assert(wallpaper_repository_catalog_revision(
               &fixture.repository) == revision_before + 1U);
    assert(fixture.repository.manifest.generation ==
           manifest_before.generation + 1U);
    assert(fixture.repository.manifest.item_count ==
           manifest_before.item_count);
    assert(strcmp(
               wallpaper_repository_custom_at(
                   &fixture.repository, 0U)->title,
               "Exact retry") == 0);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000001.bin"));
    assert_repository_staging_durable(
        &fixture, k_x_prefix, sizeof(k_x_prefix),
        begin.total_length);
    assert_repository_reservation_cleared(&fixture.repository);
    assert(!fixture.service.staging_live);
    assert(!fixture.service.cleanup_pending);
    assert(fixture.service.transfer_id == 0U);
    assert(fixture.service.owner_identity_length == 0U);
    assert(fixture.event_sequence_length == 5U);
    assert(memcmp(fixture.event_sequence, "WTIFR", 5U) == 0);
    assert(fixture.invalidation_attempts == 1U);
    assert(fixture.invalidation_deliveries == 0U);
    assert(fixture.emitted_reason ==
           WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT);
    assert(fixture.emitted_revision == revision_before + 1U);
    assert(wallpaper_io_catalog_invalidation_pending(
        &fixture.catalog_invalidation));
    fixture.invalidation_delivery_allowed = true;
    assert(wallpaper_io_catalog_invalidation_publish(
        &fixture.catalog_invalidation,
        repository_event_emit_invalidation, &fixture));
    assert(fixture.event_sequence_length == 6U);
    assert(memcmp(fixture.event_sequence, "WTIFRI", 6U) == 0);
    assert(fixture.invalidation_attempts == 2U);
    assert(fixture.invalidation_deliveries == 1U);
    assert(!wallpaper_io_catalog_invalidation_pending(
        &fixture.catalog_invalidation));
}

static void test_real_worker_duplicate_commit_coalesces_reserve_backpressure(void)
{
    repository_transfer_fixture_t fixture;
    initialize_repository_transfer_fixture(&fixture);
    const wallpaper_status_frame_t ready = require_status(
        wallpaper_transfer_service_query(
            &fixture.service, owner_a(), 0U,
            WALLPAPER_PROTOCOL_VERSION_V2, 9U));
    assert(ready.opcode == WALLPAPER_OP_READY);
    assert(ready.transfer_id == 0U);
    wallpaper_begin_frame_t begin =
        repository_unchanged_duplicate_begin();
    (void)repository_begin_and_publish(
        &fixture, TEST_TRANSFER_ID, &begin, 10U);
    assert(wallpaper_io_catalog_invalidation_pending(
        &fixture.catalog_invalidation));
    assert(fixture.catalog_invalidation.reason ==
           WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION);
    const uint32_t reserve_revision =
        wallpaper_repository_catalog_revision(&fixture.repository);
    assert(fixture.catalog_invalidation.catalog_revision ==
           reserve_revision);

    fixture.invalidation_delivery_allowed = false;
    repository_event_reset(&fixture);
    assert(!wallpaper_io_catalog_invalidation_publish(
        &fixture.catalog_invalidation,
        repository_event_emit_invalidation, &fixture));
    assert(fixture.event_sequence_length == 1U);
    assert(fixture.event_sequence[0] == 'I');
    assert(wallpaper_io_catalog_invalidation_pending(
        &fixture.catalog_invalidation));

    repository_send_upload(
        &fixture, TEST_TRANSFER_ID, begin.total_length, true);
    fixture.invalidation_delivery_allowed = true;
    repository_event_reset(&fixture);
    const wallpaper_status_frame_t status = repository_handle_commit(
        &fixture, TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V2, 16U);

    assert(status.opcode == WALLPAPER_OP_COMMITTED);
    assert(status.error_code == WALLPAPER_ERROR_NONE);
    assert(status.item_id == 1U);
    assert(wallpaper_repository_catalog_revision(
               &fixture.repository) == reserve_revision);
    assert(fixture.event_sequence_length == 5U);
    assert(memcmp(fixture.event_sequence, "WTIFR", 5U) == 0);
    assert(fixture.invalidation_attempts == 1U);
    assert(fixture.invalidation_deliveries == 1U);
    assert(fixture.emitted_reason ==
           WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT);
    assert(fixture.emitted_revision == reserve_revision);
    assert(!wallpaper_io_catalog_invalidation_pending(
        &fixture.catalog_invalidation));
    assert(wallpaper_io_catalog_invalidation_publish(
        &fixture.catalog_invalidation,
        repository_event_emit_invalidation, &fixture));
    assert(fixture.invalidation_attempts == 1U);
    assert_repository_reservation_cleared(&fixture.repository);
}

static void test_real_repository_canonical_preflight_failures_preserve_staging(void)
{
    {
        repository_transfer_fixture_t fixture;
        initialize_repository_fixture(&fixture);
        assert(repository_seed_static_zero(&fixture, "Static") == 1U);
        const wallpaper_manifest_t manifest_before =
            fixture.repository.manifest;
        assert(fake_wallpaper_storage_corrupt_blob(
            &fixture.backend, "wp_00000001.bin", 0U));
        fixture.upload_prefix = k_zero_prefix;
        fixture.upload_prefix_length = sizeof(k_zero_prefix);
        initialize_repository_transfer_service(&fixture);

        wallpaper_begin_frame_t begin = valid_begin();
        (void)repository_begin_and_publish(
            &fixture, TEST_TRANSFER_ID, &begin, 10U);
        repository_send_upload(
            &fixture, TEST_TRANSFER_ID,
            WALLPAPER_CANONICAL_TOTAL_LENGTH, false);
        repository_event_reset(&fixture);
        const wallpaper_status_frame_t status =
            repository_handle_commit(
                &fixture, TEST_TRANSFER_ID,
                WALLPAPER_PROTOCOL_VERSION_V1, 16U);

        assert_error(
            status, TEST_TRANSFER_ID, WALLPAPER_ERROR_FLASH_IO,
            WALLPAPER_CANONICAL_TOTAL_LENGTH);
        assert(status.item_id == 0U);
        assert(fixture.storage_commit_result ==
               WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_PRESERVE_STAGING);
        assert(memcmp(
                   &fixture.repository.manifest, &manifest_before,
                   sizeof(manifest_before)) == 0);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.backend, "wp_00000001.bin"));
        const fake_wallpaper_blob_t *canonical = repository_blob(
            &fixture, "wp_00000001.bin");
        assert(canonical != NULL);
        assert(canonical->durable);
        assert(canonical->zero_padded);
        assert(canonical->length ==
               WALLPAPER_CANONICAL_TOTAL_LENGTH);
        assert(canonical->stored_length == sizeof(k_zero_prefix));
        assert(canonical->bytes[0] ==
               (uint8_t)(k_zero_prefix[0] ^ UINT8_C(0x5a)));
        assert_repository_staging_durable(
            &fixture, k_zero_prefix, sizeof(k_zero_prefix),
            WALLPAPER_CANONICAL_TOTAL_LENGTH);
        assert_repository_reservation_cleared(&fixture.repository);
        assert(!fixture.service.staging_live);
        assert(fixture.service.transfer_id == 0U);
        assert(fixture.service.owner_identity_length == 0U);
        assert(fixture.invalidation_attempts == 0U);
        assert(fixture.event_sequence_length == 4U);
        assert(memcmp(fixture.event_sequence, "WTFR", 4U) == 0);
    }

    {
        repository_transfer_fixture_t fixture;
        initialize_repository_fixture(&fixture);
        assert(repository_seed_animation(
                   &fixture, "Animation", 'x', 104U,
                   k_animation_104_x_digest) == 1U);
        const wallpaper_manifest_t manifest_before =
            fixture.repository.manifest;
        assert(fake_wallpaper_storage_remove_blob(
            &fixture.backend, "wp_00000001.bin"));
        initialize_repository_transfer_service(&fixture);
        const wallpaper_status_frame_t ready = require_status(
            wallpaper_transfer_service_query(
                &fixture.service, owner_a(), 0U,
                WALLPAPER_PROTOCOL_VERSION_V2, 9U));
        assert(ready.opcode == WALLPAPER_OP_READY);
        assert(ready.transfer_id == 0U);
        wallpaper_begin_frame_t begin = repository_duplicate_begin();
        (void)repository_begin_and_publish(
            &fixture, TEST_TRANSFER_ID, &begin, 10U);
        repository_send_upload(
            &fixture, TEST_TRANSFER_ID, begin.total_length, true);
        repository_event_reset(&fixture);
        const wallpaper_status_frame_t status =
            repository_handle_commit(
                &fixture, TEST_TRANSFER_ID,
                WALLPAPER_PROTOCOL_VERSION_V2, 16U);

        assert_error(
            status, TEST_TRANSFER_ID, WALLPAPER_ERROR_FLASH_IO,
            begin.total_length);
        assert(status.item_id == 0U);
        assert(fixture.storage_commit_result ==
               WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_PRESERVE_STAGING);
        assert(memcmp(
                   &fixture.repository.manifest, &manifest_before,
                   sizeof(manifest_before)) == 0);
        assert(!fake_wallpaper_storage_blob_exists(
            &fixture.backend, "wp_00000001.bin"));
        assert_repository_staging_durable(
            &fixture, k_x_prefix, sizeof(k_x_prefix),
            begin.total_length);
        assert_repository_reservation_cleared(&fixture.repository);
        assert(!fixture.service.staging_live);
        assert(fixture.service.transfer_id == 0U);
        assert(fixture.service.owner_identity_length == 0U);
        assert(fixture.invalidation_attempts == 0U);
        assert(fixture.event_sequence_length == 4U);
        assert(memcmp(fixture.event_sequence, "WTFR", 4U) == 0);
    }
}

static void test_real_worker_rollback_failure_reports_unconfirmed_staging(void)
{
    repository_transfer_fixture_t fixture;
    initialize_repository_fixture(&fixture);
    fixture.selected_item_id = repository_seed_animation(
        &fixture, "Selected", 'x', 104U,
        k_animation_104_x_digest);
    assert(fixture.selected_item_id == 1U);
    fake_wallpaper_storage_set_geometry(
        &fixture.backend, UINT64_C(7) * 1024U * 1024U);
    fixture.upload_prefix = k_zero_prefix;
    fixture.upload_prefix_length = sizeof(k_zero_prefix);
    initialize_repository_transfer_service(&fixture);
    const wallpaper_manifest_t manifest_before =
        fixture.repository.manifest;
    wallpaper_begin_frame_t begin = valid_begin();
    (void)repository_begin_and_publish(
        &fixture, TEST_TRANSFER_ID, &begin, 10U);
    repository_send_upload(
        &fixture, TEST_TRANSFER_ID, begin.total_length, false);
    static const fake_wallpaper_failure_t failures[] = {
        FAKE_WALLPAPER_FAIL_PUBLISH,
        FAKE_WALLPAPER_FAIL_IMMUTABLE_RENAME,
    };
    fake_wallpaper_storage_fail_sequence(
        &fixture.backend, failures,
        sizeof(failures) / sizeof(failures[0]));

    repository_event_reset(&fixture);
    const wallpaper_status_frame_t status = repository_handle_commit(
        &fixture, TEST_TRANSFER_ID,
        WALLPAPER_PROTOCOL_VERSION_V1, 16U);

    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_FLASH_IO,
        begin.total_length);
    assert(status.item_id == 0U);
    assert(fixture.storage_commit_result ==
           WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_STAGING_UNCONFIRMED);
    assert(memcmp(
               &fixture.repository.manifest, &manifest_before,
               sizeof(manifest_before)) == 0);
    assert(wallpaper_repository_custom_count(
               &fixture.repository) == 1U);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.backend, WALLPAPER_IO_UPLOAD_KEY));
    const fake_wallpaper_blob_t *orphan = repository_blob(
        &fixture, "wp_00000002.bin");
    assert(orphan != NULL);
    assert(orphan->durable);
    assert(orphan->zero_padded);
    assert(orphan->length == begin.total_length);
    assert(orphan->stored_length == sizeof(k_zero_prefix));
    assert(memcmp(
               orphan->bytes, k_zero_prefix,
               sizeof(k_zero_prefix)) == 0);
    assert_repository_reservation_cleared(&fixture.repository);
    assert(!fixture.service.staging_live);
    assert(!fixture.service.cleanup_pending);
    assert(fixture.service.transfer_id == 0U);
    assert(fixture.service.owner_identity_length == 0U);
    assert(fixture.invalidation_attempts == 0U);
    assert(fixture.event_sequence_length == 4U);
    assert(memcmp(fixture.event_sequence, "WTFR", 4U) == 0);
}

static void test_real_worker_new_content_publish_failures_restore_staging(void)
{
    static const fake_wallpaper_failure_t failures[] = {
        FAKE_WALLPAPER_FAIL_MANIFEST_WRITE,
        FAKE_WALLPAPER_FAIL_MANIFEST_READBACK,
        FAKE_WALLPAPER_FAIL_PUBLISH,
    };
    for (size_t failure = 0U;
         failure < sizeof(failures) / sizeof(failures[0]); ++failure) {
        repository_transfer_fixture_t fixture;
        initialize_repository_fixture(&fixture);
        fixture.selected_item_id = repository_seed_animation(
            &fixture, "Selected", 'x', 104U,
            k_animation_104_x_digest);
        assert(fixture.selected_item_id == 1U);
        fake_wallpaper_storage_set_geometry(
            &fixture.backend, UINT64_C(7) * 1024U * 1024U);
        fixture.upload_prefix = k_zero_prefix;
        fixture.upload_prefix_length = sizeof(k_zero_prefix);
        initialize_repository_transfer_service(&fixture);
        const wallpaper_manifest_t manifest_before =
            fixture.repository.manifest;
        wallpaper_begin_frame_t begin = valid_begin();
        (void)repository_begin_and_publish(
            &fixture, TEST_TRANSFER_ID, &begin, 10U);
        repository_send_upload(
            &fixture, TEST_TRANSFER_ID,
            begin.total_length, false);
        fake_wallpaper_storage_fail_once(
            &fixture.backend, failures[failure]);

        repository_event_reset(&fixture);
        const wallpaper_status_frame_t status =
            repository_handle_commit(
                &fixture, TEST_TRANSFER_ID,
                WALLPAPER_PROTOCOL_VERSION_V1, 16U);

        assert_error(
            status, TEST_TRANSFER_ID, WALLPAPER_ERROR_FLASH_IO,
            begin.total_length);
        assert(status.item_id == 0U);
        assert(fixture.storage_commit_result ==
               WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_PRESERVE_STAGING);
        assert(memcmp(
                   &fixture.repository.manifest, &manifest_before,
                   sizeof(manifest_before)) == 0);
        assert(wallpaper_repository_custom_count(
                   &fixture.repository) == 1U);
        assert(wallpaper_repository_custom_at(
                   &fixture.repository, 0U)->item_id ==
               fixture.selected_item_id);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.backend, "wp_00000001.bin"));
        assert(!fake_wallpaper_storage_blob_exists(
            &fixture.backend, "wp_00000002.bin"));
        assert_repository_staging_durable(
            &fixture, k_zero_prefix, sizeof(k_zero_prefix),
            begin.total_length);
        assert_repository_reservation_cleared(&fixture.repository);
        assert(!fixture.service.staging_live);
        assert(!fixture.service.cleanup_pending);
        assert(fixture.service.transfer_id == 0U);
        assert(fixture.service.owner_identity_length == 0U);
        assert(fixture.invalidation_attempts == 0U);
        assert(fixture.event_sequence_length == 4U);
        assert(memcmp(fixture.event_sequence, "WTFR", 4U) == 0);
    }
}

static void test_real_worker_selected_only_full_slot_rejects_begin(void)
{
    repository_transfer_fixture_t fixture;
    initialize_repository_fixture(&fixture);
    fixture.selected_item_id = repository_seed_animation(
        &fixture, "Selected", 'x', 104U,
        k_animation_104_x_digest);
    assert(fixture.selected_item_id == 1U);
    fixture.repository.config.custom_capacity = 1U;
    fake_wallpaper_storage_set_geometry(
        &fixture.backend, UINT64_C(7) * 1024U * 1024U);
    fixture.upload_prefix = k_zero_prefix;
    fixture.upload_prefix_length = sizeof(k_zero_prefix);
    initialize_repository_transfer_service(&fixture);
    const wallpaper_manifest_t manifest_before =
        fixture.repository.manifest;
    wallpaper_begin_frame_t begin = valid_begin();

    const wallpaper_status_frame_t status = require_status(
        wallpaper_transfer_service_begin(
            &fixture.service, owner_a(), TEST_TRANSFER_ID,
            &begin, 10U));

    assert_error(
        status, TEST_TRANSFER_ID, WALLPAPER_ERROR_FLASH_FULL, 0U);
    assert(status.item_id == 0U);
    assert(memcmp(
               &fixture.repository.manifest, &manifest_before,
               sizeof(manifest_before)) == 0);
    assert(wallpaper_repository_custom_count(
               &fixture.repository) == 1U);
    assert(wallpaper_repository_custom_at(
               &fixture.repository, 0U)->item_id ==
           fixture.selected_item_id);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.backend, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.backend, WALLPAPER_IO_UPLOAD_KEY));
    assert_repository_reservation_cleared(&fixture.repository);
    assert(!fixture.service.staging_live);
    assert(fixture.service.transfer_id == 0U);
    assert(fixture.service.owner_identity_length == 0U);
}

static void test_real_worker_exhaustion_rejects_begin_before_eviction(void)
{
    for (unsigned exhaustion = 0U; exhaustion < 2U; ++exhaustion) {
        repository_transfer_fixture_t fixture;
        initialize_repository_fixture(&fixture);
        assert(repository_seed_animation(
                   &fixture, "Old", 'x', 104U,
                   k_animation_104_x_digest) == 1U);
        if (exhaustion == 0U) {
            fixture.repository.item_id_exhausted = true;
            fixture.repository.manifest.next_item_id = UINT32_MAX;
        } else {
            fixture.repository.manifest.generation = UINT64_MAX;
        }
        const wallpaper_manifest_t manifest_before =
            fixture.repository.manifest;
        const uint64_t required =
            WALLPAPER_CANONICAL_TOTAL_LENGTH +
            WALLPAPER_REPOSITORY_RESERVE_BYTES;
        fake_wallpaper_storage_set_geometry(
            &fixture.backend, 104U + required - 50U);
        fixture.upload_prefix = k_zero_prefix;
        fixture.upload_prefix_length = sizeof(k_zero_prefix);
        initialize_repository_transfer_service(&fixture);
        wallpaper_begin_frame_t begin = valid_begin();

        const wallpaper_status_frame_t status = require_status(
            wallpaper_transfer_service_begin(
                &fixture.service, owner_a(), TEST_TRANSFER_ID,
                &begin, 10U));

        assert_error(
            status, TEST_TRANSFER_ID, WALLPAPER_ERROR_FLASH_FULL,
            0U);
        assert(status.item_id == 0U);
        assert(memcmp(
                   &fixture.repository.manifest, &manifest_before,
                   sizeof(manifest_before)) == 0);
        assert(wallpaper_repository_custom_count(
                   &fixture.repository) == 1U);
        assert(fake_wallpaper_storage_blob_exists(
            &fixture.backend, "wp_00000001.bin"));
        assert(!fake_wallpaper_storage_blob_exists(
            &fixture.backend, WALLPAPER_IO_UPLOAD_KEY));
        assert_repository_reservation_cleared(&fixture.repository);
        assert(!fixture.service.staging_live);
        assert(fixture.service.transfer_id == 0U);
        assert(fixture.service.owner_identity_length == 0U);
    }
}

int main(void)
{
    test_initialization_and_adversarial_values();
    test_idle_v2_query_negotiates_exact_ready_and_resets();
    test_active_session_rejects_cross_version_mutations();
    test_v2_bad_chunk_crc_preserves_wire_identity();
    test_negotiated_v2_decoder_errors_keep_session_identity();
    test_worker_overflow_busy_uses_active_v2_transfer_identity();
    test_worker_owner_busy_status_uses_v2_request_identity();
    test_worker_reconnect_ready_uses_negotiated_v2();
    test_empty_repository_initialization_and_runtime_count();
    test_delete_count_sync_is_visible_to_status_queries();
    test_active_transfer_is_authoritative_for_delete_exclusion();
    test_commit_and_abort_are_terminal_protocol_states();
    test_begin_format_matrix();
    test_authentication_busy_query_abort_and_owner();
    test_unauthorized_calls_do_not_observe_or_expire_transfer();
    test_owner_wrong_id_does_not_expire_active_transfer();
    test_grant_tokens_reject_stale_aba_and_skip_zero();
    test_window_credit_publication_query_and_duplicates();
    test_offsets_crc_and_exact_duplicate();
    test_disconnect_resume_boundary_timeout_and_lifecycle();
    test_identity_scoped_authentication_loss();
    test_invalid_factory_reset_snapshot_still_invalidates_staging();
    test_caller_data_pointer_is_not_retained();
    test_repeated_disconnect_does_not_extend_deadline();
    test_commit_before_complete_and_sha_mismatch();
    test_valid_commit_sequence_metadata_lifetime_and_publication();
    test_committed_status_uses_repository_truth_after_eviction();
    test_begin_error_status_uses_repository_truth_after_eviction();
    test_v2_validation_status_and_playback_gate();
    test_worker_playback_seam_preserves_staging();
    test_upload_storage_gate_never_blocks_catalog_or_playback();
    test_worker_progress_uses_staging_total_length();
    test_catalog_invalidation_latch_coalesces_until_delivery();
    test_partial_duplicate_commit_error_immediately_invalidates_catalog();
    test_worker_validator_seam_budgets_maps_and_releases();
    test_worker_commit_seam_routes_v1_and_verified_v2_media();
    test_successful_commit_with_zero_item_id_is_not_published();
    test_storage_failure_mapping_at_every_phase();
    test_sized_read_short_and_overrun_results_fail_safely();
    test_committed_item_survives_later_transfer_errors();
    test_staging_only_abort_preserves_open_playback_and_repository();
    test_staging_only_abort_failure_is_retryable_across_reboot();
    test_close_abort_failure_retains_staging_until_poll_retry();
    test_auth_loss_abort_failure_retries_without_auth_peer();
    test_terminal_cleanup_pending_cannot_be_revived();
    test_complete_staging_cannot_commit_after_abort_cleanup_failure();
    test_cleanup_failure_revokes_exact_unpublished_grant();
    test_real_repository_canonical_preflight_failures_preserve_staging();
    test_real_worker_selected_only_full_slot_rejects_begin();
    test_real_worker_exhaustion_rejects_begin_before_eviction();
    test_real_worker_new_content_publish_failures_restore_staging();
    test_real_worker_rollback_failure_reports_unconfirmed_staging();
    test_real_worker_partial_duplicate_commit_preserves_retry_staging();
    test_real_worker_duplicate_commit_coalesces_reserve_backpressure();
    test_service_repository_disconnect_abort_retry_preserves_duplicate();
    puts("WALLPAPER_TRANSFER_SERVICE_TESTS_OK");
    return 0;
}
