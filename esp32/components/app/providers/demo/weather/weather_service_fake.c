#include "weather_service_fake.h"

#include <stdio.h>
#include <string.h>

#include "weather_scene.h"

size_t weather_demo_provider_count(void)
{
    return WEATHER_SCENE_COUNT;
}

bool weather_demo_provider_get(size_t index, weather_snapshot_t *output)
{
    const weather_scene_entry_t *entry = weather_scene_at(index);
    if (entry == NULL || output == NULL) {
        return false;
    }

    memset(output, 0, sizeof(*output));
    snprintf(output->province, sizeof(output->province), "Offline Demo");
    snprintf(output->city, sizeof(output->city), "%s Scene", entry->name);
    snprintf(output->adcode, sizeof(output->adcode), "000%03u",
             (unsigned)index);
    snprintf(output->weather, sizeof(output->weather), "%s", entry->name);
    snprintf(output->weather_code, sizeof(output->weather_code), "%s",
             entry->weather_code);
    output->temperature = entry->temperature_c;
    output->has_feels_like = true;
    output->feels_like = entry->temperature_c;
    output->has_humidity = true;
    output->humidity = 60U;
    snprintf(output->wind_direction, sizeof(output->wind_direction), "East");
    snprintf(output->wind_power, sizeof(output->wind_power), "Level 1");
    snprintf(output->report_time, sizeof(output->report_time),
             "2026-07-25 12:00");
    for (size_t day = 0; day < WEATHER_DAY_COUNT; ++day) {
        weather_day_t *forecast = &output->days[day];
        snprintf(forecast->date, sizeof(forecast->date),
                 "2026-07-%02u", (unsigned)(25U + day));
        snprintf(forecast->week, sizeof(forecast->week), "Demo Day %u",
                 (unsigned)(day + 1U));
        forecast->temp_min = entry->temperature_c - 3;
        forecast->temp_max = entry->temperature_c + 2;
        snprintf(forecast->weather_day, sizeof(forecast->weather_day),
                 "%s", entry->name);
        snprintf(forecast->weather_night, sizeof(forecast->weather_night),
                 "%s", entry->name);
        snprintf(forecast->wind_direction,
                 sizeof(forecast->wind_direction), "Light breeze");
        snprintf(forecast->wind_power, sizeof(forecast->wind_power),
                 "Level 1");
    }
    return true;
}
