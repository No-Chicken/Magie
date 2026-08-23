#include "wallpaper_manifest.h"

#include <stdio.h>
#include <string.h>

#include "eebadge/storage.h"

#define WALLPAPER_MANIFEST_MAGIC UINT32_C(0x57504d46)
#define WALLPAPER_MANIFEST_VERSION_V1 UINT16_C(1)
#define WALLPAPER_MANIFEST_VERSION_V2 UINT16_C(2)

static uint32_t crc32(const uint8_t *bytes, size_t length)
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

static void put_u16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8U);
}

static void put_u32(uint8_t *bytes, uint32_t value)
{
    for (unsigned index = 0U; index < 4U; ++index) {
        bytes[index] = (uint8_t)(value >> (index * 8U));
    }
}

static void put_u64(uint8_t *bytes, uint64_t value)
{
    for (unsigned index = 0U; index < 8U; ++index) {
        bytes[index] = (uint8_t)(value >> (index * 8U));
    }
}

static uint16_t get_u16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] | (uint16_t)bytes[1] << 8U);
}

static uint32_t get_u32(const uint8_t *bytes)
{
    uint32_t value = 0U;
    for (unsigned index = 0U; index < 4U; ++index) {
        value |= (uint32_t)bytes[index] << (index * 8U);
    }
    return value;
}

static uint64_t get_u64(const uint8_t *bytes)
{
    uint64_t value = 0U;
    for (unsigned index = 0U; index < 8U; ++index) {
        value |= (uint64_t)bytes[index] << (index * 8U);
    }
    return value;
}

static bool canonical_string(
    const char *text, size_t capacity, bool allow_empty)
{
    if (!allow_empty && text[0] == '\0') {
        return false;
    }
    const char *terminator = memchr(text, '\0', capacity);
    if (terminator == NULL) {
        return false;
    }
    const size_t used = (size_t)(terminator - text) + 1U;
    for (size_t index = used; index < capacity; ++index) {
        if (text[index] != '\0') {
            return false;
        }
    }
    return true;
}

static bool canonical_item_key(const char *key, uint32_t item_id)
{
    if (!canonical_string(
            key, WALLPAPER_MANIFEST_BLOB_KEY_BYTES, false) ||
        !eebadge_storage_key_is_valid(key)) {
        return false;
    }
    char expected[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
    const int written = snprintf(
        expected, sizeof(expected), "wp_%08lu.bin", (unsigned long)item_id);
    return written > 0 && (size_t)written < sizeof(expected) &&
           strcmp(key, expected) == 0;
}

static const wallpaper_repository_media_t k_static_media = {
    .kind = WALLPAPER_MEDIA_STATIC,
    .package_version = 0U,
    .frame_count = 1U,
    .duration_ticks = 0U,
};

bool wallpaper_repository_media_is_semantically_valid(
    const wallpaper_repository_media_t *media, size_t byte_length)
{
    if (media == NULL || byte_length == 0U || byte_length > UINT32_MAX) {
        return false;
    }
    if (media->kind == WALLPAPER_MEDIA_STATIC) {
        return media->package_version == 0U && media->frame_count == 1U &&
               media->duration_ticks == 0U &&
               byte_length == WALLPAPER_REPOSITORY_STATIC_BYTES;
    }
    return media->kind == WALLPAPER_MEDIA_ANIMATION &&
           media->package_version ==
               WALLPAPER_REPOSITORY_ANIMATION_PACKAGE_VERSION &&
           byte_length >= WALLPAPER_REPOSITORY_ANIMATION_MIN_BYTES &&
           byte_length <= WALLPAPER_REPOSITORY_ANIMATION_MAX_BYTES &&
           media->frame_count >=
               WALLPAPER_REPOSITORY_ANIMATION_MIN_FRAMES &&
           media->frame_count <=
               WALLPAPER_REPOSITORY_ANIMATION_MAX_FRAMES &&
           media->duration_ticks >=
               (uint32_t)media->frame_count *
                   WALLPAPER_REPOSITORY_ANIMATION_MIN_FRAME_TICKS &&
           media->duration_ticks <=
               WALLPAPER_REPOSITORY_ANIMATION_MAX_DURATION_TICKS;
}

static void normalize_legacy_static_media(wallpaper_manifest_t *manifest)
{
    for (size_t index = 0U; index < manifest->item_count; ++index) {
        if (manifest->items[index].media.kind == 0U) {
            manifest->items[index].media = k_static_media;
        }
    }
}

void wallpaper_manifest_initialize(wallpaper_manifest_t *manifest)
{
    if (manifest != NULL) {
        memset(manifest, 0, sizeof(*manifest));
        manifest->next_item_id = 1U;
    }
}

static bool manifest_is_semantically_valid(
    const wallpaper_manifest_t *manifest)
{
    if (manifest == NULL ||
        manifest->item_count > WALLPAPER_MANIFEST_MAX_ITEMS ||
        manifest->next_item_id == 0U ||
        (manifest->generation == 0U &&
         (manifest->item_count != 0U || manifest->next_item_id != 1U))) {
        return false;
    }
    uint32_t previous = 0U;
    for (size_t index = 0U; index < manifest->item_count; ++index) {
        const wallpaper_manifest_item_t *item = &manifest->items[index];
        if (item->item_id == 0U || item->item_id <= previous ||
            item->byte_length == 0U ||
            !canonical_string(item->title, sizeof(item->title), false) ||
            !canonical_string(item->subtitle, sizeof(item->subtitle), true) ||
            !canonical_item_key(item->blob_key, item->item_id) ||
            !wallpaper_repository_media_is_semantically_valid(
                &item->media, item->byte_length)) {
            return false;
        }
        previous = item->item_id;
    }
    return manifest->item_count == 0U ||
           manifest->next_item_id > previous;
}

bool wallpaper_manifest_is_semantically_valid(
    const wallpaper_manifest_t *manifest)
{
    return manifest_is_semantically_valid(manifest);
}

static bool same_content(
    const wallpaper_manifest_item_t *left,
    const wallpaper_manifest_item_t *right)
{
    return left->byte_length == right->byte_length &&
           memcmp(left->digest, right->digest,
                  sizeof(left->digest)) == 0;
}

bool wallpaper_manifest_merge_content_duplicates(
    wallpaper_manifest_t *manifest)
{
    if (!wallpaper_manifest_is_semantically_valid(manifest)) {
        return false;
    }
    bool changed = false;
    for (size_t keep = 0U; keep < manifest->item_count; ++keep) {
        size_t candidate = keep + 1U;
        while (candidate < manifest->item_count) {
            if (!same_content(
                    &manifest->items[keep],
                    &manifest->items[candidate])) {
                ++candidate;
                continue;
            }
            wallpaper_manifest_item_t latest =
                manifest->items[candidate];
            memcpy(
                manifest->items[keep].title, latest.title,
                sizeof(manifest->items[keep].title));
            memcpy(
                manifest->items[keep].subtitle, latest.subtitle,
                sizeof(manifest->items[keep].subtitle));
            manifest->items[keep].media = latest.media;
            memmove(
                &manifest->items[candidate],
                &manifest->items[candidate + 1U],
                (manifest->item_count - candidate - 1U) *
                    sizeof(manifest->items[0]));
            manifest->item_count--;
            memset(
                &manifest->items[manifest->item_count], 0,
                sizeof(manifest->items[0]));
            changed = true;
        }
    }
    return changed;
}

bool wallpaper_manifest_encode(
    const wallpaper_manifest_t *manifest, uint8_t *bytes, size_t *length)
{
    if (length == NULL) {
        return false;
    }
    if (bytes == NULL || *length < WALLPAPER_MANIFEST_SERIALIZED_BYTES) {
        *length = WALLPAPER_MANIFEST_SERIALIZED_BYTES;
        return false;
    }
    if (manifest == NULL) {
        return false;
    }
    wallpaper_manifest_t encoded = *manifest;
    normalize_legacy_static_media(&encoded);
    if (!wallpaper_manifest_is_semantically_valid(&encoded)) {
        return false;
    }
    memset(bytes, 0, WALLPAPER_MANIFEST_SERIALIZED_BYTES);
    put_u32(&bytes[0], WALLPAPER_MANIFEST_MAGIC);
    put_u16(&bytes[4], WALLPAPER_MANIFEST_VERSION_V2);
    put_u16(&bytes[6], encoded.item_count);
    put_u64(&bytes[8], encoded.generation);
    put_u32(&bytes[16], encoded.next_item_id);
    for (size_t index = 0U; index < encoded.item_count; ++index) {
        const wallpaper_manifest_item_t *item = &encoded.items[index];
        uint8_t *record = &bytes[
            WALLPAPER_MANIFEST_HEADER_BYTES +
            index * WALLPAPER_MANIFEST_ITEM_BYTES];
        put_u32(&record[0], item->item_id);
        put_u32(&record[4], item->byte_length);
        memcpy(&record[8], item->title, sizeof(item->title));
        memcpy(&record[40], item->subtitle, sizeof(item->subtitle));
        memcpy(&record[88], item->blob_key, sizeof(item->blob_key));
        memcpy(&record[120], item->digest, sizeof(item->digest));
        record[152] = item->media.kind;
        record[153] = item->media.package_version;
        put_u16(&record[154], item->media.frame_count);
        put_u32(&record[156], item->media.duration_ticks);
    }
    put_u32(
        &bytes[WALLPAPER_MANIFEST_CRC_OFFSET],
        crc32(bytes, WALLPAPER_MANIFEST_SERIALIZED_BYTES));
    *length = WALLPAPER_MANIFEST_SERIALIZED_BYTES;
    return true;
}

bool wallpaper_manifest_decode(
    wallpaper_manifest_t *manifest, const uint8_t *bytes, size_t length)
{
    if (manifest == NULL || bytes == NULL ||
        length < WALLPAPER_MANIFEST_HEADER_BYTES ||
        get_u32(&bytes[0]) != WALLPAPER_MANIFEST_MAGIC) {
        return false;
    }
    const uint16_t version = get_u16(&bytes[4]);
    const size_t item_bytes = version == WALLPAPER_MANIFEST_VERSION_V1
        ? WALLPAPER_MANIFEST_V1_ITEM_BYTES : WALLPAPER_MANIFEST_ITEM_BYTES;
    const size_t crc_offset = WALLPAPER_MANIFEST_HEADER_BYTES +
        WALLPAPER_MANIFEST_MAX_ITEMS * item_bytes;
    const size_t serialized_bytes = crc_offset + 4U;
    if ((version != WALLPAPER_MANIFEST_VERSION_V1 &&
         version != WALLPAPER_MANIFEST_VERSION_V2) ||
        length != serialized_bytes) {
        return false;
    }
    uint8_t canonical[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    memcpy(canonical, bytes, serialized_bytes);
    const uint32_t expected = get_u32(&canonical[crc_offset]);
    put_u32(&canonical[crc_offset], 0U);
    if (crc32(canonical, serialized_bytes) != expected) {
        return false;
    }
    wallpaper_manifest_t decoded;
    memset(&decoded, 0, sizeof(decoded));
    decoded.item_count = get_u16(&bytes[6]);
    decoded.generation = get_u64(&bytes[8]);
    decoded.next_item_id = get_u32(&bytes[16]);
    if (decoded.item_count > WALLPAPER_MANIFEST_MAX_ITEMS) {
        return false;
    }
    const size_t unused_offset =
        WALLPAPER_MANIFEST_HEADER_BYTES +
        decoded.item_count * item_bytes;
    for (size_t index = unused_offset;
         index < crc_offset; ++index) {
        if (bytes[index] != 0U) {
            return false;
        }
    }
    for (size_t index = 0U; index < decoded.item_count; ++index) {
        wallpaper_manifest_item_t *item = &decoded.items[index];
        const uint8_t *record = &bytes[
            WALLPAPER_MANIFEST_HEADER_BYTES +
            index * item_bytes];
        item->item_id = get_u32(&record[0]);
        item->byte_length = get_u32(&record[4]);
        memcpy(item->title, &record[8], sizeof(item->title));
        memcpy(item->subtitle, &record[40], sizeof(item->subtitle));
        memcpy(item->blob_key, &record[88], sizeof(item->blob_key));
        memcpy(item->digest, &record[120], sizeof(item->digest));
        if (version == WALLPAPER_MANIFEST_VERSION_V1) {
            item->media = k_static_media;
        } else {
            item->media.kind = record[152];
            item->media.package_version = record[153];
            item->media.frame_count = get_u16(&record[154]);
            item->media.duration_ticks = get_u32(&record[156]);
        }
    }
    if (!manifest_is_semantically_valid(&decoded)) {
        return false;
    }
    *manifest = decoded;
    return true;
}
