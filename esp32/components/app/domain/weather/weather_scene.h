#pragma once

#include <stddef.h>
#include "weather_content.h"

enum { WEATHER_SCENE_COUNT = 8U };

typedef struct {
    const char *name;
    const char *description;
    const char *metric;
    const char *weather_code;
    int16_t temperature_c;
    weather_icon_t icon;
    weather_theme_t theme;
} weather_scene_entry_t;

const weather_scene_entry_t *weather_scene_at(size_t index);
size_t weather_scene_move(size_t index, int direction);
