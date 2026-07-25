#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "weather_model.h"

size_t weather_demo_provider_count(void);
bool weather_demo_provider_get(size_t index, weather_snapshot_t *output);
