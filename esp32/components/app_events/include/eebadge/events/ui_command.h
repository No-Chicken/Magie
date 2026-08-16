#pragma once

#include <stdint.h>
#include "eebadge/events/app_event_ids.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_UI_COMMAND_VERSION 8U

typedef enum {
    APP_UI_CMD_NONE = 0,
    APP_UI_CMD_REQUEST_STATE,
    APP_UI_CMD_OPEN_APP,
    APP_UI_CMD_CLOSE_APP,
    APP_UI_CMD_WALLPAPER_SELECT,
    APP_UI_CMD_WALLPAPER_NEXT_PAGE,
    APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE,
    APP_UI_CMD_CODEX_USAGE_REFRESH,
    APP_UI_CMD_CODEX_USAGE_NEXT_PAGE,
    APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE,
    APP_UI_CMD_HOLD_BEGIN,
    APP_UI_CMD_HOLD_RELEASE,
    APP_UI_CMD_HOLD_CANCEL,
    APP_UI_CMD_POMODORO_SET_DURATION,
    APP_UI_CMD_POMODORO_START,
    APP_UI_CMD_POMODORO_PAUSE,
    APP_UI_CMD_POMODORO_RESUME,
    APP_UI_CMD_POMODORO_RESET,
    APP_UI_CMD_WALLPAPER_DELETE_REVEAL,
    APP_UI_CMD_WALLPAPER_DELETE_ARM,
    APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
    APP_UI_CMD_WALLPAPER_DELETE,
    APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST,
    APP_UI_CMD_WALLPAPER_PLAYBACK_STOP,
    APP_UI_CMD_WALLPAPER_CATALOG_REQUEST,
    APP_UI_CMD_WALLPAPER_RADIO_START,
    APP_UI_CMD_WALLPAPER_RADIO_STOP,
    APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN = 27,
    APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END = 28,
    APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT = 29,
    APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS = 30,
    APP_UI_CMD_COUNT = 31
} app_ui_command_type_t;

typedef struct {
    uint64_t session_epoch;
} app_ui_wallpaper_navigation_session_command_t;

typedef struct {
    uint64_t session_epoch;
    uint32_t source_item_id;
    uint32_t target_item_id;
    uint32_t source_catalog_revision;
    uint16_t source_visible_index;
    uint16_t target_visible_index;
    int8_t direction;
    uint8_t reserved[7];
} app_ui_wallpaper_navigation_command_t;

typedef struct {
    uint64_t session_epoch;
    uint32_t request_sequence;
    uint32_t payload_digest;
    uint32_t query_nonce;
    uint8_t reserved[4];
} app_ui_wallpaper_navigation_status_command_t;

typedef union {
    struct {
        app_id_t app_id;
    } open_app;
    struct {
        uint32_t item_id;
    } wallpaper_select;
    struct {
        uint32_t item_id;
    } wallpaper_item;
    struct {
        uint8_t phase;
        uint8_t reserved[3];
        uint32_t seconds;
    } pomodoro_duration;
    app_ui_wallpaper_navigation_session_command_t
        wallpaper_navigation_session;
    app_ui_wallpaper_navigation_command_t wallpaper_navigation;
    app_ui_wallpaper_navigation_status_command_t
        wallpaper_navigation_status;
} app_ui_command_payload_t;

typedef struct {
    uint16_t version;
    uint16_t size;
    app_id_t app_id;
    app_ui_command_type_t type;
    uint32_t sequence;
    uint64_t timestamp_ms;
    app_ui_command_payload_t payload;
} app_ui_command_t;

#define APP_UI_COMMAND_INITIALIZER(app_value, type_value) \
    {                                                      \
        .version = APP_UI_COMMAND_VERSION,                 \
        .size = (uint16_t)sizeof(app_ui_command_t),        \
        .app_id = (app_value),                             \
        .type = (type_value),                              \
    }

#ifdef __cplusplus
}
#endif
