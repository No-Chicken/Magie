#include "wallpaper_rebind_journal.h"

#include <stddef.h>
#include <string.h>

#define JOURNAL_VERSION 1U
#define JOURNAL_FLAGS_OFFSET 5U
#define JOURNAL_OWNER_LENGTH_OFFSET 6U
#define JOURNAL_CANDIDATE_LENGTH_OFFSET 7U
#define JOURNAL_GENERATION_OFFSET 8U
#define JOURNAL_OWNER_OFFSET 12U
#define JOURNAL_CANDIDATE_OFFSET 44U
#define JOURNAL_OUR_SECURITY_OFFSET 76U
#define JOURNAL_PEER_SECURITY_OFFSET 153U
#define JOURNAL_CRC_OFFSET 230U
#define SEQUENCE_VERSION 1U
#define SEQUENCE_BYTES 16U
#define SEQUENCE_GENERATION_OFFSET 8U
#define SEQUENCE_CRC_OFFSET 12U

static const uint8_t k_journal_magic[4] = {
    0x45U, 0x45U, 0x52U, 0x4aU,
};
static const uint8_t k_sequence_magic[4] = {
    0x45U, 0x45U, 0x52U, 0x53U,
};

static bool kv_ready(const eebadge_kv_store_t *kv)
{
    return kv != NULL && kv->get != NULL && kv->set != NULL &&
           kv->erase != NULL && kv->commit != NULL &&
           kv->discard_pending != NULL && kv->probe != NULL;
}

static uint32_t crc32_iso_hdlc(const uint8_t *bytes, size_t length)
{
    uint32_t crc = UINT32_MAX;
    for (size_t index = 0U; index < length; ++index) {
        crc ^= bytes[index];
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            crc = (crc >> 1U) ^
                  (0xedb88320U & (uint32_t)-(int32_t)(crc & 1U));
        }
    }
    return crc ^ UINT32_MAX;
}

static void write_u16_le(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8U);
}

static uint16_t read_u16_le(const uint8_t *bytes)
{
    return (uint16_t)bytes[0] |
           (uint16_t)((uint16_t)bytes[1] << 8U);
}

static void write_u32_le(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8U);
    bytes[2] = (uint8_t)(value >> 16U);
    bytes[3] = (uint8_t)(value >> 24U);
}

static uint32_t read_u32_le(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] |
           ((uint32_t)bytes[1] << 8U) |
           ((uint32_t)bytes[2] << 16U) |
           ((uint32_t)bytes[3] << 24U);
}

static void write_u64_le(uint8_t *bytes, uint64_t value)
{
    for (unsigned index = 0U; index < 8U; ++index) {
        bytes[index] = (uint8_t)(value >> (index * 8U));
    }
}

static uint64_t read_u64_le(const uint8_t *bytes)
{
    uint64_t value = 0U;
    for (unsigned index = 0U; index < 8U; ++index) {
        value |= (uint64_t)bytes[index] << (index * 8U);
    }
    return value;
}

static bool bytes_are_zero(const uint8_t *bytes, size_t length)
{
    for (size_t index = 0U; index < length; ++index) {
        if (bytes[index] != 0U) {
            return false;
        }
    }
    return true;
}

static bool security_is_zero(
    const wallpaper_rebind_security_record_t *record)
{
    return record->peer_address_type == 0U &&
           bytes_are_zero(record->peer_address, sizeof(record->peer_address)) &&
           record->bond_count == 0U && record->key_size == 0U &&
           record->ediv == 0U && record->rand_num == 0U &&
           bytes_are_zero(record->ltk, sizeof(record->ltk)) &&
           bytes_are_zero(record->irk, sizeof(record->irk)) &&
           bytes_are_zero(record->csrk, sizeof(record->csrk)) &&
           record->sign_counter == 0U && !record->ltk_present &&
           !record->irk_present && !record->csrk_present &&
           !record->authenticated && !record->secure_connections;
}

static bool security_valid(
    const wallpaper_rebind_security_record_t *record)
{
    return record->peer_address_type <= 3U &&
           record->key_size >= 7U && record->key_size <= 16U;
}

static bool journal_record_valid(
    const wallpaper_rebind_journal_record_t *record)
{
    if (record == NULL || record->generation == 0U ||
        record->owner.length > WALLPAPER_OWNER_ID_MAX_BYTES ||
        record->candidate_owner.length == 0U ||
        record->candidate_owner.length > WALLPAPER_OWNER_ID_MAX_BYTES ||
        (record->same_identity && !record->previous_owner_present) ||
        (record->our_sec_present != record->peer_sec_present) ||
        (record->previous_owner_present != record->our_sec_present)) {
        return false;
    }
    if (record->previous_owner_present) {
        if (record->owner.length == 0U) {
            return false;
        }
    } else if (record->owner.length != 0U) {
        return false;
    }
    if (record->same_identity &&
        (record->candidate_owner.length != record->owner.length ||
         memcmp(record->candidate_owner.bytes, record->owner.bytes,
                record->owner.length) != 0)) {
        return false;
    }
    if (!record->same_identity && record->previous_owner_present &&
        record->candidate_owner.length == record->owner.length &&
        memcmp(record->candidate_owner.bytes, record->owner.bytes,
               record->owner.length) == 0) {
        return false;
    }
    if (record->our_sec_present) {
        if (!security_valid(&record->our_sec)) {
            return false;
        }
    } else if (!security_is_zero(&record->our_sec)) {
        return false;
    }
    if (record->peer_sec_present) {
        return security_valid(&record->peer_sec);
    }
    return security_is_zero(&record->peer_sec);
}

static void encode_security(
    uint8_t bytes[WALLPAPER_REBIND_SECURITY_RECORD_BYTES],
    const wallpaper_rebind_security_record_t *record)
{
    memset(bytes, 0, WALLPAPER_REBIND_SECURITY_RECORD_BYTES);
    bytes[0] = record->peer_address_type;
    memcpy(&bytes[1], record->peer_address, 6U);
    write_u16_le(&bytes[7], record->bond_count);
    bytes[9] = record->key_size;
    write_u16_le(&bytes[10], record->ediv);
    write_u64_le(&bytes[12], record->rand_num);
    memcpy(&bytes[20], record->ltk, 16U);
    bytes[36] = record->ltk_present ? 1U : 0U;
    memcpy(&bytes[37], record->irk, 16U);
    bytes[53] = record->irk_present ? 1U : 0U;
    memcpy(&bytes[54], record->csrk, 16U);
    bytes[70] = record->csrk_present ? 1U : 0U;
    write_u32_le(&bytes[71], record->sign_counter);
    bytes[75] = record->authenticated ? 1U : 0U;
    bytes[76] = record->secure_connections ? 1U : 0U;
}

static bool decode_security(
    wallpaper_rebind_security_record_t *record,
    const uint8_t bytes[WALLPAPER_REBIND_SECURITY_RECORD_BYTES])
{
    if (bytes[0] > 3U || bytes[9] < 7U || bytes[9] > 16U ||
        bytes[36] > 1U || bytes[53] > 1U || bytes[70] > 1U ||
        bytes[75] > 1U || bytes[76] > 1U) {
        return false;
    }
    memset(record, 0, sizeof(*record));
    record->peer_address_type = bytes[0];
    memcpy(record->peer_address, &bytes[1], 6U);
    record->bond_count = read_u16_le(&bytes[7]);
    record->key_size = bytes[9];
    record->ediv = read_u16_le(&bytes[10]);
    record->rand_num = read_u64_le(&bytes[12]);
    memcpy(record->ltk, &bytes[20], 16U);
    record->ltk_present = bytes[36] != 0U;
    memcpy(record->irk, &bytes[37], 16U);
    record->irk_present = bytes[53] != 0U;
    memcpy(record->csrk, &bytes[54], 16U);
    record->csrk_present = bytes[70] != 0U;
    record->sign_counter = read_u32_le(&bytes[71]);
    record->authenticated = bytes[75] != 0U;
    record->secure_connections = bytes[76] != 0U;
    return true;
}

static void encode_journal(
    uint8_t bytes[WALLPAPER_REBIND_JOURNAL_BYTES],
    const wallpaper_rebind_journal_record_t *record)
{
    memset(bytes, 0, WALLPAPER_REBIND_JOURNAL_BYTES);
    memcpy(bytes, k_journal_magic, sizeof(k_journal_magic));
    bytes[4] = JOURNAL_VERSION;
    bytes[JOURNAL_FLAGS_OFFSET] =
        (record->our_sec_present ? 1U : 0U) |
        (record->peer_sec_present ? 2U : 0U) |
        (record->owner_committed ? 4U : 0U) |
        (record->previous_owner_present ? 8U : 0U) |
        (record->same_identity ? 16U : 0U);
    bytes[JOURNAL_OWNER_LENGTH_OFFSET] = record->owner.length;
    bytes[JOURNAL_CANDIDATE_LENGTH_OFFSET] =
        record->candidate_owner.length;
    write_u32_le(&bytes[JOURNAL_GENERATION_OFFSET], record->generation);
    memcpy(
        &bytes[JOURNAL_OWNER_OFFSET], record->owner.bytes,
        record->owner.length);
    memcpy(
        &bytes[JOURNAL_CANDIDATE_OFFSET],
        record->candidate_owner.bytes, record->candidate_owner.length);
    if (record->our_sec_present) {
        encode_security(
            &bytes[JOURNAL_OUR_SECURITY_OFFSET], &record->our_sec);
    }
    if (record->peer_sec_present) {
        encode_security(
            &bytes[JOURNAL_PEER_SECURITY_OFFSET], &record->peer_sec);
    }
    write_u32_le(
        &bytes[JOURNAL_CRC_OFFSET],
        crc32_iso_hdlc(bytes, JOURNAL_CRC_OFFSET));
}

static bool decode_journal(
    wallpaper_rebind_journal_record_t *record,
    const uint8_t bytes[WALLPAPER_REBIND_JOURNAL_BYTES])
{
    const uint8_t flags = bytes[JOURNAL_FLAGS_OFFSET];
    const uint8_t owner_length = bytes[JOURNAL_OWNER_LENGTH_OFFSET];
    const uint8_t candidate_length =
        bytes[JOURNAL_CANDIDATE_LENGTH_OFFSET];
    const uint32_t generation =
        read_u32_le(&bytes[JOURNAL_GENERATION_OFFSET]);
    if (memcmp(bytes, k_journal_magic, sizeof(k_journal_magic)) != 0 ||
        bytes[4] != JOURNAL_VERSION || (flags & (uint8_t)~0x1fU) != 0U ||
        owner_length > WALLPAPER_OWNER_ID_MAX_BYTES ||
        candidate_length == 0U ||
        candidate_length > WALLPAPER_OWNER_ID_MAX_BYTES ||
        generation == 0U ||
        !bytes_are_zero(
            &bytes[JOURNAL_OWNER_OFFSET + owner_length],
            WALLPAPER_OWNER_ID_MAX_BYTES - owner_length) ||
        !bytes_are_zero(
            &bytes[JOURNAL_CANDIDATE_OFFSET + candidate_length],
            WALLPAPER_OWNER_ID_MAX_BYTES - candidate_length) ||
        read_u32_le(&bytes[JOURNAL_CRC_OFFSET]) !=
            crc32_iso_hdlc(bytes, JOURNAL_CRC_OFFSET)) {
        return false;
    }
    const bool previous_owner_present = (flags & 8U) != 0U;
    const bool same_identity = (flags & 16U) != 0U;
    const uint8_t snapshot_flags = flags & 3U;
    if ((previous_owner_present && owner_length == 0U) ||
        (!previous_owner_present && owner_length != 0U) ||
        (same_identity && !previous_owner_present) ||
        (same_identity &&
         (candidate_length != owner_length ||
          memcmp(&bytes[JOURNAL_CANDIDATE_OFFSET],
                 &bytes[JOURNAL_OWNER_OFFSET], owner_length) != 0)) ||
        (!same_identity && previous_owner_present &&
         candidate_length == owner_length &&
         memcmp(&bytes[JOURNAL_CANDIDATE_OFFSET],
                &bytes[JOURNAL_OWNER_OFFSET], owner_length) == 0) ||
        (snapshot_flags != 0U && snapshot_flags != 3U) ||
        (previous_owner_present && snapshot_flags != 3U) ||
        (!previous_owner_present && snapshot_flags != 0U)) {
        return false;
    }
    if (((flags & 1U) == 0U &&
         !bytes_are_zero(
             &bytes[JOURNAL_OUR_SECURITY_OFFSET],
             WALLPAPER_REBIND_SECURITY_RECORD_BYTES)) ||
        ((flags & 2U) == 0U &&
         !bytes_are_zero(
             &bytes[JOURNAL_PEER_SECURITY_OFFSET],
             WALLPAPER_REBIND_SECURITY_RECORD_BYTES))) {
        return false;
    }

    wallpaper_rebind_journal_record_t decoded = {0};
    decoded.generation = generation;
    decoded.owner.length = owner_length;
    memcpy(
        decoded.owner.bytes, &bytes[JOURNAL_OWNER_OFFSET],
        owner_length);
    decoded.candidate_owner.length = candidate_length;
    memcpy(
        decoded.candidate_owner.bytes,
        &bytes[JOURNAL_CANDIDATE_OFFSET], candidate_length);
    decoded.our_sec_present = (flags & 1U) != 0U;
    decoded.peer_sec_present = (flags & 2U) != 0U;
    decoded.owner_committed = (flags & 4U) != 0U;
    decoded.previous_owner_present = previous_owner_present;
    decoded.same_identity = same_identity;
    if (decoded.our_sec_present &&
        !decode_security(
            &decoded.our_sec, &bytes[JOURNAL_OUR_SECURITY_OFFSET])) {
        return false;
    }
    if (decoded.peer_sec_present &&
        !decode_security(
            &decoded.peer_sec, &bytes[JOURNAL_PEER_SECURITY_OFFSET])) {
        return false;
    }
    *record = decoded;
    return true;
}

static void discard_pending(const eebadge_kv_store_t *kv)
{
    (void)kv->discard_pending(kv->ctx);
}

static void encode_sequence(
    uint8_t bytes[SEQUENCE_BYTES], uint32_t generation)
{
    memset(bytes, 0, SEQUENCE_BYTES);
    memcpy(bytes, k_sequence_magic, sizeof(k_sequence_magic));
    bytes[4] = SEQUENCE_VERSION;
    write_u32_le(&bytes[SEQUENCE_GENERATION_OFFSET], generation);
    write_u32_le(
        &bytes[SEQUENCE_CRC_OFFSET],
        crc32_iso_hdlc(bytes, SEQUENCE_CRC_OFFSET));
}

static bool decode_sequence(
    const uint8_t bytes[SEQUENCE_BYTES], uint32_t *generation)
{
    const uint32_t decoded =
        read_u32_le(&bytes[SEQUENCE_GENERATION_OFFSET]);
    if (memcmp(bytes, k_sequence_magic, sizeof(k_sequence_magic)) != 0 ||
        bytes[4] != SEQUENCE_VERSION ||
        !bytes_are_zero(&bytes[5], 3U) || decoded == 0U ||
        read_u32_le(&bytes[SEQUENCE_CRC_OFFSET]) !=
            crc32_iso_hdlc(bytes, SEQUENCE_CRC_OFFSET)) {
        return false;
    }
    *generation = decoded;
    return true;
}

static bool read_sequence(
    const eebadge_kv_store_t *kv, uint32_t *generation, bool *present)
{
    const eebadge_kv_probe_result_t probe =
        kv->probe(kv->ctx, WALLPAPER_REBIND_SEQUENCE_KEY);
    if (probe == EEBADGE_PROBE_ABSENT) {
        *generation = 0U;
        *present = false;
        return true;
    }
    if (probe != EEBADGE_PROBE_PRESENT) {
        return false;
    }
    uint8_t bytes[SEQUENCE_BYTES] = {0};
    size_t read_length = sizeof(bytes);
    if (!kv->get(
            kv->ctx, WALLPAPER_REBIND_SEQUENCE_KEY,
            bytes, &read_length) || read_length != sizeof(bytes) ||
        !decode_sequence(bytes, generation)) {
        return false;
    }
    *present = true;
    return true;
}

bool wallpaper_rebind_journal_clear(const eebadge_kv_store_t *kv)
{
    if (!kv_ready(kv)) {
        return false;
    }
    if (!kv->erase(kv->ctx, WALLPAPER_REBIND_JOURNAL_KEY) ||
        !kv->commit(kv->ctx)) {
        discard_pending(kv);
        return false;
    }
    if (kv->probe(kv->ctx, WALLPAPER_REBIND_JOURNAL_KEY) !=
        EEBADGE_PROBE_ABSENT) {
        discard_pending(kv);
        return false;
    }
    return true;
}

bool wallpaper_rebind_journal_factory_reset(const eebadge_kv_store_t *kv)
{
    if (!kv_ready(kv)) {
        return false;
    }
    if (!kv->erase(kv->ctx, WALLPAPER_REBIND_JOURNAL_KEY) ||
        !kv->erase(kv->ctx, WALLPAPER_REBIND_SEQUENCE_KEY) ||
        !kv->commit(kv->ctx)) {
        discard_pending(kv);
        return false;
    }
    if (kv->probe(kv->ctx, WALLPAPER_REBIND_JOURNAL_KEY) !=
            EEBADGE_PROBE_ABSENT ||
        kv->probe(kv->ctx, WALLPAPER_REBIND_SEQUENCE_KEY) !=
            EEBADGE_PROBE_ABSENT) {
        discard_pending(kv);
        return false;
    }
    return true;
}

bool wallpaper_rebind_journal_open(
    const eebadge_kv_store_t *kv,
    wallpaper_rebind_journal_record_t *record, bool *present)
{
    if (!kv_ready(kv) || record == NULL || present == NULL) {
        return false;
    }
    const eebadge_kv_probe_result_t probe = kv->probe(
        kv->ctx, WALLPAPER_REBIND_JOURNAL_KEY);
    if (probe == EEBADGE_PROBE_ABSENT) {
        memset(record, 0, sizeof(*record));
        *present = false;
        return true;
    }
    if (probe != EEBADGE_PROBE_PRESENT) {
        return false;
    }

    uint8_t bytes[WALLPAPER_REBIND_JOURNAL_BYTES] = {0};
    size_t read_length = sizeof(bytes);
    if (!kv->get(
            kv->ctx, WALLPAPER_REBIND_JOURNAL_KEY,
            bytes, &read_length) ||
        read_length != sizeof(bytes)) {
        return false;
    }

    wallpaper_rebind_journal_record_t decoded = {0};
    if (!decode_journal(&decoded, bytes)) {
        return false;
    }
    uint32_t sequence_generation = 0U;
    bool sequence_present = false;
    if (!read_sequence(kv, &sequence_generation, &sequence_present) ||
        !sequence_present || sequence_generation != decoded.generation) {
        return false;
    }
    *record = decoded;
    *present = true;
    return true;
}

bool wallpaper_rebind_journal_next_generation(
    const eebadge_kv_store_t *kv, uint32_t *generation)
{
    if (!kv_ready(kv) || generation == NULL) {
        return false;
    }
    uint32_t current = 0U;
    bool present = false;
    if (!read_sequence(kv, &current, &present) ||
        (present && current == UINT32_MAX)) {
        return false;
    }
    const uint32_t next = present ? current + 1U : 1U;
    uint8_t bytes[SEQUENCE_BYTES];
    encode_sequence(bytes, next);
    if (!kv->set(
            kv->ctx, WALLPAPER_REBIND_SEQUENCE_KEY,
            bytes, sizeof(bytes)) ||
        !kv->commit(kv->ctx)) {
        discard_pending(kv);
        return false;
    }
    uint8_t readback[SEQUENCE_BYTES + 1U] = {0};
    size_t readback_length = sizeof(readback);
    if (!kv->get(
            kv->ctx, WALLPAPER_REBIND_SEQUENCE_KEY,
            readback, &readback_length) ||
        readback_length != sizeof(bytes) ||
        memcmp(readback, bytes, sizeof(bytes)) != 0) {
        discard_pending(kv);
        return false;
    }
    *generation = next;
    return true;
}

bool wallpaper_rebind_journal_write_verified(
    const eebadge_kv_store_t *kv,
    const wallpaper_rebind_journal_record_t *record)
{
    if (!kv_ready(kv) || !journal_record_valid(record)) {
        return false;
    }
    uint8_t bytes[WALLPAPER_REBIND_JOURNAL_BYTES];
    encode_journal(bytes, record);
    if (!kv->set(
            kv->ctx, WALLPAPER_REBIND_JOURNAL_KEY,
            bytes, sizeof(bytes)) ||
        !kv->commit(kv->ctx)) {
        discard_pending(kv);
        return false;
    }

    uint8_t readback[WALLPAPER_REBIND_JOURNAL_BYTES + 1U] = {0};
    size_t readback_length = sizeof(readback);
    if (!kv->get(
            kv->ctx, WALLPAPER_REBIND_JOURNAL_KEY,
            readback, &readback_length) ||
        readback_length != sizeof(bytes) ||
        memcmp(readback, bytes, sizeof(bytes)) != 0) {
        discard_pending(kv);
        return false;
    }
    return true;
}

bool wallpaper_rebind_journal_mark_owner_committed_verified(
    const eebadge_kv_store_t *kv)
{
    wallpaper_rebind_journal_record_t prepared = {0};
    bool present = false;
    if (!wallpaper_rebind_journal_open(kv, &prepared, &present) ||
        !present || prepared.owner_committed) {
        return false;
    }

    wallpaper_rebind_journal_record_t committed = prepared;
    committed.owner_committed = true;
    return wallpaper_rebind_journal_write_verified(kv, &committed);
}
