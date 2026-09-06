#include "weather_service_random.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t condition_index;
    const char *name;
    const char *weather_code;
    int16_t temperature_min;
    int16_t temperature_max;
    uint8_t humidity_min;
    uint8_t humidity_max;
    uint8_t wind_level_min;
    uint8_t wind_level_max;
} weather_random_rule_t;

static const weather_random_rule_t WEATHER_RULES[] = {
    {0U, "Sunny", "100", 20, 36, 30U, 60U, 1U, 3U},
    {1U, "Cloudy", "101", 15, 30, 45U, 75U, 1U, 4U},
    {2U, "Overcast", "104", 10, 26, 55U, 85U, 1U, 4U},
    {3U, "Rain", "305", 8, 24, 70U, 98U, 2U, 5U},
    {4U, "Thunder", "302", 15, 30, 65U, 95U, 4U, 8U},
    {5U, "Snow", "400", -15, 3, 65U, 95U, 1U, 5U},
    {6U, "Haze", "501", 5, 30, 45U, 85U, 0U, 3U},
    {7U, "Unknown", "999", 0, 35, 30U, 90U, 0U, 5U},
};

static const char *const WIND_DIRECTIONS[] = {
    "North", "East", "South", "West",
};

static uint32_t bounded(weather_random_source_t random, uint32_t count)
{
    return count == 0U ? 0U : random.next_u32(random.context) % count;
}

static int16_t between_i16(weather_random_source_t random,
                           int16_t minimum, int16_t maximum)
{
    const uint32_t span =
        (uint32_t)((int32_t)maximum - (int32_t)minimum + 1);
    return (int16_t)((int32_t)minimum +
                     (int32_t)bounded(random, span));
}

static uint8_t between_u8(weather_random_source_t random,
                          uint8_t minimum, uint8_t maximum)
{
    return (uint8_t)between_i16(random, (int16_t)minimum, (int16_t)maximum);
}

static void populate_forecast(weather_random_source_t random,
                              const weather_random_rule_t *rule,
                              weather_snapshot_t *output)
{
    for (size_t day = 0U; day < WEATHER_DAY_COUNT; ++day) {
        weather_day_t *forecast = &output->days[day];
        forecast->temp_min = between_i16(
            random, rule->temperature_min, rule->temperature_max);
        forecast->temp_max = between_i16(
            random, forecast->temp_min, rule->temperature_max);
        forecast->has_humidity = true;
        forecast->humidity = between_u8(
            random, rule->humidity_min, rule->humidity_max);
        forecast->has_pop = true;
        forecast->pop = between_u8(random, 0U, 100U);
        forecast->has_uv = true;
        forecast->uv = between_u8(random, 0U, 11U);
        snprintf(forecast->date, sizeof(forecast->date), "Forecast %u",
                 (unsigned)(day + 1U));
        snprintf(forecast->week, sizeof(forecast->week), "Day %u",
                 (unsigned)(day + 1U));
        snprintf(forecast->weather_day, sizeof(forecast->weather_day), "%s",
                 rule->name);
        snprintf(forecast->weather_night, sizeof(forecast->weather_night), "%s",
                 rule->name);
        snprintf(forecast->wind_direction,
                 sizeof(forecast->wind_direction), "%s",
                 WIND_DIRECTIONS[bounded(
                     random, sizeof(WIND_DIRECTIONS) / sizeof(WIND_DIRECTIONS[0]))]);
        snprintf(forecast->wind_power, sizeof(forecast->wind_power),
                 "Level %u", (unsigned)between_u8(
                                  random, rule->wind_level_min,
                                  rule->wind_level_max));
        snprintf(forecast->sunset, sizeof(forecast->sunset), "18:%02u",
                 (unsigned)between_u8(random, 0U, 59U));
    }
}

bool weather_random_provider_fetch(const weather_random_source_t *random,
                                   weather_snapshot_t *output)
{
    if (random == NULL || random->next_u32 == NULL || output == NULL) {
        return false;
    }

    const uint32_t condition = bounded(
        *random, (uint32_t)(sizeof(WEATHER_RULES) / sizeof(WEATHER_RULES[0])));
    const weather_random_rule_t *rule = &WEATHER_RULES[condition];
    if (rule->condition_index != condition) {
        return false;
    }

    memset(output, 0, sizeof(*output));
    snprintf(output->province, sizeof(output->province), "Generated");
    snprintf(output->city, sizeof(output->city), "Current weather");
    snprintf(output->adcode, sizeof(output->adcode), "GEN%03u",
             (unsigned)rule->condition_index);
    snprintf(output->weather, sizeof(output->weather), "%s", rule->name);
    snprintf(output->weather_code, sizeof(output->weather_code), "%s",
             rule->weather_code);
    output->temperature = between_i16(
        *random, rule->temperature_min, rule->temperature_max);
    output->has_feels_like = true;
    output->feels_like = (int16_t)(output->temperature + between_i16(
        *random, -3, 3));
    output->has_humidity = true;
    output->humidity = between_u8(
        *random, rule->humidity_min, rule->humidity_max);
    snprintf(output->wind_direction, sizeof(output->wind_direction), "%s",
             WIND_DIRECTIONS[bounded(
                 *random, sizeof(WIND_DIRECTIONS) / sizeof(WIND_DIRECTIONS[0]))]);
    snprintf(output->wind_power, sizeof(output->wind_power), "Level %u",
             (unsigned)between_u8(
                 *random, rule->wind_level_min, rule->wind_level_max));
    snprintf(output->report_time, sizeof(output->report_time), "Updated now");
    populate_forecast(*random, rule, output);
    return true;
}
