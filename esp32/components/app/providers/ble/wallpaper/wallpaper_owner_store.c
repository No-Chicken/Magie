#include "wallpaper_owner_store.h"

#include <stddef.h>
#include <string.h>

#define WALLPAPER_OWNER_RECORD_BYTES 44U
#define WALLPAPER_OWNER_RECORD_VERSION 1U
#define WALLPAPER_OWNER_RECORD_CRC_OFFSET 40U

static const uint8_t k_owner_magic[4] = {
    0x45U, 0x45U, 0x4fU, 0x57U,
};

static bool kv_ready(const eebadge_kv_store_t *kv)
{
    return kv != NULL && kv->probe != NULL && kv->get != NULL &&
           kv->set != NULL &&
           kv->erase != NULL && kv->commit != NULL &&
           kv->discard_pending != NULL;
}

static void fault_after_mutation(wallpaper_owner_store_t *store)
{
    (void)store->kv.discard_pending(store->kv.ctx);
    store->usable = false;
    store->faulted = true;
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

static bool identity_valid(wallpaper_owner_identity_t identity)
{
    return identity.length > 0U &&
           identity.length <= WALLPAPER_OWNER_ID_MAX_BYTES;
}

static bool security_valid(wallpaper_owner_security_t security)
{
    return security.encrypted && security.authenticated &&
           security.bonded && security.secure_connections;
}

static void encode_record(
    uint8_t record[WALLPAPER_OWNER_RECORD_BYTES],
    wallpaper_owner_identity_t identity)
{
    memset(record, 0, WALLPAPER_OWNER_RECORD_BYTES);
    memcpy(record, k_owner_magic, sizeof(k_owner_magic));
    record[4] = WALLPAPER_OWNER_RECORD_VERSION;
    record[5] = identity.length;
    memcpy(&record[8], identity.bytes, identity.length);
    write_u32_le(
        &record[WALLPAPER_OWNER_RECORD_CRC_OFFSET],
        crc32_iso_hdlc(record, WALLPAPER_OWNER_RECORD_CRC_OFFSET));
}

static bool decode_record(
    wallpaper_owner_identity_t *identity,
    const uint8_t record[WALLPAPER_OWNER_RECORD_BYTES])
{
    if (memcmp(record, k_owner_magic, sizeof(k_owner_magic)) != 0 ||
        record[4] != WALLPAPER_OWNER_RECORD_VERSION ||
        record[5] == 0U ||
        record[5] > WALLPAPER_OWNER_ID_MAX_BYTES ||
        record[6] != 0U || record[7] != 0U ||
        read_u32_le(&record[WALLPAPER_OWNER_RECORD_CRC_OFFSET]) !=
            crc32_iso_hdlc(record, WALLPAPER_OWNER_RECORD_CRC_OFFSET)) {
        return false;
    }
    for (size_t index = 8U + record[5];
         index < WALLPAPER_OWNER_RECORD_CRC_OFFSET; ++index) {
        if (record[index] != 0U) {
            return false;
        }
    }
    memset(identity, 0, sizeof(*identity));
    identity->length = record[5];
    memcpy(identity->bytes, &record[8], identity->length);
    return true;
}

bool wallpaper_owner_store_open(
    wallpaper_owner_store_t *store, const eebadge_kv_store_t *kv)
{
    if (store == NULL || !kv_ready(kv)) {
        return false;
    }
    memset(store, 0, sizeof(*store));
    store->kv = *kv;

    uint8_t record[WALLPAPER_OWNER_RECORD_BYTES] = {0};
    size_t length = sizeof(record);
    const eebadge_kv_probe_result_t probe = store->kv.probe(
        store->kv.ctx, WALLPAPER_OWNER_STORE_KEY);
    if (probe == EEBADGE_PROBE_ABSENT) {
        store->usable = true;
        return true;
    }
    if (probe != EEBADGE_PROBE_PRESENT ||
        !store->kv.get(
            store->kv.ctx, WALLPAPER_OWNER_STORE_KEY, record, &length)) {
        memset(store, 0, sizeof(*store));
        return false;
    }
    if (length != sizeof(record) ||
        !decode_record(&store->owner, record)) {
        memset(store, 0, sizeof(*store));
        return false;
    }
    store->has_owner = true;
    store->usable = true;
    return true;
}

bool wallpaper_owner_store_has_owner(
    const wallpaper_owner_store_t *store)
{
    return wallpaper_owner_store_status(store) ==
           WALLPAPER_OWNER_STORE_OWNED;
}

wallpaper_owner_store_status_t wallpaper_owner_store_status(
    const wallpaper_owner_store_t *store)
{
    if (store == NULL || !store->usable || store->faulted) {
        return WALLPAPER_OWNER_STORE_UNUSABLE;
    }
    return store->has_owner
               ? WALLPAPER_OWNER_STORE_OWNED
               : WALLPAPER_OWNER_STORE_UNOWNED;
}

bool wallpaper_owner_store_matches(
    const wallpaper_owner_store_t *store,
    wallpaper_owner_identity_t identity)
{
    return wallpaper_owner_store_status(store) ==
               WALLPAPER_OWNER_STORE_OWNED &&
           identity_valid(identity) &&
           identity.length == store->owner.length &&
           memcmp(
               identity.bytes, store->owner.bytes,
               identity.length) == 0;
}

bool wallpaper_owner_store_get(
    const wallpaper_owner_store_t *store,
    wallpaper_owner_identity_t *owner)
{
    if (owner == NULL || wallpaper_owner_store_status(store) !=
                             WALLPAPER_OWNER_STORE_OWNED) {
        return false;
    }
    *owner = store->owner;
    return true;
}

bool wallpaper_owner_store_replace(
    wallpaper_owner_store_t *store,
    const wallpaper_owner_identity_t *expected_owner,
    const wallpaper_owner_identity_t *new_owner,
    wallpaper_owner_security_t security)
{
    if (wallpaper_owner_store_status(store) ==
            WALLPAPER_OWNER_STORE_UNUSABLE ||
        new_owner == NULL ||
        !identity_valid(*new_owner) || !security_valid(security)) {
        return false;
    }
    if (store->has_owner) {
        if (expected_owner == NULL ||
            !wallpaper_owner_store_matches(store, *expected_owner)) {
            return false;
        }
    } else if (expected_owner != NULL) {
        return false;
    }

    uint8_t record[WALLPAPER_OWNER_RECORD_BYTES];
    encode_record(record, *new_owner);
    uint8_t readback[WALLPAPER_OWNER_RECORD_BYTES] = {0};
    size_t readback_length = sizeof(readback);
    if (!store->kv.set(
            store->kv.ctx, WALLPAPER_OWNER_STORE_KEY,
            record, sizeof(record)) ||
        !store->kv.get(
            store->kv.ctx, WALLPAPER_OWNER_STORE_KEY,
            readback, &readback_length) ||
        readback_length != sizeof(readback) ||
        memcmp(readback, record, sizeof(record)) != 0 ||
        !store->kv.commit(store->kv.ctx)) {
        fault_after_mutation(store);
        return false;
    }
    memset(readback, 0, sizeof(readback));
    readback_length = sizeof(readback);
    if (!store->kv.get(
            store->kv.ctx, WALLPAPER_OWNER_STORE_KEY,
            readback, &readback_length) ||
        readback_length != sizeof(readback) ||
        memcmp(readback, record, sizeof(record)) != 0) {
        fault_after_mutation(store);
        return false;
    }
    store->owner = *new_owner;
    store->has_owner = true;
    return true;
}

wallpaper_owner_decision_t wallpaper_owner_store_authorize(
    wallpaper_owner_store_t *store,
    wallpaper_owner_identity_t identity,
    wallpaper_owner_security_t security)
{
    if (store == NULL) {
        return WALLPAPER_OWNER_DECISION_AUTH_REQUIRED;
    }
    if (wallpaper_owner_store_status(store) ==
        WALLPAPER_OWNER_STORE_UNUSABLE) {
        return WALLPAPER_OWNER_DECISION_STORAGE_ERROR;
    }
    if (!identity_valid(identity) ||
        !security_valid(security)) {
        return WALLPAPER_OWNER_DECISION_AUTH_REQUIRED;
    }
    if (store->has_owner) {
        return wallpaper_owner_store_matches(store, identity)
                   ? WALLPAPER_OWNER_DECISION_OWNER
                   : WALLPAPER_OWNER_DECISION_NOT_OWNER;
    }

    if (!wallpaper_owner_store_replace(
            store, NULL, &identity, security)) {
        return WALLPAPER_OWNER_DECISION_STORAGE_ERROR;
    }
    return WALLPAPER_OWNER_DECISION_CLAIMED;
}

bool wallpaper_owner_store_factory_reset(wallpaper_owner_store_t *store)
{
    if (store == NULL || wallpaper_owner_store_status(store) ==
                             WALLPAPER_OWNER_STORE_UNUSABLE) {
        return false;
    }
    if (!store->kv.erase(store->kv.ctx, WALLPAPER_OWNER_STORE_KEY)) {
        fault_after_mutation(store);
        return false;
    }
    if (!store->kv.commit(store->kv.ctx)) {
        fault_after_mutation(store);
        return false;
    }
    if (store->kv.probe(store->kv.ctx, WALLPAPER_OWNER_STORE_KEY) !=
        EEBADGE_PROBE_ABSENT) {
        fault_after_mutation(store);
        return false;
    }
    memset(&store->owner, 0, sizeof(store->owner));
    store->has_owner = false;
    return true;
}
