#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "tinyrt_store.h"

/* 供其他传输入口协调接收权，以及确认 USB 对端读回的包身份。 */
bool svc_apps_owns_ble(void);
esp_err_t svc_apps_receive_confirm(const tinyrt_app_info_t *app);
