/*
 * app —— 业务逻辑层。
 *
 * 拥有那些产生数据/事件的 FreeRTOS 任务（传感器、输入、BLE……）。它只通过 app_bridge
 * 和 UI 说话，从不直接调 UI 的代码，所以 app 和 ui 互不认识。
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 启动所有业务任务。在 app_bridge_init() 和 ui_init() 之后调用。 */
void app_start(void);

/** Set once at boot before app_start(). */
void app_set_persistence_available(bool available);

#ifdef __cplusplus
}
#endif
