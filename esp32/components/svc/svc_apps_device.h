#pragma once
#include <stdbool.h>
#include "tinyrt_runtime.h"
extern const tinyrt_device_api_t svc_apps_device_api;
void svc_apps_device_reset(void);
bool svc_apps_minute_changed(void);
