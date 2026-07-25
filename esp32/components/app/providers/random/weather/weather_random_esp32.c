#include "weather_service_random.h"

#include "esp_random.h"

uint32_t weather_random_esp32_next(void *context)
{
    (void)context;
    return esp_random();
}
