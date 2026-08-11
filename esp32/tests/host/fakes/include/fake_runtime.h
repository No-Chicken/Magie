#pragma once

#include <stddef.h>
#include "esp_err.h"

void fake_runtime_reset(void);
void fake_event_loop_create_result(esp_err_t result);
size_t fake_queue_create_count(void);
size_t fake_queue_delete_count(void);
size_t fake_event_loop_create_count(void);
size_t fake_event_loop_delete_count(void);
