#pragma once

#include <stdbool.h>

#include "esp_err.h"

esp_err_t task_runtime_start(bool persistence_available);
