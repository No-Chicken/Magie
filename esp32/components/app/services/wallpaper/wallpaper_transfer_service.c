#include "wallpaper_transfer_service.h"

#include <limits.h>
#include <string.h>

typedef struct {
    uint32_t state[8];
    uint64_t bit_length;
    uint8_t block[64];
    size_t block_length;
} sha256_context_t;

static uint32_t rotate_right(uint32_t value, unsigned count)
{
    return (value >> count) | (value << (32U - count));
}

static uint32_t read_be32(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) |
           ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) |
           (uint32_t)bytes[3];
}

static void write_be32(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)(value >> 24);
    bytes[1] = (uint8_t)(value >> 16);
    bytes[2] = (uint8_t)(value >> 8);
    bytes[3] = (uint8_t)value;
}

static void sha256_transform(sha256_context_t *context, const uint8_t *block)
{
    static const uint32_t constants[64] = {
        UINT32_C(0x428a2f98), UINT32_C(0x71374491),
        UINT32_C(0xb5c0fbcf), UINT32_C(0xe9b5dba5),
        UINT32_C(0x3956c25b), UINT32_C(0x59f111f1),
        UINT32_C(0x923f82a4), UINT32_C(0xab1c5ed5),
        UINT32_C(0xd807aa98), UINT32_C(0x12835b01),
        UINT32_C(0x243185be), UINT32_C(0x550c7dc3),
        UINT32_C(0x72be5d74), UINT32_C(0x80deb1fe),
        UINT32_C(0x9bdc06a7), UINT32_C(0xc19bf174),
        UINT32_C(0xe49b69c1), UINT32_C(0xefbe4786),
        UINT32_C(0x0fc19dc6), UINT32_C(0x240ca1cc),
        UINT32_C(0x2de92c6f), UINT32_C(0x4a7484aa),
        UINT32_C(0x5cb0a9dc), UINT32_C(0x76f988da),
        UINT32_C(0x983e5152), UINT32_C(0xa831c66d),
        UINT32_C(0xb00327c8), UINT32_C(0xbf597fc7),
        UINT32_C(0xc6e00bf3), UINT32_C(0xd5a79147),
        UINT32_C(0x06ca6351), UINT32_C(0x14292967),
        UINT32_C(0x27b70a85), UINT32_C(0x2e1b2138),
        UINT32_C(0x4d2c6dfc), UINT32_C(0x53380d13),
        UINT32_C(0x650a7354), UINT32_C(0x766a0abb),
        UINT32_C(0x81c2c92e), UINT32_C(0x92722c85),
        UINT32_C(0xa2bfe8a1), UINT32_C(0xa81a664b),
        UINT32_C(0xc24b8b70), UINT32_C(0xc76c51a3),
        UINT32_C(0xd192e819), UINT32_C(0xd6990624),
        UINT32_C(0xf40e3585), UINT32_C(0x106aa070),
        UINT32_C(0x19a4c116), UINT32_C(0x1e376c08),
        UINT32_C(0x2748774c), UINT32_C(0x34b0bcb5),
        UINT32_C(0x391c0cb3), UINT32_C(0x4ed8aa4a),
        UINT32_C(0x5b9cca4f), UINT32_C(0x682e6ff3),
        UINT32_C(0x748f82ee), UINT32_C(0x78a5636f),
        UINT32_C(0x84c87814), UINT32_C(0x8cc70208),
        UINT32_C(0x90befffa), UINT32_C(0xa4506ceb),
        UINT32_C(0xbef9a3f7), UINT32_C(0xc67178f2),
    };
    uint32_t words[64];
    for (size_t index = 0U; index < 16U; ++index) {
        words[index] = read_be32(&block[index * 4U]);
    }
    for (size_t index = 16U; index < 64U; ++index) {
        const uint32_t s0 =
            rotate_right(words[index - 15U], 7U) ^
            rotate_right(words[index - 15U], 18U) ^
            (words[index - 15U] >> 3);
        const uint32_t s1 =
            rotate_right(words[index - 2U], 17U) ^
            rotate_right(words[index - 2U], 19U) ^
            (words[index - 2U] >> 10);
        words[index] = words[index - 16U] + s0 +
                       words[index - 7U] + s1;
    }

    uint32_t a = context->state[0];
    uint32_t b = context->state[1];
    uint32_t c = context->state[2];
    uint32_t d = context->state[3];
    uint32_t e = context->state[4];
    uint32_t f = context->state[5];
    uint32_t g = context->state[6];
    uint32_t h = context->state[7];
    for (size_t index = 0U; index < 64U; ++index) {
        const uint32_t sum1 =
            rotate_right(e, 6U) ^ rotate_right(e, 11U) ^
            rotate_right(e, 25U);
        const uint32_t choose = (e & f) ^ (~e & g);
        const uint32_t temp1 =
            h + sum1 + choose + constants[index] + words[index];
        const uint32_t sum0 =
            rotate_right(a, 2U) ^ rotate_right(a, 13U) ^
            rotate_right(a, 22U);
        const uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t temp2 = sum0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }
    context->state[0] += a;
    context->state[1] += b;
    context->state[2] += c;
    context->state[3] += d;
    context->state[4] += e;
    context->state[5] += f;
    context->state[6] += g;
    context->state[7] += h;
}

static void sha256_initialize(sha256_context_t *context)
{
    static const uint32_t initial[8] = {
        UINT32_C(0x6a09e667), UINT32_C(0xbb67ae85),
        UINT32_C(0x3c6ef372), UINT32_C(0xa54ff53a),
        UINT32_C(0x510e527f), UINT32_C(0x9b05688c),
        UINT32_C(0x1f83d9ab), UINT32_C(0x5be0cd19),
    };
    memcpy(context->state, initial, sizeof(initial));
    context->bit_length = 0U;
    context->block_length = 0U;
}

static void sha256_update(
    sha256_context_t *context, const uint8_t *bytes, size_t length)
{
    for (size_t index = 0U; index < length; ++index) {
        context->block[context->block_length++] = bytes[index];
        if (context->block_length == sizeof(context->block)) {
            sha256_transform(context, context->block);
            context->bit_length += UINT64_C(512);
            context->block_length = 0U;
        }
    }
}

static void sha256_finish(
    sha256_context_t *context, uint8_t digest[WALLPAPER_SHA256_BYTES])
{
    const uint64_t total_bits =
        context->bit_length + (uint64_t)context->block_length * 8U;
    context->block[context->block_length++] = 0x80U;
    if (context->block_length > 56U) {
        while (context->block_length < sizeof(context->block)) {
            context->block[context->block_length++] = 0U;
        }
        sha256_transform(context, context->block);
        context->block_length = 0U;
    }
    while (context->block_length < 56U) {
        context->block[context->block_length++] = 0U;
    }
    for (size_t index = 0U; index < 8U; ++index) {
        context->block[63U - index] =
            (uint8_t)(total_bits >> (index * 8U));
    }
    sha256_transform(context, context->block);
    for (size_t index = 0U; index < 8U; ++index) {
        write_be32(&digest[index * 4U], context->state[index]);
    }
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

static uint8_t protocol_version_for_media(
    wallpaper_protocol_media_kind_t media_kind)
{
    return media_kind == WALLPAPER_PROTOCOL_MEDIA_ANIMATION
               ? WALLPAPER_PROTOCOL_VERSION_V2
               : WALLPAPER_PROTOCOL_VERSION_V1;
}

static uint8_t service_protocol_version(
    const wallpaper_transfer_service_t *service)
{
    if (service != NULL &&
        (service->negotiated_protocol_version ==
             WALLPAPER_PROTOCOL_VERSION_V1 ||
         service->negotiated_protocol_version ==
             WALLPAPER_PROTOCOL_VERSION_V2)) {
        return service->negotiated_protocol_version;
    }
    return WALLPAPER_PROTOCOL_VERSION_V1;
}

static bool supported_protocol_version(uint8_t version)
{
    return version == WALLPAPER_PROTOCOL_VERSION_V1 ||
           version == WALLPAPER_PROTOCOL_VERSION_V2;
}

static wallpaper_status_frame_t status_with_version(
    wallpaper_status_frame_t status, uint8_t version)
{
    status.version = version;
    return status;
}

static wallpaper_status_frame_t status_value(
    const wallpaper_transfer_service_t *service,
    wallpaper_opcode_t opcode, uint32_t transfer_id,
    wallpaper_protocol_state_t state, wallpaper_error_code_t error,
    uint32_t next_offset, uint16_t logical_window, uint32_t item_id)
{
    const wallpaper_status_frame_t status = {
        .opcode = opcode,
        .transfer_id = transfer_id,
        .state = state,
        .error_code = error,
        .next_offset = next_offset,
        .logical_window = logical_window,
        .repository_count =
            service == NULL ? 0U : service->repository_count,
        .repository_capacity =
            service == NULL ? 0U : service->repository_capacity,
        .item_id = item_id,
        .version = service_protocol_version(service),
    };
    return status;
}

static wallpaper_status_frame_t error_status(
    const wallpaper_transfer_service_t *service, uint32_t transfer_id,
    wallpaper_error_code_t error, uint32_t next_offset)
{
    return status_value(
        service, WALLPAPER_OP_ERROR, transfer_id, WALLPAPER_STATE_ERROR,
        error, next_offset, 0U, 0U);
}

static wallpaper_status_frame_t error_status_for_version(
    const wallpaper_transfer_service_t *service, uint32_t transfer_id,
    wallpaper_error_code_t error, uint32_t next_offset, uint8_t version)
{
    return status_with_version(
        error_status(service, transfer_id, error, next_offset), version);
}

static wallpaper_transfer_result_t status_result(
    wallpaper_status_frame_t status, uint64_t grant_token)
{
    const wallpaper_transfer_result_t result = {
        .status = status,
        .status_ready = true,
        .grant_token = grant_token,
    };
    return result;
}

static wallpaper_transfer_result_t data_status_result(
    wallpaper_status_frame_t status)
{
    return status_result(status, 0U);
}

static wallpaper_transfer_result_t data_accepted_without_status(void)
{
    const wallpaper_transfer_result_t result = {0};
    return result;
}

static uint64_t create_pending_grant(
    wallpaper_transfer_service_t *service)
{
    ++service->grant_token_counter;
    if (service->grant_token_counter == 0U) {
        service->grant_token_counter = 1U;
    }
    service->pending_grant_token = service->grant_token_counter;
    service->grant_pending = true;
    service->window_credits = 0U;
    return service->pending_grant_token;
}

static wallpaper_error_code_t storage_error(
    wallpaper_transfer_service_t *service)
{
    const wallpaper_transfer_storage_error_t failure =
        service->storage.last_error(service->storage.ctx);
    if (failure == WALLPAPER_TRANSFER_STORAGE_FULL) {
        return WALLPAPER_ERROR_FLASH_FULL;
    }
    if (failure == WALLPAPER_TRANSFER_STORAGE_IO) {
        return WALLPAPER_ERROR_FLASH_IO;
    }
    return WALLPAPER_ERROR_INTERNAL;
}

static bool storage_read_exact(
    wallpaper_transfer_service_t *service, uint32_t offset,
    uint8_t *bytes, size_t length, wallpaper_error_code_t *error)
{
    const size_t read_length =
        service->storage.read(service->storage.ctx, offset, bytes, length);
    if (read_length == length) {
        return true;
    }
    if (read_length == 0U) {
        *error = storage_error(service);
    } else if (read_length < length) {
        *error = WALLPAPER_ERROR_FLASH_IO;
    } else {
        *error = WALLPAPER_ERROR_INTERNAL;
    }
    return false;
}

static void clear_transaction(wallpaper_transfer_service_t *service)
{
    memset(&service->metadata, 0, sizeof(service->metadata));
    memset(service->owner_identity, 0, sizeof(service->owner_identity));
    service->owner_identity_length = 0U;
    service->transfer_id = 0U;
    service->next_offset = 0U;
    service->last_offset = 0U;
    service->last_crc32 = 0U;
    service->last_length = 0U;
    service->disconnected_at_seconds = 0U;
    service->window_credits = 0U;
    service->pending_grant_token = 0U;
    memset(
        &service->pending_cleanup_status, 0,
        sizeof(service->pending_cleanup_status));
    service->staging_live = false;
    service->has_last_frame = false;
    service->grant_pending = false;
    service->disconnected = false;
    service->cleanup_pending = false;
}

static bool invalidate_staging(
    wallpaper_transfer_service_t *service,
    const wallpaper_status_frame_t *terminal_status)
{
    if (service->staging_live &&
        !service->storage.abort(service->storage.ctx)) {
        if (!service->cleanup_pending) {
            service->cleanup_pending = true;
            service->grant_pending = false;
            service->pending_grant_token = 0U;
            service->window_credits = 0U;
            if (terminal_status != NULL) {
                service->pending_cleanup_status = *terminal_status;
            }
        }
        return false;
    }
    clear_transaction(service);
    return true;
}

static wallpaper_status_frame_t fail_and_invalidate(
    wallpaper_transfer_service_t *service,
    wallpaper_error_code_t error, uint32_t next_offset)
{
    const uint32_t transfer_id = service->transfer_id;
    const uint8_t version = service_protocol_version(service);
    const wallpaper_status_frame_t terminal = error_status_for_version(
        service, transfer_id, error, next_offset, version);
    if (!invalidate_staging(service, &terminal)) {
        return error_status_for_version(
            service, transfer_id, storage_error(service),
            next_offset, version);
    }
    return terminal;
}

static bool valid_peer_identity(wallpaper_transfer_peer_t peer)
{
    return peer.authenticated && peer.identity_length != 0U &&
           peer.identity_length <= WALLPAPER_TRANSFER_OWNER_ID_MAX_BYTES;
}

static wallpaper_error_code_t authorize_active(
    const wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer)
{
    if (!valid_peer_identity(peer)) {
        return WALLPAPER_ERROR_AUTH_REQUIRED;
    }
    if (peer.identity_length != service->owner_identity_length ||
        memcmp(peer.identity, service->owner_identity,
               peer.identity_length) != 0) {
        return WALLPAPER_ERROR_NOT_OWNER;
    }
    return WALLPAPER_ERROR_NONE;
}

static wallpaper_error_code_t authorize_request(
    const wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer)
{
    if (!valid_peer_identity(peer)) {
        return WALLPAPER_ERROR_AUTH_REQUIRED;
    }
    if (service->staging_live) {
        const wallpaper_error_code_t authorization =
            authorize_active(service, peer);
        if (authorization != WALLPAPER_ERROR_NONE) {
            return authorization;
        }
        return service->cleanup_pending
                   ? WALLPAPER_ERROR_BUSY
                   : WALLPAPER_ERROR_NONE;
    }
    return WALLPAPER_ERROR_NONE;
}

static bool is_valid_utf8(const uint8_t *bytes, size_t length)
{
    size_t offset = 0U;
    while (offset < length) {
        const uint8_t first = bytes[offset];
        size_t count;
        uint32_t codepoint;
        if (first <= 0x7fU) {
            ++offset;
            continue;
        }
        if (first >= 0xc2U && first <= 0xdfU) {
            count = 2U;
            codepoint = (uint32_t)(first & 0x1fU);
        } else if (first >= 0xe0U && first <= 0xefU) {
            count = 3U;
            codepoint = (uint32_t)(first & 0x0fU);
        } else if (first >= 0xf0U && first <= 0xf4U) {
            count = 4U;
            codepoint = (uint32_t)(first & 0x07U);
        } else {
            return false;
        }
        if (count > length - offset) {
            return false;
        }
        for (size_t index = 1U; index < count; ++index) {
            const uint8_t continuation = bytes[offset + index];
            if ((continuation & 0xc0U) != 0x80U) {
                return false;
            }
            codepoint =
                (codepoint << 6) | (uint32_t)(continuation & 0x3fU);
        }
        if ((count == 3U && codepoint < UINT32_C(0x800)) ||
            (count == 4U && codepoint < UINT32_C(0x10000)) ||
            (codepoint >= UINT32_C(0xd800) &&
             codepoint <= UINT32_C(0xdfff)) ||
            codepoint > UINT32_C(0x10ffff)) {
            return false;
        }
        offset += count;
    }
    return true;
}

static wallpaper_error_code_t validate_begin(
    const wallpaper_begin_frame_t *frame)
{
    if (frame == NULL || frame->sha256 == NULL ||
        frame->name.length > WALLPAPER_NAME_MAX_BYTES ||
        (frame->name.length != 0U && frame->name.bytes == NULL)) {
        return WALLPAPER_ERROR_INVALID_LENGTH;
    }
    if (!is_valid_utf8(frame->name.bytes, frame->name.length)) {
        return WALLPAPER_ERROR_INVALID_FORMAT;
    }
    if (frame->media_kind == 0U ||
        frame->media_kind == WALLPAPER_PROTOCOL_MEDIA_STATIC) {
        if (frame->width != WALLPAPER_CANONICAL_WIDTH ||
            frame->height != WALLPAPER_CANONICAL_HEIGHT ||
            frame->stride != WALLPAPER_CANONICAL_STRIDE ||
            frame->pixel_format != WALLPAPER_PIXEL_FORMAT_RGB565_LE ||
            frame->total_length != WALLPAPER_CANONICAL_TOTAL_LENGTH ||
            frame->frame_count != 0U || frame->package_version != 0U ||
            frame->total_duration_ticks != 0U) {
            return WALLPAPER_ERROR_INVALID_FORMAT;
        }
        return WALLPAPER_ERROR_NONE;
    }
    if (frame->media_kind != WALLPAPER_PROTOCOL_MEDIA_ANIMATION) {
        return WALLPAPER_ERROR_UNSUPPORTED_MEDIA;
    }
    if (frame->width != WALLPAPER_CANONICAL_WIDTH ||
        frame->height != WALLPAPER_CANONICAL_HEIGHT || frame->stride != 0U ||
        frame->pixel_format != WALLPAPER_PIXEL_FORMAT_RGB565_LE ||
        frame->total_length == 0U ||
        frame->total_length > WALLPAPER_ANIMATION_MAX_BYTES ||
        frame->frame_count < 2U ||
        frame->frame_count > WALLPAPER_ANIMATION_MAX_FRAMES ||
        frame->package_version != WALLPAPER_ANIMATION_PACKAGE_VERSION ||
        frame->total_duration_ticks > WALLPAPER_ANIMATION_MAX_DURATION_TICKS) {
        return WALLPAPER_ERROR_INVALID_ANIMATION;
    }
    const uint32_t canonical_total_length =
        UINT32_C(64) + (uint32_t)frame->frame_count * UINT32_C(16) +
        (uint32_t)frame->frame_count * WALLPAPER_CANONICAL_TOTAL_LENGTH;
    if (frame->total_length != canonical_total_length) {
        return WALLPAPER_ERROR_INVALID_ANIMATION;
    }
    return WALLPAPER_ERROR_NONE;
}

static bool expire_if_needed(
    wallpaper_transfer_service_t *service, uint64_t now_seconds,
    wallpaper_status_frame_t *status)
{
    if (!service->staging_live || !service->disconnected ||
        now_seconds < service->disconnected_at_seconds ||
        now_seconds - service->disconnected_at_seconds <=
            WALLPAPER_RESUME_LIMIT_SECONDS) {
        return false;
    }
    const uint32_t transfer_id = service->transfer_id;
    const uint32_t next_offset = service->next_offset;
    const uint8_t version = service_protocol_version(service);
    const wallpaper_status_frame_t terminal = error_status_for_version(
        service, transfer_id, WALLPAPER_ERROR_TIMEOUT,
        next_offset, version);
    if (!invalidate_staging(service, &terminal)) {
        *status = error_status_for_version(
            service, transfer_id, storage_error(service),
            next_offset, version);
        return true;
    }
    *status = terminal;
    return true;
}

static wallpaper_status_frame_t progress_status(
    const wallpaper_transfer_service_t *service,
    uint16_t logical_window)
{
    return status_value(
        service, WALLPAPER_OP_PROGRESS, service->transfer_id,
        WALLPAPER_STATE_RECEIVING, WALLPAPER_ERROR_NONE,
        service->next_offset, logical_window, 0U);
}

bool wallpaper_transfer_service_init(
    wallpaper_transfer_service_t *service,
    const wallpaper_transfer_storage_port_t *storage,
    const wallpaper_transfer_config_t *config)
{
    if (service == NULL || storage == NULL || config == NULL ||
        storage->begin == NULL || storage->append == NULL ||
        storage->sync == NULL || storage->read == NULL ||
        storage->cooperate == NULL ||
        storage->commit == NULL || storage->abort == NULL ||
        storage->last_error == NULL ||
        storage->repository_count == NULL ||
        config->logical_window == 0U ||
        config->repository_capacity == 0U ||
        config->repository_count > config->repository_capacity) {
        return false;
    }
    memset(service, 0, sizeof(*service));
    service->storage = *storage;
    service->media_validator = config->media_validator;
    service->logical_window = config->logical_window;
    service->repository_count = config->repository_count;
    service->repository_capacity = config->repository_capacity;
    service->negotiated_protocol_version = WALLPAPER_PROTOCOL_VERSION_V1;
    return true;
}

bool wallpaper_transfer_service_set_repository_count(
    wallpaper_transfer_service_t *service,
    uint16_t repository_count)
{
    if (service == NULL || repository_count > service->repository_capacity) {
        return false;
    }
    service->repository_count = repository_count;
    return true;
}

void wallpaper_transfer_service_set_playback_active(
    wallpaper_transfer_service_t *service, bool active)
{
    if (service != NULL) {
        service->playback_active = active;
    }
}

void wallpaper_transfer_service_open(wallpaper_transfer_service_t *service)
{
    if (service != NULL) {
        service->negotiated_protocol_version =
            WALLPAPER_PROTOCOL_VERSION_V1;
        service->wallpaper_open = true;
    }
}

wallpaper_status_frame_t wallpaper_transfer_service_close(
    wallpaper_transfer_service_t *service)
{
    if (service == NULL) {
        return error_status(NULL, 0U, WALLPAPER_ERROR_INTERNAL, 0U);
    }
    const uint32_t transfer_id = service->transfer_id;
    const uint8_t version = service_protocol_version(service);
    service->wallpaper_open = false;
    const wallpaper_status_frame_t status = status_with_version(status_value(
        service, WALLPAPER_OP_ABORTED, transfer_id,
        WALLPAPER_STATE_ABORTED, WALLPAPER_ERROR_NONE,
        0U, 0U, 0U), version);
    service->negotiated_protocol_version = WALLPAPER_PROTOCOL_VERSION_V1;
    if (!invalidate_staging(service, &status)) {
        return error_status_for_version(
            service, transfer_id, storage_error(service), 0U, version);
    }
    return status;
}

wallpaper_transfer_result_t wallpaper_transfer_service_begin(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    const wallpaper_begin_frame_t *frame, uint64_t now_seconds)
{
    if (service == NULL) {
        return status_result(error_status(
            NULL, transfer_id, WALLPAPER_ERROR_INTERNAL, 0U), 0U);
    }
    const uint8_t requested_version = frame == NULL
                                          ? WALLPAPER_PROTOCOL_VERSION_V1
                                          : protocol_version_for_media(
                                                frame->media_kind);
    if (service->playback_active) {
        return status_result(error_status_for_version(
            service, transfer_id, WALLPAPER_ERROR_BUSY, 0U,
            requested_version), 0U);
    }
    const wallpaper_error_code_t authorization =
        authorize_request(service, peer);
    if (authorization != WALLPAPER_ERROR_NONE) {
        return status_result(error_status_for_version(
            service, transfer_id, authorization, 0U, requested_version), 0U);
    }
    wallpaper_status_frame_t expired;
    if (expire_if_needed(service, now_seconds, &expired)) {
        return status_result(expired, 0U);
    }
    if (!service->wallpaper_open) {
        return status_result(error_status_for_version(
            service, transfer_id,
            WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U, requested_version), 0U);
    }
    if (service->staging_live) {
        return status_result(error_status_for_version(
            service, transfer_id, WALLPAPER_ERROR_BUSY,
            service->next_offset, requested_version), 0U);
    }
    if (requested_version != service_protocol_version(service)) {
        return status_result(error_status(
            service, transfer_id, WALLPAPER_ERROR_UNSUPPORTED_VERSION,
            0U), 0U);
    }
    const wallpaper_error_code_t validation = validate_begin(frame);
    if (validation != WALLPAPER_ERROR_NONE) {
        return status_result(
            error_status_for_version(
                service, transfer_id, validation, 0U, requested_version),
            0U);
    }

    wallpaper_commit_metadata_t metadata = {
        .transfer_id = transfer_id,
        .total_length = frame->total_length,
        .name_length = (uint8_t)frame->name.length,
        .media_kind = frame->media_kind == 0U
                          ? WALLPAPER_PROTOCOL_MEDIA_STATIC
                          : frame->media_kind,
        .frame_count = frame->frame_count,
        .package_version = frame->package_version,
        .total_duration_ticks = frame->total_duration_ticks,
        .protocol_version = requested_version,
    };
    memcpy(metadata.sha256, frame->sha256, sizeof(metadata.sha256));
    if (metadata.name_length != 0U) {
        memcpy(metadata.name, frame->name.bytes, metadata.name_length);
    }
    const bool begun = service->storage.begin(
        service->storage.ctx, transfer_id, frame->total_length,
        metadata.sha256);
    const uint16_t repository_count =
        service->storage.repository_count(service->storage.ctx);
    if (repository_count <= service->repository_capacity) {
        service->repository_count = repository_count;
    }
    if (!begun) {
        const wallpaper_error_code_t begin_error = storage_error(service);
        return status_result(error_status_for_version(
            service, transfer_id,
            repository_count <= service->repository_capacity
                ? begin_error : WALLPAPER_ERROR_INTERNAL,
            0U,
            requested_version), 0U);
    }
    service->metadata = metadata;
    memcpy(service->owner_identity, peer.identity, peer.identity_length);
    service->owner_identity_length = peer.identity_length;
    service->transfer_id = transfer_id;
    service->next_offset = 0U;
    service->staging_live = true;
    service->has_last_frame = false;
    service->disconnected = false;
    if (repository_count > service->repository_capacity) {
        return status_result(fail_and_invalidate(
            service, WALLPAPER_ERROR_INTERNAL, 0U), 0U);
    }
    const uint64_t grant_token = create_pending_grant(service);
    return status_result(status_value(
        service, WALLPAPER_OP_ACCEPTED, transfer_id,
        WALLPAPER_STATE_RECEIVING, WALLPAPER_ERROR_NONE, 0U,
        service->logical_window, 0U), grant_token);
}

bool wallpaper_transfer_service_status_published(
    wallpaper_transfer_service_t *service,
    uint64_t grant_token, uint32_t transfer_id, uint32_t next_offset)
{
    if (service == NULL || !service->staging_live ||
        service->cleanup_pending ||
        !service->grant_pending || grant_token == 0U ||
        grant_token != service->pending_grant_token ||
        transfer_id != service->transfer_id ||
        next_offset != service->next_offset) {
        return false;
    }
    service->grant_pending = false;
    service->pending_grant_token = 0U;
    service->window_credits = service->logical_window;
    return true;
}

static bool duplicate_bytes_match(
    wallpaper_transfer_service_t *service,
    const wallpaper_data_frame_t *frame,
    wallpaper_status_frame_t *failure)
{
    uint8_t staging[WALLPAPER_TRANSFER_REPLAY_BUFFER_BYTES];
    size_t compared = 0U;
    while (compared < frame->data.length) {
        const size_t remaining = frame->data.length - compared;
        const size_t length =
            remaining > sizeof(staging) ? sizeof(staging) : remaining;
        wallpaper_error_code_t error = WALLPAPER_ERROR_INTERNAL;
        if (!storage_read_exact(
                service, frame->offset + (uint32_t)compared,
                staging, length, &error)) {
            *failure = fail_and_invalidate(
                service, error, service->next_offset);
            return false;
        }
        if (memcmp(staging, &frame->data.bytes[compared], length) != 0) {
            *failure = error_status(
                service, frame->transfer_id,
                WALLPAPER_ERROR_INVALID_OFFSET, service->next_offset);
            return false;
        }
        compared += length;
    }
    return true;
}

wallpaper_transfer_result_t wallpaper_transfer_service_data(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer,
    const wallpaper_data_frame_t *frame, uint64_t now_seconds)
{
    const uint32_t transfer_id = frame == NULL ? 0U : frame->transfer_id;
    if (service == NULL) {
        return data_status_result(error_status(
            NULL, transfer_id, WALLPAPER_ERROR_INTERNAL, 0U));
    }
    const wallpaper_error_code_t authorization =
        authorize_request(service, peer);
    if (authorization != WALLPAPER_ERROR_NONE) {
        return data_status_result(error_status(
            service, transfer_id, authorization, 0U));
    }
    if (frame == NULL) {
        return data_status_result(error_status(
            service, 0U, WALLPAPER_ERROR_INVALID_LENGTH,
            service->next_offset));
    }
    if (!service->wallpaper_open || !service->staging_live ||
        frame->transfer_id != service->transfer_id) {
        return data_status_result(error_status(
            service, frame->transfer_id,
            WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U));
    }
    if (frame->version != service_protocol_version(service)) {
        return data_status_result(error_status(
            service, frame->transfer_id,
            WALLPAPER_ERROR_UNSUPPORTED_VERSION, service->next_offset));
    }
    wallpaper_status_frame_t expired;
    if (expire_if_needed(service, now_seconds, &expired)) {
        return data_status_result(expired);
    }
    if (service->disconnected) {
        return data_status_result(error_status(
            service, frame->transfer_id,
            WALLPAPER_ERROR_BUSY, service->next_offset));
    }
    if (frame->data.length == 0U ||
        frame->data.length > WALLPAPER_TRANSFER_MAX_DATA_BYTES ||
        frame->data.bytes == NULL) {
        return data_status_result(error_status(
            service, frame->transfer_id,
            WALLPAPER_ERROR_INVALID_LENGTH, service->next_offset));
    }
    if (frame->offset > UINT32_MAX - (uint32_t)frame->data.length ||
        frame->offset + (uint32_t)frame->data.length >
            service->metadata.total_length) {
        return data_status_result(error_status(
            service, frame->transfer_id,
            WALLPAPER_ERROR_INVALID_OFFSET, service->next_offset));
    }
    if (crc32_ieee(frame->data.bytes, frame->data.length) != frame->crc32) {
        return data_status_result(error_status(
            service, frame->transfer_id,
            WALLPAPER_ERROR_CHUNK_CRC_MISMATCH,
            service->next_offset));
    }

    if (service->has_last_frame &&
        frame->offset == service->last_offset &&
        frame->data.length == service->last_length &&
        frame->crc32 == service->last_crc32) {
        wallpaper_status_frame_t failure;
        if (!duplicate_bytes_match(service, frame, &failure)) {
            return data_status_result(failure);
        }
        if (service->grant_pending) {
            return status_result(progress_status(
                service, service->logical_window),
                service->pending_grant_token);
        }
        return status_result(
            progress_status(service, service->window_credits), 0U);
    }
    if (frame->offset != service->next_offset) {
        return data_status_result(error_status(
            service, frame->transfer_id,
            WALLPAPER_ERROR_INVALID_OFFSET, service->next_offset));
    }
    if (service->window_credits == 0U) {
        return data_status_result(error_status(
            service, frame->transfer_id,
            WALLPAPER_ERROR_BUSY, service->next_offset));
    }
    if (!service->storage.append(
            service->storage.ctx, frame->offset, frame->data.bytes,
            (uint16_t)frame->data.length)) {
        return data_status_result(fail_and_invalidate(
            service, storage_error(service), service->next_offset));
    }
    service->last_offset = frame->offset;
    service->last_length = (uint16_t)frame->data.length;
    service->last_crc32 = frame->crc32;
    service->has_last_frame = true;
    service->next_offset += (uint32_t)frame->data.length;
    --service->window_credits;
    if (service->window_credits == 0U) {
        const uint64_t grant_token = create_pending_grant(service);
        return status_result(progress_status(
            service, service->logical_window), grant_token);
    }
    return data_accepted_without_status();
}

wallpaper_transfer_result_t wallpaper_transfer_service_query(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    uint8_t request_version, uint64_t now_seconds)
{
    if (service == NULL) {
        return status_result(error_status(
            NULL, transfer_id, WALLPAPER_ERROR_INTERNAL, 0U), 0U);
    }
    const wallpaper_error_code_t authorization =
        authorize_request(service, peer);
    if (authorization != WALLPAPER_ERROR_NONE) {
        const uint8_t response_version =
            supported_protocol_version(request_version)
                ? request_version
                : service_protocol_version(service);
        return status_result(error_status_for_version(
            service, transfer_id, authorization, 0U,
            response_version), 0U);
    }
    const uint8_t session_version = service_protocol_version(service);
    if (!supported_protocol_version(request_version)) {
        return status_result(error_status_for_version(
            service, transfer_id, WALLPAPER_ERROR_UNSUPPORTED_VERSION,
            0U, session_version), 0U);
    }
    if (request_version != session_version) {
        if (request_version != WALLPAPER_PROTOCOL_VERSION_V2 ||
            session_version != WALLPAPER_PROTOCOL_VERSION_V1 ||
            service->staging_live || !service->wallpaper_open) {
            return status_result(error_status_for_version(
                service, transfer_id,
                WALLPAPER_ERROR_UNSUPPORTED_VERSION, 0U,
                session_version), 0U);
        }
        service->negotiated_protocol_version =
            WALLPAPER_PROTOCOL_VERSION_V2;
    }
    if (!service->wallpaper_open) {
        return status_result(error_status(
            service, transfer_id, WALLPAPER_ERROR_TRANSFER_NOT_FOUND,
            0U), 0U);
    }
    if (!service->staging_live) {
        if (service_protocol_version(service) ==
                WALLPAPER_PROTOCOL_VERSION_V2 &&
            transfer_id == 0U) {
            return status_result(status_value(
                service, WALLPAPER_OP_READY, 0U,
                WALLPAPER_STATE_IDLE, WALLPAPER_ERROR_NONE,
                0U, 0U, 0U), 0U);
        }
        return status_result(error_status(
            service, transfer_id, WALLPAPER_ERROR_TRANSFER_NOT_FOUND,
            0U), 0U);
    }
    if (transfer_id != service->transfer_id) {
        return status_result(error_status(
            service, transfer_id, WALLPAPER_ERROR_TRANSFER_NOT_FOUND,
            0U), 0U);
    }
    wallpaper_status_frame_t expired;
    if (expire_if_needed(service, now_seconds, &expired)) {
        return status_result(expired, 0U);
    }
    service->disconnected = false;
    const uint64_t grant_token = create_pending_grant(service);
    return status_result(
        progress_status(service, service->logical_window), grant_token);
}

static bool staging_sha256(
    wallpaper_transfer_service_t *service,
    uint8_t digest[WALLPAPER_SHA256_BYTES],
    wallpaper_error_code_t *error)
{
    uint8_t buffer[WALLPAPER_TRANSFER_VERIFY_BUFFER_BYTES];
    sha256_context_t context;
    sha256_initialize(&context);
    uint32_t offset = 0U;
    while (offset < service->metadata.total_length) {
        const uint32_t remaining =
            service->metadata.total_length - offset;
        const size_t length =
            remaining > sizeof(buffer) ? sizeof(buffer) : (size_t)remaining;
        if (!storage_read_exact(
                service, offset, buffer, length, error)) {
            return false;
        }
        sha256_update(&context, buffer, length);
        service->storage.cooperate(service->storage.ctx);
        offset += (uint32_t)length;
    }
    sha256_finish(&context, digest);
    return true;
}

wallpaper_status_frame_t wallpaper_transfer_service_commit(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    uint8_t request_version, uint64_t now_seconds)
{
    if (service == NULL) {
        return error_status(
            NULL, transfer_id, WALLPAPER_ERROR_INTERNAL, 0U);
    }
    const wallpaper_error_code_t authorization =
        authorize_request(service, peer);
    if (authorization != WALLPAPER_ERROR_NONE) {
        return error_status(service, transfer_id, authorization, 0U);
    }
    if (!service->wallpaper_open || !service->staging_live ||
        transfer_id != service->transfer_id) {
        return error_status(
            service, transfer_id, WALLPAPER_ERROR_TRANSFER_NOT_FOUND,
            0U);
    }
    if (request_version != service_protocol_version(service)) {
        return error_status(
            service, transfer_id, WALLPAPER_ERROR_UNSUPPORTED_VERSION,
            service->next_offset);
    }
    wallpaper_status_frame_t expired;
    if (expire_if_needed(service, now_seconds, &expired)) {
        return expired;
    }
    if (service->disconnected) {
        return error_status(
            service, transfer_id,
            WALLPAPER_ERROR_BUSY, service->next_offset);
    }
    if (service->next_offset != service->metadata.total_length) {
        return error_status(
            service, transfer_id, WALLPAPER_ERROR_INVALID_LENGTH,
            service->next_offset);
    }
    if (!service->storage.sync(service->storage.ctx)) {
        return fail_and_invalidate(
            service, storage_error(service), service->next_offset);
    }
    uint8_t digest[WALLPAPER_SHA256_BYTES];
    wallpaper_error_code_t read_error = WALLPAPER_ERROR_INTERNAL;
    if (!staging_sha256(service, digest, &read_error)) {
        return fail_and_invalidate(
            service, read_error, service->next_offset);
    }
    if (memcmp(digest, service->metadata.sha256, sizeof(digest)) != 0) {
        return fail_and_invalidate(
            service, WALLPAPER_ERROR_IMAGE_SHA_MISMATCH,
            service->next_offset);
    }
    if (service->metadata.media_kind ==
        WALLPAPER_PROTOCOL_MEDIA_ANIMATION) {
        if (service->media_validator.validate_media == NULL) {
            return fail_and_invalidate(
                service, WALLPAPER_ERROR_INTERNAL, service->next_offset);
        }
        const wallpaper_media_validation_result_t validation =
            service->media_validator.validate_media(
                service->media_validator.ctx, &service->metadata);
        wallpaper_error_code_t validation_error = WALLPAPER_ERROR_NONE;
        if (validation == WALLPAPER_MEDIA_INVALID) {
            validation_error = WALLPAPER_ERROR_INVALID_ANIMATION;
        } else if (validation == WALLPAPER_MEDIA_RESOURCE_LIMIT) {
            validation_error = WALLPAPER_ERROR_RESOURCE_LIMIT;
        } else if (validation == WALLPAPER_MEDIA_IO) {
            validation_error = WALLPAPER_ERROR_FLASH_IO;
        } else if (validation != WALLPAPER_MEDIA_VALID) {
            validation_error = WALLPAPER_ERROR_INTERNAL;
        }
        if (validation_error != WALLPAPER_ERROR_NONE) {
            return fail_and_invalidate(
                service, validation_error, service->next_offset);
        }
    }

    uint32_t item_id = 0U;
    const wallpaper_transfer_storage_commit_result_t commit_result =
        service->storage.commit(
            service->storage.ctx, &service->metadata, &item_id);
    if (commit_result !=
        WALLPAPER_TRANSFER_STORAGE_COMMIT_SUCCEEDED) {
        const uint32_t failed_transfer_id = service->transfer_id;
        const uint32_t failed_next_offset = service->next_offset;
        const uint8_t failed_version = service_protocol_version(service);
        const wallpaper_error_code_t error = storage_error(service);
        clear_transaction(service);
        return error_status_for_version(
            service, failed_transfer_id, error,
            failed_next_offset, failed_version);
    }
    const uint32_t next_offset = service->next_offset;
    const uint32_t committed_transfer_id = service->transfer_id;
    const uint8_t committed_version = service_protocol_version(service);
    service->staging_live = false;
    clear_transaction(service);
    if (item_id == 0U) {
        return error_status_for_version(
            service, committed_transfer_id,
            WALLPAPER_ERROR_INTERNAL, next_offset, committed_version);
    }
    const uint16_t repository_count =
        service->storage.repository_count(service->storage.ctx);
    if (repository_count > service->repository_capacity) {
        return error_status_for_version(
            service, committed_transfer_id,
            WALLPAPER_ERROR_INTERNAL, next_offset, committed_version);
    }
    service->repository_count = repository_count;
    return status_with_version(status_value(
        service, WALLPAPER_OP_COMMITTED, committed_transfer_id,
        WALLPAPER_STATE_COMMITTED, WALLPAPER_ERROR_NONE,
        next_offset, 0U, item_id), committed_version);
}

wallpaper_status_frame_t wallpaper_transfer_service_abort(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    uint8_t request_version, uint64_t now_seconds)
{
    if (service == NULL) {
        return error_status(
            NULL, transfer_id, WALLPAPER_ERROR_INTERNAL, 0U);
    }
    const wallpaper_error_code_t authorization =
        authorize_request(service, peer);
    if (authorization != WALLPAPER_ERROR_NONE) {
        return error_status(service, transfer_id, authorization, 0U);
    }
    if (!service->wallpaper_open || !service->staging_live ||
        transfer_id != service->transfer_id) {
        return error_status(
            service, transfer_id, WALLPAPER_ERROR_TRANSFER_NOT_FOUND,
            0U);
    }
    if (request_version != service_protocol_version(service)) {
        return error_status(
            service, transfer_id, WALLPAPER_ERROR_UNSUPPORTED_VERSION,
            service->next_offset);
    }
    wallpaper_status_frame_t expired;
    if (expire_if_needed(service, now_seconds, &expired)) {
        return expired;
    }
    if (service->disconnected) {
        return error_status(
            service, transfer_id,
            WALLPAPER_ERROR_BUSY, service->next_offset);
    }
    const uint8_t version = service_protocol_version(service);
    const wallpaper_status_frame_t terminal = status_with_version(status_value(
        service, WALLPAPER_OP_ABORTED, transfer_id,
        WALLPAPER_STATE_ABORTED, WALLPAPER_ERROR_NONE,
        0U, 0U, 0U), version);
    if (!invalidate_staging(service, &terminal)) {
        return error_status_for_version(
            service, transfer_id, storage_error(service),
            service->next_offset, version);
    }
    return terminal;
}

bool wallpaper_transfer_service_abort_staging_only(
    wallpaper_transfer_service_t *service)
{
    if (service == NULL) {
        return false;
    }
    const uint32_t transfer_id = service->transfer_id;
    const uint8_t version = service_protocol_version(service);
    const wallpaper_status_frame_t terminal = status_with_version(status_value(
        service, WALLPAPER_OP_ABORTED, transfer_id,
        WALLPAPER_STATE_ABORTED, WALLPAPER_ERROR_NONE,
        0U, 0U, 0U), version);
    if (!service->storage.abort(service->storage.ctx)) {
        if (service->staging_live && !service->cleanup_pending) {
            service->cleanup_pending = true;
            service->grant_pending = false;
            service->pending_grant_token = 0U;
            service->window_credits = 0U;
            service->pending_cleanup_status = terminal;
        }
        return false;
    }
    clear_transaction(service);
    return true;
}

void wallpaper_transfer_service_disconnect(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint64_t now_seconds)
{
    if (service == NULL || !service->wallpaper_open ||
        !service->staging_live ||
        service->cleanup_pending ||
        service->disconnected ||
        authorize_active(service, peer) != WALLPAPER_ERROR_NONE) {
        return;
    }
    service->disconnected = true;
    service->disconnected_at_seconds = now_seconds;
}

wallpaper_status_frame_t wallpaper_transfer_service_poll(
    wallpaper_transfer_service_t *service, uint64_t now_seconds)
{
    if (service == NULL) {
        return error_status(NULL, 0U, WALLPAPER_ERROR_INTERNAL, 0U);
    }
    if (service->cleanup_pending) {
        const uint32_t transfer_id = service->transfer_id;
        const uint32_t next_offset = service->next_offset;
        const uint8_t version = service_protocol_version(service);
        const wallpaper_status_frame_t terminal =
            service->pending_cleanup_status;
        if (!service->storage.abort(service->storage.ctx)) {
            return error_status_for_version(
                service, transfer_id, storage_error(service),
                next_offset, version);
        }
        clear_transaction(service);
        return terminal;
    }
    wallpaper_status_frame_t expired;
    if (expire_if_needed(service, now_seconds, &expired)) {
        return expired;
    }
    if (service->staging_live) {
        return progress_status(service, 0U);
    }
    return error_status(
        service, 0U, WALLPAPER_ERROR_TRANSFER_NOT_FOUND, 0U);
}

bool wallpaper_transfer_service_authentication_failed(
    wallpaper_transfer_service_t *service,
    const uint8_t *identity, uint8_t identity_length,
    wallpaper_status_frame_t *status)
{
    if (service == NULL || identity == NULL || status == NULL ||
        !service->staging_live || service->cleanup_pending ||
        identity_length == 0U ||
        identity_length != service->owner_identity_length ||
        memcmp(
            identity, service->owner_identity,
            identity_length) != 0) {
        return false;
    }
    const uint32_t transfer_id = service->transfer_id;
    const uint8_t version = service_protocol_version(service);
    const wallpaper_status_frame_t terminal = status_with_version(status_value(
        service, WALLPAPER_OP_ABORTED, transfer_id,
        WALLPAPER_STATE_ABORTED, WALLPAPER_ERROR_NONE, 0U, 0U, 0U),
        version);
    if (!invalidate_staging(service, &terminal)) {
        return false;
    }
    *status = terminal;
    service->negotiated_protocol_version = WALLPAPER_PROTOCOL_VERSION_V1;
    return true;
}

wallpaper_status_frame_t wallpaper_transfer_service_factory_reset(
    wallpaper_transfer_service_t *service,
    uint16_t repository_count, uint16_t repository_capacity)
{
    if (service == NULL) {
        return error_status(NULL, 0U, WALLPAPER_ERROR_INTERNAL, 0U);
    }
    const uint32_t transfer_id = service->transfer_id;
    const uint8_t version = service_protocol_version(service);
    const wallpaper_status_frame_t terminal = status_with_version(status_value(
        service, WALLPAPER_OP_ABORTED, transfer_id,
        WALLPAPER_STATE_ABORTED, WALLPAPER_ERROR_NONE, 0U, 0U, 0U),
        version);
    if (!invalidate_staging(service, &terminal)) {
        return error_status_for_version(
            service, transfer_id, storage_error(service), 0U, version);
    }
    if (repository_capacity == 0U ||
        repository_count > repository_capacity) {
        return error_status_for_version(
            service, transfer_id, WALLPAPER_ERROR_INTERNAL, 0U, version);
    }
    service->repository_count = repository_count;
    service->repository_capacity = repository_capacity;
    const wallpaper_status_frame_t status = status_with_version(status_value(
        service, WALLPAPER_OP_ABORTED, transfer_id,
        WALLPAPER_STATE_ABORTED, WALLPAPER_ERROR_NONE, 0U, 0U, 0U),
        version);
    service->negotiated_protocol_version = WALLPAPER_PROTOCOL_VERSION_V1;
    return status;
}
