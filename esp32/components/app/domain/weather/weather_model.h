#pragma once

#include <stdbool.h>
#include <stdint.h>

#define WEATHER_DAY_COUNT 3U
#define WEATHER_LOCATION_TEXT_CAPACITY 64U
#define WEATHER_TEXT_CAPACITY 64U
#define WEATHER_TIME_TEXT_CAPACITY 32U

typedef struct {
    char date[WEATHER_TIME_TEXT_CAPACITY];
    char week[WEATHER_TEXT_CAPACITY];
    int16_t temp_min;
    int16_t temp_max;
    char weather_day[WEATHER_TEXT_CAPACITY];
    char weather_night[WEATHER_TEXT_CAPACITY];
    char wind_direction[WEATHER_TEXT_CAPACITY];
    char wind_power[WEATHER_TEXT_CAPACITY];
    bool has_humidity;
    uint8_t humidity;
    bool has_pop;
    uint8_t pop;
    bool has_uv;
    uint8_t uv;
    char sunset[WEATHER_TIME_TEXT_CAPACITY];
} weather_day_t;

typedef struct {
    char province[WEATHER_LOCATION_TEXT_CAPACITY];
    char city[WEATHER_LOCATION_TEXT_CAPACITY];
    char adcode[16];
    char weather[WEATHER_TEXT_CAPACITY];
    char weather_code[16];
    int16_t temperature;
    bool has_feels_like;
    int16_t feels_like;
    bool has_humidity;
    uint8_t humidity;
    char wind_direction[WEATHER_TEXT_CAPACITY];
    char wind_power[WEATHER_TEXT_CAPACITY];
    char report_time[WEATHER_TIME_TEXT_CAPACITY];
    weather_day_t days[WEATHER_DAY_COUNT];
} weather_snapshot_t;
