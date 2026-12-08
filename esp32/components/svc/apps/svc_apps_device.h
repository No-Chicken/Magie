#pragma once
#include <stdbool.h>
#include "app_font.h"
#include "tinyrt_runtime.h"
extern const tinyrt_device_api_t svc_apps_device_api;
/* The worker borrows this reference until svc_apps_device_reset(). */
void svc_apps_device_set_font(const app_font_t *font);
/* Level 13 直连包头带 app_id 哈希；在 Guest init 之前登记。 */
void svc_apps_device_set_app(const tinyrt_package_id_t *id);
void svc_apps_device_reset(void);
bool svc_apps_minute_changed(void);
