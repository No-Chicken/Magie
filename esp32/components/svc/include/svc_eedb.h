#pragma once
#include <stdint.h>
#include "esp_err.h"
#include "sdkconfig.h"
#ifdef __cplusplus
extern "C" {
#endif
#if CONFIG_EEBADGE_EEDB
/* EEDB USB 调试桥，仅开发固件。接管 USB Serial/JTAG 的读取；OTA 接收窗口打开时同一批
 * 字节也交给 EEOT。width/height 为 LVGL 逻辑分辨率，用于坐标校验与截屏。 */
esp_err_t svc_eedb_start(int32_t width, int32_t height);
#endif
#ifdef __cplusplus
}
#endif
