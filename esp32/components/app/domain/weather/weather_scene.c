#include "weather_scene.h"

static const weather_scene_entry_t SCENES[WEATHER_SCENE_COUNT] = {
    {"Sunny", "Sun and rotating rays", "6.0 s motion", "100", 28,
     WEATHER_ICON_SUN, WEATHER_THEME_SUNNY_WARM},
    {"Cloudy", "Dual-cloud float", "2.4 s motion", "101", 25,
     WEATHER_ICON_CLOUD, WEATHER_THEME_CLOUDY},
    {"Overcast", "Opposing cloud drift", "3.2 s motion", "104", 22,
     WEATHER_ICON_OVERCAST, WEATHER_THEME_CLOUDY},
    {"Rain", "Fast rainfall", "0.52 s motion", "305", 19,
     WEATHER_ICON_RAIN, WEATHER_THEME_RAINY},
    {"Thunder", "Double lightning pulse", "2.6 s motion", "302", 18,
     WEATHER_ICON_THUNDER, WEATHER_THEME_RAINY},
    {"Snow", "Falling snow sway", "1.4 s motion", "400", -3,
     WEATHER_ICON_SNOW, WEATHER_THEME_SNOWY_COLD},
    {"Haze", "Opposing fog drift", "3.6 s motion", "501", 16,
     WEATHER_ICON_FOG_HAZE_SAND, WEATHER_THEME_HAZE},
    {"Unknown", "Paper-cloud float", "2.4 s motion", "999", 20,
     WEATHER_ICON_UNKNOWN, WEATHER_THEME_NEUTRAL},
};

const weather_scene_entry_t *weather_scene_at(size_t index)
{
    return index < WEATHER_SCENE_COUNT ? &SCENES[index] : NULL;
}

size_t weather_scene_move(size_t index, int direction)
{
    if (index >= WEATHER_SCENE_COUNT) {
        index = 0U;
    }
    if (direction > 0) {
        return (index + 1U) % WEATHER_SCENE_COUNT;
    }
    if (direction < 0) {
        return index == 0U ? WEATHER_SCENE_COUNT - 1U : index - 1U;
    }
    return index;
}
