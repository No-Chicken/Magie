#include "weather_content.h"

#include <stddef.h>
#include <stdlib.h>

weather_icon_t weather_icon_from_code(const char *weather_code)
{
    if (weather_code == NULL || weather_code[0] == '\0') {
        return WEATHER_ICON_UNKNOWN;
    }
    char *end = NULL;
    const long code = strtol(weather_code, &end, 10);
    if (end == weather_code || *end != '\0') {
        return WEATHER_ICON_UNKNOWN;
    }
    if (code == 100) {
        return WEATHER_ICON_SUN;
    }
    if (code >= 101 && code <= 103) {
        return WEATHER_ICON_CLOUD;
    }
    if (code == 104) {
        return WEATHER_ICON_OVERCAST;
    }
    if (code >= 300 && code <= 399) {
        return code == 302 ? WEATHER_ICON_THUNDER : WEATHER_ICON_RAIN;
    }
    if (code >= 400 && code <= 499) {
        return WEATHER_ICON_SNOW;
    }
    if (code >= 500 && code <= 599) {
        return WEATHER_ICON_FOG_HAZE_SAND;
    }
    return WEATHER_ICON_UNKNOWN;
}

weather_icon_t weather_icon_from_snapshot(const weather_snapshot_t *snapshot)
{
    return snapshot == NULL
               ? WEATHER_ICON_UNKNOWN
               : weather_icon_from_code(snapshot->weather_code);
}

weather_theme_t weather_theme_from_icon(weather_icon_t icon)
{
    switch (icon) {
    case WEATHER_ICON_SUN:
        return WEATHER_THEME_SUNNY_WARM;
    case WEATHER_ICON_CLOUD:
    case WEATHER_ICON_OVERCAST:
        return WEATHER_THEME_CLOUDY;
    case WEATHER_ICON_RAIN:
    case WEATHER_ICON_THUNDER:
        return WEATHER_THEME_RAINY;
    case WEATHER_ICON_SNOW:
        return WEATHER_THEME_SNOWY_COLD;
    case WEATHER_ICON_FOG_HAZE_SAND:
        return WEATHER_THEME_HAZE;
    case WEATHER_ICON_UNKNOWN:
    default:
        return WEATHER_THEME_NEUTRAL;
    }
}
