#include "wallpaper_manifest.h"

#include <string.h>

#define WALLPAPER_MANIFEST_MAGIC UINT32_C(0x57504d46)
#define WALLPAPER_MANIFEST_VERSION UINT16_C(1)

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

void wallpaper_manifest_initialize(wallpaper_manifest_t *manifest)
{
    if (manifest == NULL) {
        return;
    }
    memset(manifest, 0, sizeof(*manifest));
    manifest->magic = WALLPAPER_MANIFEST_MAGIC;
    manifest->version = WALLPAPER_MANIFEST_VERSION;
    manifest->next_item_id = 1U;
    wallpaper_manifest_seal(manifest);
}

void wallpaper_manifest_seal(wallpaper_manifest_t *manifest)
{
    if (manifest == NULL) {
        return;
    }
    manifest->crc32 = 0U;
    manifest->crc32 = crc32((const uint8_t *)manifest, sizeof(*manifest));
}

bool wallpaper_manifest_is_valid(
    const wallpaper_manifest_t *manifest, size_t length)
{
    if (manifest == NULL || length != sizeof(*manifest) ||
        manifest->magic != WALLPAPER_MANIFEST_MAGIC ||
        manifest->version != WALLPAPER_MANIFEST_VERSION ||
        manifest->item_count > WALLPAPER_MANIFEST_MAX_ITEMS ||
        manifest->next_item_id == 0U) {
        return false;
    }
    wallpaper_manifest_t copy = *manifest;
    const uint32_t expected = copy.crc32;
    copy.crc32 = 0U;
    return crc32((const uint8_t *)&copy, sizeof(copy)) == expected;
}
