#pragma once
#include <stddef.h>
#include "esp_err.h"
#include "eebadge/events/ui_command.h"
#include "eebadge/events/ui_state.h"
int app_event_post(int id, const void *data, size_t size);
int app_ui_command_post(const app_ui_command_t *command);
