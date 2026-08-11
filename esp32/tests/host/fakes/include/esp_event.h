#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef const char *esp_event_base_t;
typedef void (*esp_event_handler_t)(void *arg, esp_event_base_t base,
                                    int32_t id, void *event_data);

#define ESP_EVENT_DECLARE_BASE(base) extern const char *base
#define ESP_EVENT_DEFINE_BASE(base) const char *base = #base
#define ESP_EVENT_ANY_ID (-1)

esp_err_t esp_event_loop_create_default(void);
esp_err_t esp_event_loop_delete_default(void);
esp_err_t esp_event_post(esp_event_base_t base, int32_t id,
                         void *data, size_t data_size, uint32_t ticks);
esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id,
                                     esp_event_handler_t handler, void *arg);
