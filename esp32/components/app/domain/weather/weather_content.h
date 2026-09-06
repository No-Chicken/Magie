#pragma once

#include "weather_model.h"

typedef enum {
    WEATHER_ICON_UNKNOWN = 0,
    WEATHER_ICON_SUN,
    WEATHER_ICON_CLOUD,
    WEATHER_ICON_OVERCAST,
    WEATHER_ICON_RAIN,
    WEATHER_ICON_THUNDER,
    WEATHER_ICON_SNOW,
    WEATHER_ICON_FOG_HAZE_SAND
} weather_icon_t;

typedef enum {
    WEATHER_THEME_NEUTRAL = 0,
    WEATHER_THEME_SUNNY_WARM,
    WEATHER_THEME_CLOUDY,
    WEATHER_THEME_RAINY,
    WEATHER_THEME_SNOWY_COLD,
    WEATHER_THEME_HAZE
} weather_theme_t;

weather_icon_t weather_icon_from_code(const char *weather_code);
weather_icon_t weather_icon_from_snapshot(const weather_snapshot_t *snapshot);
weather_theme_t weather_theme_from_icon(weather_icon_t icon);
