#pragma once

#include <stdint.h>
#include "eebadge/events/app_event_ids.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_UI_COMMAND_VERSION 8U

typedef enum {
    APP_UI_CMD_NONE = 0,
    APP_UI_CMD_REQUEST_STATE = 1,
    APP_UI_CMD_OPEN_APP = 2,
    APP_UI_CMD_CLOSE_APP = 3,
    APP_UI_CMD_CODEX_USAGE_REFRESH = 7,
    APP_UI_CMD_CODEX_USAGE_NEXT_PAGE = 8,
    APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE = 9,
    APP_UI_CMD_HOLD_BEGIN = 10,
    APP_UI_CMD_HOLD_RELEASE = 11,
    APP_UI_CMD_HOLD_CANCEL = 12,
    APP_UI_CMD_POMODORO_SET_DURATION = 13,
    APP_UI_CMD_POMODORO_START = 14,
    APP_UI_CMD_POMODORO_PAUSE = 15,
    APP_UI_CMD_POMODORO_RESUME = 16,
    APP_UI_CMD_POMODORO_RESET = 17,
    APP_UI_CMD_WALLPAPER_DELETE_REVEAL = 18,
    APP_UI_CMD_WALLPAPER_DELETE_ARM = 19,
    APP_UI_CMD_WALLPAPER_DELETE_CLOSE = 20,
    APP_UI_CMD_WALLPAPER_DELETE = 21,
    APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST = 22,
    APP_UI_CMD_WALLPAPER_PLAYBACK_STOP = 23,
    APP_UI_CMD_WALLPAPER_CORRUPT = 24,
    APP_UI_CMD_WALLPAPER_CATALOG_REQUEST = 25,
    APP_UI_CMD_WALLPAPER_RADIO_START = 26,
    APP_UI_CMD_WALLPAPER_RADIO_STOP = 27,
    APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN = 28,
    APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END = 29,
    APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT = 30,
    APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS = 31,
    APP_UI_CMD_WALLPAPER_REBIND_CANCEL = 32,
    APP_UI_CMD_COUNT = 33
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

#if defined(__cplusplus)
static_assert(sizeof(app_ui_command_t) == 56U,
              "app_ui_command_t ABI changed");
#else
_Static_assert(sizeof(app_ui_command_t) == 56U,
               "app_ui_command_t ABI changed");
#endif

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
