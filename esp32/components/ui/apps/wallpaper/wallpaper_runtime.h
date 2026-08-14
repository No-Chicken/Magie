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
    WALLPAPER_PRESENTATION_NONE = 0,
    WALLPAPER_PRESENTATION_BROWSE,
    WALLPAPER_PRESENTATION_MANAGEMENT,
} wallpaper_presentation_t;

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
    void *context;
} wallpaper_runtime_ports_t;

typedef struct {
    const lv_image_dsc_t *previous_descriptor;
    const lv_image_dsc_t *current_descriptor;
    const lv_image_dsc_t *next_descriptor;
    uint32_t selected_item_id;
    uint32_t state_sequence;
    uint32_t cache_generation;
    app_ui_wallpaper_state_t state;
} wallpaper_runtime_snapshot_t;

typedef struct {
    wallpaper_runtime_ports_t ports;
    wallpaper_image_cache_t image_cache;
    app_ui_wallpaper_state_t state;
    wallpaper_surface_t *surface;
    wallpaper_surface_callbacks_t replaced_surface_callbacks;
    uint32_t state_sequence;
    uint32_t command_sequence;
    uint32_t pending_item_id;
    uint64_t pending_deadline_ms;
    wallpaper_presentation_t presentation;
    int8_t pending_direction;
    bool initialized;
    bool state_seen;
    bool obscured;
    bool pending_select_posted;
    bool management_warm_scheduler;

    /* Legacy management presentation state, centralized here until its
       chrome is reduced to a pure snapshot consumer. */
    uint32_t presented_current_item_id;
    uint32_t presented_neighbor_id;
    int8_t presented_neighbor_direction;
    bool rendered;
    bool exit_dispatched;
    bool local_image_error;
    app_ui_msg_t deferred_state;
    bool deferred_state_valid;
    bool session_active;
    bool reentry_requires_newer;
    bool session_sequence_floor_valid;
    uint32_t session_sequence_floor;
    lv_timer_t *cache_warm_timer;
    uint32_t cache_warm_timer_generation;
    uint32_t fallback_item_id;
    uint32_t fallback_source_item_id;
    uint16_t fallback_visible_index;
    uint32_t fallback_select_pending_id;
    uint32_t fallback_select_pending_source_id;
    uint32_t committed_select_pending_id;
    bsp_wallpaper_animation_player_t *animation_player;
    lv_timer_t *preview_timer;
    lv_timer_t *preview_retire_timer;
    uint32_t preview_generation;
    uint32_t preview_item_id;
    uint32_t preview_stop_item_id;
    uint32_t preview_request_sequence;
    uint32_t playback_command_sequence;
    bool preview_active;
    bool preview_stop_posted;
    bool preview_failure;
    wallpaper_runtime_frame_token_t preview_frame_tokens[3U];
    uint8_t preview_frame_token_count;
} wallpaper_runtime_t;

bool wallpaper_runtime_init(
    wallpaper_runtime_t *runtime,
    const wallpaper_runtime_ports_t *ports);
void wallpaper_runtime_deinit(wallpaper_runtime_t *runtime);
wallpaper_runtime_t *wallpaper_runtime_shared(void);
bool wallpaper_runtime_attach(
    wallpaper_runtime_t *runtime,
    wallpaper_presentation_t presentation,
    wallpaper_surface_t *surface);
void wallpaper_runtime_detach(
    wallpaper_runtime_t *runtime,
    wallpaper_presentation_t presentation);
void wallpaper_runtime_state(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message);
bool wallpaper_runtime_move(
    wallpaper_runtime_t *runtime, int8_t direction);
bool wallpaper_runtime_snapshot(
    const wallpaper_runtime_t *runtime,
    wallpaper_runtime_snapshot_t *snapshot);
void wallpaper_runtime_set_obscured(
    wallpaper_runtime_t *runtime, bool obscured);

#ifdef __cplusplus
}
#endif
