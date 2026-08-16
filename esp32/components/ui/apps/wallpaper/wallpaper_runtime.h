#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_events.h"
#include "bsp_wallpaper_animation.h"
#include "bsp_wallpaper_image.h"
#include "wallpaper_surface.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WALLPAPER_RUNTIME_CACHE_SLOTS 3U
#define WALLPAPER_RUNTIME_ACK_TIMEOUT_MS 500U

typedef enum {
    WALLPAPER_TRANSACTION_IDLE = 0,
    WALLPAPER_TRANSACTION_MOVE_PENDING,
    WALLPAPER_TRANSACTION_ACKNOWLEDGED,
    WALLPAPER_TRANSACTION_SELECT_POSTED,
    WALLPAPER_TRANSACTION_CANCEL_PENDING,
    WALLPAPER_TRANSACTION_CANCEL_POSTED,
} wallpaper_transaction_phase_t;

typedef enum {
    WALLPAPER_CACHE_EMPTY = 0,
    WALLPAPER_CACHE_LOADING,
    WALLPAPER_CACHE_READY,
    WALLPAPER_CACHE_FAILED,
    WALLPAPER_CACHE_STALE,
} wallpaper_cache_entry_state_t;

typedef struct {
    bsp_wallpaper_image_t image;
    const lv_image_dsc_t *descriptor;
    uint32_t item_id;
    uint32_t attempt_sequence;
    uint8_t media_kind;
    char name[APP_UI_WALLPAPER_NAME_BYTES];
    char blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES];
    wallpaper_cache_entry_state_t state;
    bool custom;
} wallpaper_cache_entry_t;

typedef struct {
    wallpaper_cache_entry_t entries[WALLPAPER_RUNTIME_CACHE_SLOTS];
    uint32_t desired_item_ids[WALLPAPER_RUNTIME_CACHE_SLOTS];
    uint8_t desired_count;
    uint8_t warm_cursor;
    uint32_t generation;
    bool warming;
    bool warm_scheduled;
    bool any_failed;
} wallpaper_image_cache_t;

typedef struct {
    uint8_t slot;
    uint32_t sequence;
} wallpaper_runtime_frame_token_t;

typedef struct {
    esp_err_t (*materialize)(
        const app_ui_wallpaper_item_t *item,
        bsp_wallpaper_image_t *image, void *context);
    void (*release_image)(
        bsp_wallpaper_image_t *image, void *context);
    const lv_image_dsc_t *(*resolve_builtin)(
        const char *blob_key, void *context);
    bool (*post_command)(
        app_ui_command_type_t type, uint32_t item_id,
        uint32_t sequence, void *context);
    void (*release_frame)(
        uint8_t slot, uint32_t sequence, void *context);
    uint64_t (*now_ms)(void *context);
    uint64_t (*now_us)(void *context);
    bool paced_materialization;
    void *context;
} wallpaper_runtime_ports_t;

typedef void (*wallpaper_runtime_cache_observer_t)(void *context);
typedef bool (*wallpaper_runtime_frame_present_t)(
    const lv_image_dsc_t *descriptor,
    uint8_t slot, uint32_t sequence, void *context);

typedef struct {
    uint32_t item_id;
    uint8_t outstanding_frames;
    bool active;
    bool failure;
    bool player_active;
    bool poll_timer_active;
    bool retire_timer_active;
} wallpaper_runtime_preview_snapshot_t;

typedef struct {
    const lv_image_dsc_t *descriptor;
    uint32_t item_id;
    uint16_t visible_index;
    wallpaper_cache_entry_state_t state;
    char name[APP_UI_WALLPAPER_NAME_BYTES];
} wallpaper_runtime_cache_snapshot_t;

typedef enum {
    WALLPAPER_RUNTIME_NEIGHBOR_READY = 0,
    WALLPAPER_RUNTIME_NEIGHBOR_LOADING,
    WALLPAPER_RUNTIME_NEIGHBOR_FAILED,
    WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE,
} wallpaper_runtime_neighbor_result_t;

typedef struct {
    const lv_image_dsc_t *descriptor;
    uint32_t item_id;
    uint32_t catalog_revision;
    uint32_t cache_generation;
    uint16_t visible_index;
    int8_t direction;
    uint8_t reserved;
} wallpaper_runtime_neighbor_t;

typedef struct {
    const lv_image_dsc_t *previous_descriptor;
    const lv_image_dsc_t *current_descriptor;
    const lv_image_dsc_t *next_descriptor;
    uint32_t selected_item_id;
    uint32_t state_sequence;
    uint32_t cache_generation;
    app_ui_wallpaper_state_t state;
    wallpaper_runtime_cache_snapshot_t cache[WALLPAPER_RUNTIME_CACHE_SLOTS];
    const lv_image_dsc_t *display_descriptor;
    uint32_t display_item_id;
    uint16_t display_visible_index;
    bool state_seen;
    bool local_image_error;
    bool cache_warming;
    bool cache_any_failed;
    bool all_visible_failed;
    bool display_is_fallback;
} wallpaper_runtime_snapshot_t;

typedef struct {
    wallpaper_runtime_ports_t ports;
    wallpaper_image_cache_t image_cache;
    app_ui_wallpaper_state_t state;
    app_ui_msg_t accepted_state;
    wallpaper_surface_t *surface;
    wallpaper_surface_callbacks_t replaced_surface_callbacks;
    uint32_t state_sequence;
    uint32_t command_sequence;
    uint32_t pending_item_id;
    uint32_t cancel_item_id;
    uint32_t cancel_started_sequence;
    uint32_t fallback_item_id;
    uint32_t fallback_source_item_id;
    uint64_t pending_started_ms;
    uint16_t fallback_visible_index;
    wallpaper_transaction_phase_t transaction_phase;
    int8_t pending_direction;
    bool initialized;
    bool state_seen;
    bool state_reconcile_pending;
    bool obscured;
    bool fallback_select_posted;
    bool management_visual_committed;
    bool local_image_error;
    lv_timer_t *cache_warm_timer;
    lv_timer_t *fallback_retry_timer;
    uint32_t cache_warm_timer_generation;
    wallpaper_runtime_cache_observer_t cache_observer;
    void *cache_observer_context;
    wallpaper_runtime_frame_present_t frame_present;
    void *frame_present_context;
    bsp_wallpaper_animation_player_t *animation_player;
    lv_timer_t *preview_timer;
    lv_timer_t *preview_retire_timer;
    uint32_t preview_generation;
    uint32_t preview_item_id;
    uint32_t preview_stop_item_id;
    uint32_t preview_request_sequence;
    uint32_t playback_command_sequence;
    char preview_blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES];
    uint8_t preview_media_kind;
    bool preview_active;
    bool preview_stop_posted;
    bool preview_failure;
    bool preview_destroy_requested;
    wallpaper_runtime_frame_token_t preview_frame_tokens[3U];
    uint8_t preview_frame_token_count;
} wallpaper_runtime_t;

bool wallpaper_runtime_init(
    wallpaper_runtime_t *runtime,
    const wallpaper_runtime_ports_t *ports);
void wallpaper_runtime_deinit(wallpaper_runtime_t *runtime);
wallpaper_runtime_t *wallpaper_runtime_shared(void);
bool wallpaper_runtime_attach(
    wallpaper_runtime_t *runtime, wallpaper_surface_t *surface);
void wallpaper_runtime_detach(wallpaper_runtime_t *runtime);
void wallpaper_runtime_state(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message);
void wallpaper_runtime_state_deferred(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message);
wallpaper_runtime_neighbor_result_t wallpaper_runtime_resolve_neighbor(
    const wallpaper_runtime_t *runtime,
    uint32_t anchor_item_id, uint16_t anchor_visible_index,
    int8_t direction, wallpaper_runtime_neighbor_t *neighbor);
wallpaper_runtime_neighbor_result_t wallpaper_runtime_resolve_item(
    const wallpaper_runtime_t *runtime, uint32_t item_id,
    wallpaper_runtime_neighbor_t *item);
bool wallpaper_runtime_move(
    wallpaper_runtime_t *runtime, int8_t direction,
    wallpaper_runtime_neighbor_t *neighbor);
bool wallpaper_runtime_transition(
    wallpaper_runtime_t *runtime, uint32_t item_id, bool committed);
bool wallpaper_runtime_snapshot(
    const wallpaper_runtime_t *runtime,
    wallpaper_runtime_snapshot_t *snapshot);
void wallpaper_runtime_set_obscured(
    wallpaper_runtime_t *runtime, bool obscured);
bool wallpaper_runtime_borrow_frame(
    wallpaper_runtime_t *runtime, uint8_t slot, uint32_t sequence);
bool wallpaper_runtime_retire_frame(
    wallpaper_runtime_t *runtime, uint8_t slot, uint32_t sequence);
void wallpaper_runtime_drop_frame(
    wallpaper_runtime_t *runtime, uint8_t slot, uint32_t sequence);
void wallpaper_runtime_set_cache_observer(
    wallpaper_runtime_t *runtime,
    wallpaper_runtime_cache_observer_t observer,
    void *context);
bool wallpaper_runtime_preview_request(
    wallpaper_runtime_t *runtime, uint32_t item_id,
    wallpaper_runtime_frame_present_t present, void *context);
void wallpaper_runtime_preview_stop(wallpaper_runtime_t *runtime);
void wallpaper_runtime_preview_frame_draw_complete(
    wallpaper_runtime_t *runtime, uint8_t slot, uint32_t sequence);
bool wallpaper_runtime_preview_snapshot(
    const wallpaper_runtime_t *runtime,
    wallpaper_runtime_preview_snapshot_t *snapshot);

#ifdef __cplusplus
}
#endif
