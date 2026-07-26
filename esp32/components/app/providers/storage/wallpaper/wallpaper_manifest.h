#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WALLPAPER_MANIFEST_MAX_ITEMS 8U
#define WALLPAPER_MANIFEST_TITLE_BYTES 32U
#define WALLPAPER_MANIFEST_SUBTITLE_BYTES 48U
#define WALLPAPER_MANIFEST_BLOB_KEY_BYTES 32U
#define WALLPAPER_MANIFEST_DIGEST_BYTES 32U

typedef struct {
    uint32_t item_id;
    uint32_t byte_length;
    char title[WALLPAPER_MANIFEST_TITLE_BYTES];
    char subtitle[WALLPAPER_MANIFEST_SUBTITLE_BYTES];
    char blob_key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
    uint8_t digest[WALLPAPER_MANIFEST_DIGEST_BYTES];
} wallpaper_manifest_item_t;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t item_count;
    uint64_t generation;
    uint32_t next_item_id;
    wallpaper_manifest_item_t items[WALLPAPER_MANIFEST_MAX_ITEMS];
    uint32_t crc32;
} wallpaper_manifest_t;

#define WALLPAPER_MANIFEST_CRC_OFFSET offsetof(wallpaper_manifest_t, crc32)

void wallpaper_manifest_initialize(wallpaper_manifest_t *manifest);
void wallpaper_manifest_seal(wallpaper_manifest_t *manifest);
bool wallpaper_manifest_is_valid(
    const wallpaper_manifest_t *manifest, size_t length);
