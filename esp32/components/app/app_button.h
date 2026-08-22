#pragma once

#include "esp_err.h"

/*
 * 把用户键的按压投到 app_bridge 的广播总线上，成为 APP_EVT_BUTTON_SHORT /
 * APP_EVT_BUTTON_DOUBLE / APP_EVT_BUTTON_LONG。
 *
 * 不创建任何任务——采样任务归 BSP 所有，这里只注册那个决定「事件往哪走」的回调。
 * 板子上没有可读的按键时返回 ESP_OK，因为那是一种合法的板型，不是失败。
 */
esp_err_t app_button_start(void);
