#include "eebadge/events/wallpaper_navigation.h"

#include <stddef.h>

static uint32_t fnv1a_append_byte(uint32_t digest, uint8_t byte)
{
    return (digest ^ byte) * 16777619U;
}

static uint32_t fnv1a_append_little_endian(
    uint32_t digest, uint64_t value, uint8_t byte_count)
{
    for (uint8_t index = 0U; index < byte_count; ++index) {
        digest = fnv1a_append_byte(digest, (uint8_t)value);
        value >>= 8U;
    }
    return digest;
}

uint32_t app_wallpaper_navigation_payload_digest(
    const app_ui_wallpaper_navigation_command_t *payload)
{
    if (payload == NULL) {
        return 0U;
    }
    uint32_t digest = 2166136261U;
    digest = fnv1a_append_little_endian(
        digest, payload->session_epoch, 8U);
    digest = fnv1a_append_little_endian(
        digest, payload->source_item_id, 4U);
    digest = fnv1a_append_little_endian(
        digest, payload->target_item_id, 4U);
    digest = fnv1a_append_little_endian(
        digest, payload->source_catalog_revision, 4U);
    digest = fnv1a_append_little_endian(
        digest, payload->source_visible_index, 2U);
    digest = fnv1a_append_little_endian(
        digest, payload->target_visible_index, 2U);
    return fnv1a_append_little_endian(
        digest, (uint8_t)payload->direction, 1U);
}

bool app_wallpaper_navigation_command_payload_valid(
    const app_ui_wallpaper_navigation_command_t *payload)
{
    if (payload == NULL || payload->session_epoch == 0U ||
        payload->source_item_id == 0U || payload->target_item_id == 0U ||
        payload->source_catalog_revision == 0U ||
        payload->source_visible_index == UINT16_MAX ||
        payload->target_visible_index == UINT16_MAX ||
        (payload->direction != -1 && payload->direction != 1)) {
        return false;
    }
    for (size_t index = 0U; index < sizeof(payload->reserved); ++index) {
        if (payload->reserved[index] != 0U) {
            return false;
        }
    }
    return true;
}
