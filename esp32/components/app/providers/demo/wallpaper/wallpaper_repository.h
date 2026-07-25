#pragma once

#include <stddef.h>

typedef struct {
    const char *id;
    const char *title;
    const char *subtitle;
} wallpaper_entry_t;

size_t wallpaper_repository_count(void);
const wallpaper_entry_t *wallpaper_repository_get(size_t index);
