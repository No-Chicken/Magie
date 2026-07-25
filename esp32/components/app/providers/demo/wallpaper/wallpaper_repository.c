#include "wallpaper_repository.h"

static const wallpaper_entry_t ENTRIES[] = {
    {"aurora", "Aurora", "Cool green light"},
    {"sunset", "Sunset", "Warm paper glow"},
    {"ocean", "Ocean", "Deep blue current"},
    {"mono", "Monochrome", "Quiet black and white"},
};

size_t wallpaper_repository_count(void)
{
    return sizeof(ENTRIES) / sizeof(ENTRIES[0]);
}

const wallpaper_entry_t *wallpaper_repository_get(size_t index)
{
    return index < wallpaper_repository_count() ? &ENTRIES[index] : NULL;
}
