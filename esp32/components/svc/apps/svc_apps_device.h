#pragma once
#include <stdbool.h>
#include "app_font.h"
#include "tinyrt_runtime.h"
extern const tinyrt_device_api_t svc_apps_device_api;
/* The worker borrows this reference until svc_apps_device_reset(). */
void svc_apps_device_set_font(const app_font_t *font);
void svc_apps_device_reset(void);
bool svc_apps_minute_changed(void);
