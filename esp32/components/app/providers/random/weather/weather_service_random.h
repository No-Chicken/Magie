#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "weather_model.h"

typedef uint32_t (*weather_random_u32_fn)(void *context);

typedef struct {
    weather_random_u32_fn next_u32;
    void *context;
} weather_random_source_t;

bool weather_random_provider_fetch(const weather_random_source_t *random,
                                   weather_snapshot_t *output);

uint32_t weather_random_esp32_next(void *context);
