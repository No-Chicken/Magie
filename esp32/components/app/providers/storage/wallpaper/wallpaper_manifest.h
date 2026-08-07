#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WALLPAPER_MANIFEST_MAX_ITEMS 8U
#define WALLPAPER_MANIFEST_TITLE_BYTES 32U
#define WALLPAPER_MANIFEST_SUBTITLE_BYTES 48U
#define WALLPAPER_MANIFEST_BLOB_KEY_BYTES 32U
#define WALLPAPER_MANIFEST_DIGEST_BYTES 32U
#define WALLPAPER_MANIFEST_V1_ITEM_BYTES 152U
#define WALLPAPER_MANIFEST_ITEM_BYTES 160U
#define WALLPAPER_MANIFEST_HEADER_BYTES 20U
#define WALLPAPER_MANIFEST_V1_CRC_OFFSET \
    (WALLPAPER_MANIFEST_HEADER_BYTES + \
     WALLPAPER_MANIFEST_MAX_ITEMS * WALLPAPER_MANIFEST_V1_ITEM_BYTES)
#define WALLPAPER_MANIFEST_V1_SERIALIZED_BYTES \
    (WALLPAPER_MANIFEST_V1_CRC_OFFSET + 4U)
#define WALLPAPER_MANIFEST_CRC_OFFSET \
    (WALLPAPER_MANIFEST_HEADER_BYTES + \
     WALLPAPER_MANIFEST_MAX_ITEMS * WALLPAPER_MANIFEST_ITEM_BYTES)
#define WALLPAPER_MANIFEST_SERIALIZED_BYTES \
    (WALLPAPER_MANIFEST_CRC_OFFSET + 4U)
#define WALLPAPER_MANIFEST_ITEM0_TITLE_OFFSET \
    (WALLPAPER_MANIFEST_HEADER_BYTES + 8U)
#define WALLPAPER_MANIFEST_ITEM0_BLOB_KEY_OFFSET \
    (WALLPAPER_MANIFEST_ITEM0_TITLE_OFFSET + \
     WALLPAPER_MANIFEST_TITLE_BYTES + WALLPAPER_MANIFEST_SUBTITLE_BYTES)

typedef enum {
    WALLPAPER_MEDIA_STATIC = 1,
    WALLPAPER_MEDIA_ANIMATION = 2,
} wallpaper_media_kind_t;

typedef struct {
    uint8_t kind;
    uint8_t package_version;
    uint16_t frame_count;
    uint32_t duration_ticks;
} wallpaper_repository_media_t;

typedef struct {
    uint32_t item_id;
    uint32_t byte_length;
    char title[WALLPAPER_MANIFEST_TITLE_BYTES];
    char subtitle[WALLPAPER_MANIFEST_SUBTITLE_BYTES];
    char blob_key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
    uint8_t digest[WALLPAPER_MANIFEST_DIGEST_BYTES];
    wallpaper_repository_media_t media;
} wallpaper_manifest_item_t;

typedef struct {
    uint16_t item_count;
    uint64_t generation;
    uint32_t next_item_id;
    wallpaper_manifest_item_t items[WALLPAPER_MANIFEST_MAX_ITEMS];
} wallpaper_manifest_t;

void wallpaper_manifest_initialize(wallpaper_manifest_t *manifest);
bool wallpaper_manifest_is_semantically_valid(
    const wallpaper_manifest_t *manifest);
bool wallpaper_manifest_encode(
    const wallpaper_manifest_t *manifest, uint8_t *bytes, size_t *length);
bool wallpaper_manifest_decode(
    wallpaper_manifest_t *manifest, const uint8_t *bytes, size_t length);
