#pragma once

#include <stddef.h>
#include <stdint.h>
#include "eebadge/events/app_event_ids.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_UI_MSG_VERSION 12U
#define APP_UI_QUEUE_CAPACITY 16U
#define APP_UI_WALLPAPER_NAME_BYTES 32U
#define APP_UI_WALLPAPER_BLOB_KEY_BYTES 32U
#define APP_UI_WALLPAPER_PASSKEY_BYTES 7U

typedef enum {
    APP_UI_STATE_NONE = 0,
    APP_UI_STATE_DEMO_COUNTER,
    APP_UI_STATE_LAUNCHER,
    APP_UI_STATE_WALLPAPER,
    APP_UI_STATE_WEATHER,
    APP_UI_STATE_CODEX_USAGE,
    APP_UI_STATE_POMODORO,
    APP_UI_STATE_BATTERY,
    APP_UI_STATE_COUNT
} app_ui_state_type_t;

typedef struct {
    int32_t counter;
} app_ui_demo_counter_state_t;

typedef struct {
    int32_t percent;
} app_ui_battery_state_t;

typedef struct {
    uint8_t page_index;
    uint8_t page_count;
    uint8_t focused_app;
    uint8_t reserved;
} app_ui_launcher_state_t;

typedef enum {
    APP_UI_WALLPAPER_ITEM_BUILT_IN = 0,
    APP_UI_WALLPAPER_ITEM_CUSTOM
} app_ui_wallpaper_item_kind_t;

typedef enum {
    APP_UI_WALLPAPER_BLE_CLOSED = 0,
    APP_UI_WALLPAPER_BLE_STARTING,
    APP_UI_WALLPAPER_BLE_ACTIVE,
    APP_UI_WALLPAPER_BLE_STOPPING
} app_ui_wallpaper_ble_lifecycle_t;

typedef enum {
    APP_UI_WALLPAPER_BLE_STATUS_IDLE = 0,
    APP_UI_WALLPAPER_BLE_STATUS_ADVERTISING,
    APP_UI_WALLPAPER_BLE_STATUS_PAIRING,
    APP_UI_WALLPAPER_BLE_STATUS_READY,
    APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING,
    APP_UI_WALLPAPER_BLE_STATUS_ERROR
} app_ui_wallpaper_ble_status_t;

typedef enum {
    APP_UI_WALLPAPER_ERROR_NONE = 0x0000,
    APP_UI_WALLPAPER_ERROR_UNSUPPORTED_VERSION = 0x0001,
    APP_UI_WALLPAPER_ERROR_NOT_OWNER = 0x0002,
    APP_UI_WALLPAPER_ERROR_AUTH_REQUIRED = 0x0003,
    APP_UI_WALLPAPER_ERROR_BUSY = 0x0004,
    APP_UI_WALLPAPER_ERROR_INVALID_FORMAT = 0x0005,
    APP_UI_WALLPAPER_ERROR_INVALID_LENGTH = 0x0006,
    APP_UI_WALLPAPER_ERROR_INVALID_OFFSET = 0x0007,
    APP_UI_WALLPAPER_ERROR_CHUNK_CRC_MISMATCH = 0x0008,
    APP_UI_WALLPAPER_ERROR_IMAGE_SHA_MISMATCH = 0x0009,
    APP_UI_WALLPAPER_ERROR_FLASH_FULL = 0x000a,
    APP_UI_WALLPAPER_ERROR_FLASH_IO = 0x000b,
    APP_UI_WALLPAPER_ERROR_TIMEOUT = 0x000c,
    APP_UI_WALLPAPER_ERROR_TRANSFER_NOT_FOUND = 0x000d,
    APP_UI_WALLPAPER_ERROR_INTERNAL = 0x000e,
    // 0x000f..0x0011 are reserved for v2 wire-error mapping.
    APP_UI_WALLPAPER_ERROR_DELETE_FAILED = 0x8001,
    APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE = 0x8002
} app_ui_wallpaper_error_t;

typedef enum {
    APP_UI_WALLPAPER_MEDIA_STATIC = 1,
    APP_UI_WALLPAPER_MEDIA_ANIMATION = 2
} app_ui_wallpaper_media_kind_t;

typedef enum {
    APP_UI_WALLPAPER_PLAYBACK_NONE = 0,
    APP_UI_WALLPAPER_PLAYBACK_PENDING,
    APP_UI_WALLPAPER_PLAYBACK_ALLOWED,
    APP_UI_WALLPAPER_PLAYBACK_DENIED
} app_ui_wallpaper_playback_permission_t;

typedef enum {
    APP_UI_WALLPAPER_REBIND_IDLE = 0,
    APP_UI_WALLPAPER_REBIND_ARMED = 1,
    APP_UI_WALLPAPER_REBIND_PAIRING = 2,
    APP_UI_WALLPAPER_REBIND_SUCCEEDED = 3,
    APP_UI_WALLPAPER_REBIND_TERMINAL = 4,
} app_ui_wallpaper_rebind_state_t;

typedef enum {
    APP_UI_WALLPAPER_DELETE_CLOSED = 0,
    APP_UI_WALLPAPER_DELETE_REVEALED,
    APP_UI_WALLPAPER_DELETE_ARMED,
    APP_UI_WALLPAPER_DELETE_PENDING
} app_ui_wallpaper_delete_state_t;

typedef struct {
    uint32_t item_id;
    uint8_t kind;
    uint8_t available;
    uint8_t media_kind;
    uint8_t package_version;
    uint16_t frame_count;
    uint32_t duration_ticks;
    uint32_t byte_length;
    char name[APP_UI_WALLPAPER_NAME_BYTES];
    char blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES];
} app_ui_wallpaper_item_t;

typedef struct {
    uint16_t visible_index;
    uint8_t valid;
    uint8_t reserved;
    app_ui_wallpaper_item_t item;
} app_ui_wallpaper_slot_t;

typedef struct {
    uint32_t catalog_revision;
    uint32_t selected_item_id;
    uint16_t selected_visible_index;
    uint16_t total_count;
    app_ui_wallpaper_slot_t previous;
    app_ui_wallpaper_slot_t current;
    app_ui_wallpaper_slot_t next;
} app_ui_wallpaper_carousel_state_t;

#if defined(__cplusplus)
static_assert(sizeof(app_ui_wallpaper_carousel_state_t) == 276U,
              "wallpaper carousel ABI changed");
#else
_Static_assert(sizeof(app_ui_wallpaper_carousel_state_t) == 276U,
               "wallpaper carousel ABI changed");
#endif

typedef enum {
    APP_UI_WALLPAPER_NAV_NONE = 0,
    APP_UI_WALLPAPER_NAV_ACCEPTED,
    APP_UI_WALLPAPER_NAV_APPLIED,
    APP_UI_WALLPAPER_NAV_REJECTED,
    APP_UI_WALLPAPER_NAV_DEGRADED,
} app_ui_wallpaper_navigation_result_t;

typedef enum {
    APP_UI_WALLPAPER_NAV_REASON_NONE = 0,
    APP_UI_WALLPAPER_NAV_REASON_INVALID_COMMAND,
    APP_UI_WALLPAPER_NAV_REASON_SESSION_MISMATCH,
    APP_UI_WALLPAPER_NAV_REASON_SEQUENCE_CONFLICT,
    APP_UI_WALLPAPER_NAV_REASON_STALE_SOURCE,
    APP_UI_WALLPAPER_NAV_REASON_BUSY,
    APP_UI_WALLPAPER_NAV_REASON_DELETE_BUSY,
    APP_UI_WALLPAPER_NAV_REASON_WORKER_TIMEOUT,
    APP_UI_WALLPAPER_NAV_REASON_TARGET_REPLACED,
    APP_UI_WALLPAPER_NAV_REASON_FACTORY_RESET,
} app_ui_wallpaper_navigation_reason_t;

typedef enum {
    APP_UI_WALLPAPER_NAV_QUERY_NONE = 0,
    APP_UI_WALLPAPER_NAV_QUERY_MATCH,
    APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED,
    APP_UI_WALLPAPER_NAV_QUERY_DIGEST_CONFLICT,
    APP_UI_WALLPAPER_NAV_QUERY_SESSION_MISMATCH,
} app_ui_wallpaper_navigation_query_result_t;

typedef enum {
    APP_UI_WALLPAPER_SELECTION_INITIAL = 0,
    APP_UI_WALLPAPER_SELECTION_NAVIGATION,
    APP_UI_WALLPAPER_SELECTION_RESERVE_EVICTION,
    APP_UI_WALLPAPER_SELECTION_DELETE_REPLACEMENT,
    APP_UI_WALLPAPER_SELECTION_FACTORY_RESET,
    APP_UI_WALLPAPER_SELECTION_REORDER,
} app_ui_wallpaper_selection_reason_t;

typedef enum {
    APP_UI_WALLPAPER_PROJECTION_NONE = 0,
    APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT,
    APP_UI_WALLPAPER_PROJECTION_READY,
    APP_UI_WALLPAPER_PROJECTION_DEGRADED,
} app_ui_wallpaper_projection_status_t;

typedef struct {
    uint32_t generation, item_id, catalog_revision;
    uint16_t visible_index;
    uint8_t reason, reserved;
} app_ui_wallpaper_committed_selection_t;

typedef struct {
    uint64_t session_epoch;
    uint32_t request_sequence, payload_digest, target_item_id;
    uint32_t observed_request_sequence, observed_payload_digest;
    uint16_t target_visible_index;
    int8_t direction;
    uint8_t projecting, result, reason, observed_reason, reserved;
} app_ui_wallpaper_navigation_receipt_t;

typedef struct {
    uint32_t generation, navigation_request_sequence;
    uint32_t worker_request_sequence, catalog_revision, current_item_id;
    uint16_t current_visible_index;
    uint8_t status, reason;
} app_ui_wallpaper_projection_state_t;

typedef struct {
    uint64_t session_epoch;
    uint32_t query_nonce, request_sequence;
    uint32_t requested_digest, canonical_digest;
    uint8_t result, reason, reserved[2];
} app_ui_wallpaper_navigation_query_state_t;

typedef struct {
    uint64_t active_session_epoch;
    app_ui_wallpaper_committed_selection_t selection;
    app_ui_wallpaper_navigation_receipt_t receipt;
    app_ui_wallpaper_projection_state_t projection;
    app_ui_wallpaper_navigation_query_state_t query;
} app_ui_wallpaper_navigation_state_t;

typedef struct {
    app_ui_wallpaper_carousel_state_t carousel;
    uint32_t playback_item_id;
    uint32_t playback_request_sequence;
    app_ui_wallpaper_playback_permission_t playback_permission;
    uint32_t transfer_received_bytes;
    uint32_t transfer_total_bytes;
    uint16_t custom_capacity;
    uint16_t error_code;
    uint8_t page;
    uint8_t hold_active;
    uint8_t hold_percent;
    uint8_t exit_requested;
    uint8_t ble_lifecycle;
    uint8_t ble_status;
    char passkey_text[APP_UI_WALLPAPER_PASSKEY_BYTES];
    uint8_t delete_state;
    uint16_t rebind_error_code;
    uint8_t rebind_state;
    uint8_t rebind_seconds_remaining;
    app_ui_wallpaper_navigation_state_t navigation;
} app_ui_wallpaper_state_t;

#if defined(__cplusplus)
static_assert(offsetof(app_ui_wallpaper_state_t, navigation) == 320U,
              "wallpaper navigation offset changed");
static_assert(sizeof(app_ui_wallpaper_state_t) == 440U,
              "wallpaper state ABI changed");
#else
_Static_assert(offsetof(app_ui_wallpaper_state_t, navigation) == 320U,
               "wallpaper navigation offset changed");
_Static_assert(sizeof(app_ui_wallpaper_state_t) == 440U,
               "wallpaper state ABI changed");
#endif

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
    app_ui_battery_state_t battery;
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

#if defined(__cplusplus)
static_assert(sizeof(app_ui_msg_t) == 464U,
              "app_ui_msg_t ABI changed");
#else
_Static_assert(sizeof(app_ui_msg_t) == 464U,
               "app_ui_msg_t ABI changed");
#endif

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
