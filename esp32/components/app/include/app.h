/*
 * app — business logic layer.
 *
 * Owns the FreeRTOS tasks that produce data/events (sensors, input, BLE, ...).
 * Talks to the UI only through app_events, never by calling UI code directly,
 * so app and ui stay mutually independent.
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Start all business tasks. Call after app_events_init() and ui_init(). */
void app_start(void);

/** Set once at boot before app_start(). */
void app_set_persistence_available(bool available);

#ifdef __cplusplus
}
#endif
