#pragma once

#include <stdint.h>
#include "eebadge/events/app_event_ids.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_UI_MSG_VERSION 5U
#define APP_UI_QUEUE_CAPACITY 16U

typedef enum {
    APP_UI_STATE_NONE = 0,
    APP_UI_STATE_DEMO_COUNTER,
    APP_UI_STATE_LAUNCHER,
    APP_UI_STATE_WALLPAPER,
    APP_UI_STATE_WEATHER,
    APP_UI_STATE_CODEX_USAGE,
    APP_UI_STATE_POMODORO,
    APP_UI_STATE_COUNT
} app_ui_state_type_t;

typedef struct {
    int32_t counter;
} app_ui_demo_counter_state_t;

typedef struct {
    uint8_t page_index;
    uint8_t page_count;
    uint8_t focused_app;
    uint8_t reserved;
} app_ui_launcher_state_t;

typedef struct {
    uint8_t selected_index;
    uint8_t count;
    uint8_t page;
    uint8_t hold_active;
    uint8_t hold_percent;
    uint8_t exit_requested;
    uint8_t reserved[2];
} app_ui_wallpaper_state_t;

typedef enum {
    APP_UI_WEATHER_STATUS_READY = 0,
    APP_UI_WEATHER_STATUS_ERROR
} app_ui_weather_status_t;

typedef struct {
    uint8_t condition;
    uint8_t theme;
    uint8_t status;
    uint8_t hold_active;
    uint8_t hold_percent;
    uint8_t exit_requested;
    int16_t temperature_c;
    uint16_t humidity_percent;
    char name[24];
    char description[48];
    char metric[32];
} app_ui_weather_state_t;

typedef struct {
    uint32_t session_percent;
    uint32_t weekly_percent;
    uint32_t cached_age_seconds;
    uint8_t status;
    uint8_t page;
    uint8_t has_today;
    uint8_t hold_active;
    uint8_t hold_percent;
    uint8_t exit_requested;
    uint8_t reserved[2];
    char plan[32];
    char token_text[16];
} app_ui_codex_usage_state_t;

typedef struct {
    uint32_t remaining_seconds;
    uint32_t duration_seconds;
    uint8_t phase;
    uint8_t running;
    uint8_t focus_ordinal;
    uint8_t hold_active;
    uint8_t hold_percent;
    uint8_t exit_requested;
    uint8_t reserved[2];
} app_ui_pomodoro_state_t;

typedef union {
    app_ui_demo_counter_state_t demo_counter;
    app_ui_launcher_state_t launcher;
    app_ui_wallpaper_state_t wallpaper;
    app_ui_weather_state_t weather;
    app_ui_codex_usage_state_t codex_usage;
    app_ui_pomodoro_state_t pomodoro;
} app_ui_state_payload_t;

typedef struct {
    uint16_t version;
    uint16_t size;
    app_id_t app_id;
    app_ui_state_type_t type;
    uint32_t sequence;
    uint64_t timestamp_ms;
    app_ui_state_payload_t payload;
} app_ui_msg_t;

#define APP_UI_MSG_INITIALIZER(app_value, type_value) \
    {                                                  \
        .version = APP_UI_MSG_VERSION,                 \
        .size = (uint16_t)sizeof(app_ui_msg_t),        \
        .app_id = (app_value),                         \
        .type = (type_value),                          \
    }

#ifdef __cplusplus
}
#endif
