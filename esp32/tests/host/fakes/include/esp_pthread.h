#pragma once
#include <stddef.h>
#include "esp_err.h"
typedef struct {size_t stack_size; const char *thread_name; int prio; int pin_to_core;} esp_pthread_cfg_t;
esp_pthread_cfg_t esp_pthread_get_default_config(void);
esp_err_t esp_pthread_set_cfg(const esp_pthread_cfg_t *cfg);
