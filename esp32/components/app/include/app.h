/*
 * app — business logic layer.
 *
 * Owns the FreeRTOS tasks that produce data/events (sensors, input, BLE, ...).
 * Talks to the UI only through app_bridge, never by calling UI code directly,
 * so app and ui stay mutually independent.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/** Start all business tasks. Call after app_bridge_init() and ui_init(). */
void app_start(void);

#ifdef __cplusplus
}
#endif
