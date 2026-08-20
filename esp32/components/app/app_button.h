#pragma once

#include "esp_err.h"

/*
 * Route user-key presses onto the app_events broadcast bus as APP_EVT_BUTTON_SHORT
 * / APP_EVT_BUTTON_DOUBLE / APP_EVT_BUTTON_LONG.
 *
 * Spawns nothing -- the BSP owns the polling task; this only registers the
 * callback that decides where the events go. Returns ESP_OK on a board with no
 * readable key, since that is a valid board, not a failure.
 */
esp_err_t app_button_start(void);
