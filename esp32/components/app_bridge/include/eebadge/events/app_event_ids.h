#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_ID_SYSTEM = 0,
    APP_ID_RESERVED_1, /* Retired UI slot; keep subsequent IDs stable. */
    APP_ID_WALLPAPER,
    APP_ID_WEATHER,
    APP_ID_CODEX_USAGE,
    APP_ID_POMODORO,
    APP_ID_COUNT
} app_id_t;

typedef enum {
    APP_EVT_LANG_CHANGED = 1,
    APP_EVT_LOW_BATTERY,
    APP_EVT_UI_COMMAND,
    APP_EVT_SETTINGS_CHANGED,
    APP_EVT_CHARGING_CHANGED,
    APP_EVT_BUTTON_SHORT,
    APP_EVT_BUTTON_DOUBLE,
    APP_EVT_BUTTON_LONG,
    APP_EVT_BUTTON_POWER,
    APP_EVT_SHAKE,
    /* main asset catalog notification; retain existing event values. */
    APP_EVT_ASSETS_CHANGED
} app_event_id_t;

#ifdef __cplusplus
}
#endif
