#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_events.h"
#include "gesture_router.h"
#include "lvgl.h"
#include "wallpaper_runtime.h"
#include "wallpaper_surface.h"

#define WALLPAPER_VIEW_TITLE_BYTES 32U
#define WALLPAPER_VIEW_STATUS_BYTES 24U
#define WALLPAPER_VIEW_DETAIL_BYTES 48U
#define WALLPAPER_VIEW_DIRECTION_LOCK_PX GESTURE_ROUTER_DIRECTION_LOCK_PX
#define WALLPAPER_VIEW_COMMIT_PX 80
#define WALLPAPER_VIEW_DELETE_REVEAL_PX 72
#define WALLPAPER_VIEW_SETTLE_MS 220U
#define WALLPAPER_VIEW_ACK_TIMEOUT_MS 500U
#define WALLPAPER_VIEW_CLOSE_RETRY_MS 100U
#define WALLPAPER_VIEW_CLOSE_RETRY_LIMIT 3U

typedef struct {
    int32_t start_x;
    int32_t start_y;
    int32_t offset;
    int8_t navigation_direction;
    uint8_t axis;
} wallpaper_view_drag_t;

typedef enum {
    WALLPAPER_VIEW_DRAG_UNDECIDED = 0,
    WALLPAPER_VIEW_DRAG_HORIZONTAL,
    WALLPAPER_VIEW_DRAG_VERTICAL
} wallpaper_view_drag_axis_t;

typedef enum {
    WALLPAPER_VIEW_MODE_GALLERY = 0,
    WALLPAPER_VIEW_MODE_PREVIEW
} wallpaper_view_mode_t;

typedef struct {
    const lv_image_dsc_t *current_image;
    const lv_image_dsc_t *neighbor_image;
    uint32_t current_item_id;
    uint32_t neighbor_item_id;
    uint32_t state_sequence;
    uint16_t focused_index;
    uint16_t total_count;
    int8_t neighbor_direction;
    uint8_t transfer_percent;
    app_ui_wallpaper_delete_state_t delete_state;
    bool transfer_visible;
    bool empty;
    bool delete_blocked;
    bool transition_active;
    bool neighbor_failed;
    bool status_visible;
    bool cache_loading;
    bool input_enabled;
    wallpaper_view_mode_t mode;
    char title[WALLPAPER_VIEW_TITLE_BYTES];
    char status[WALLPAPER_VIEW_STATUS_BYTES];
    char detail[WALLPAPER_VIEW_DETAIL_BYTES];
} wallpaper_view_render_data_t;

typedef struct {
    const lv_image_dsc_t *image;
    uint32_t item_id;
    int8_t direction;
} wallpaper_view_neighbor_t;

typedef struct {
    const lv_image_dsc_t *neighbor_image;
    uint32_t neighbor_item_id;
    uint32_t state_sequence;
    int8_t neighbor_direction;
    app_ui_wallpaper_delete_state_t delete_state;
    bool delete_blocked;
    bool transition_active;
    bool target_selected;
    bool neighbor_failed;
} wallpaper_view_semantic_ack_t;

typedef enum {
    WALLPAPER_NAV_PREVIEW_READY = 0,
    WALLPAPER_NAV_PREVIEW_DEFERRED,
    WALLPAPER_NAV_PREVIEW_REJECTED,
} wallpaper_navigation_preview_result_t;

typedef struct {
    wallpaper_navigation_preview_result_t result;
    wallpaper_runtime_neighbor_t neighbor;
    uint64_t session_epoch;
    uint32_t selection_generation;
} wallpaper_navigation_preview_t;

typedef enum {
    WALLPAPER_NAV_RELEASE_SUBMITTED_READY = 0,
    WALLPAPER_NAV_RELEASE_QUEUED_READY,
    WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED,
    WALLPAPER_NAV_RELEASE_REJECTED_FULL,
    WALLPAPER_NAV_RELEASE_REJECTED_BLOCKED,
    WALLPAPER_NAV_RELEASE_REJECTED_STALE,
} wallpaper_navigation_release_result_t;

typedef enum {
    WALLPAPER_NAV_PRESENTATION_COMPLETED = 0,
    WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED,
    WALLPAPER_NAV_PRESENTATION_ALLOCATION_FAILED,
    WALLPAPER_NAV_PRESENTATION_PREEMPTED,
    WALLPAPER_NAV_PRESENTATION_TIMEOUT_RECOVERED,
} wallpaper_navigation_presentation_result_t;

typedef enum {
    WALLPAPER_NAV_PREEMPT_SETTINGS = 0,
    WALLPAPER_NAV_PREEMPT_REBIND_MODAL,
    WALLPAPER_NAV_PREEMPT_DELETE,
    WALLPAPER_NAV_PREEMPT_LEAVE,
} wallpaper_navigation_preempt_reason_t;

typedef struct {
    uint64_t session_epoch;
    uint32_t gesture_id;
    uint32_t presentation_generation;
    wallpaper_runtime_neighbor_t target;
} wallpaper_view_navigation_presentation_t;

typedef struct {
    wallpaper_navigation_preview_result_t (*navigation_preview)(
        uint32_t gesture_id, int8_t direction,
        wallpaper_navigation_preview_t *preview, void *context);
    wallpaper_navigation_release_result_t (*navigation_release)(
        uint32_t gesture_id, int8_t direction,
        const wallpaper_navigation_preview_t *preview,
        uint32_t presentation_generation, uint64_t release_ms,
        void *context);
    void (*navigation_presentation_terminal)(
        uint64_t session_epoch, uint32_t gesture_id,
        uint32_t presentation_generation,
        wallpaper_navigation_presentation_result_t result,
        void *context);
    bool (*swipe_begin)(
        int8_t direction, wallpaper_view_neighbor_t *neighbor,
        void *context);
    void (*transition_complete)(uint32_t item_id, void *context);
    void (*transition_cancel)(uint32_t item_id, void *context);
    bool (*delete_reveal)(void *context);
    void (*delete_tap)(void *context);
    bool (*delete_close)(void *context);
    void (*hold_begin)(void *context);
    void (*hold_release)(void *context);
    void (*hold_cancel)(void *context);
    bool (*preview_request)(uint32_t item_id, void *context);
    void (*preview_close)(void *context);
    void (*interaction_complete)(void *context);
    void *context;
} wallpaper_view_callbacks_t;

void wallpaper_view_drag_begin(
    wallpaper_view_drag_t *drag, int32_t x, int32_t y);
wallpaper_view_drag_axis_t wallpaper_view_drag_update(
    wallpaper_view_drag_t *drag, int32_t x, int32_t y);
bool wallpaper_view_render_icon(lv_obj_t *parent);
bool wallpaper_view_render_carousel(
    lv_obj_t *parent, const wallpaper_view_render_data_t *data,
    const wallpaper_view_callbacks_t *callbacks);
bool wallpaper_view_interaction_active(void);
void wallpaper_view_apply_semantic_ack(
    const wallpaper_view_semantic_ack_t *ack);
bool wallpaper_view_present_queued(
    const wallpaper_view_navigation_presentation_t *presentation);
wallpaper_navigation_presentation_result_t
wallpaper_view_cancel_navigation_presentation(
    wallpaper_navigation_preempt_reason_t reason);
void wallpaper_view_set_hold_progress(bool active, uint8_t percent);
bool wallpaper_view_set_preview_frame(
    const lv_image_dsc_t *image, uint8_t slot, uint32_t sequence);
wallpaper_surface_t *wallpaper_view_surface(void);
bool wallpaper_view_sync_surface(void);
bool wallpaper_view_delete_revealed(void);
bool wallpaper_view_delete_reveal_pending(void);
void wallpaper_view_cancel_input(void);
void wallpaper_view_stop(void);
