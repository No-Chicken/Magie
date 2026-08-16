#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "wallpaper_view.h"

_Static_assert(
    BSP_WALLPAPER_RGB565_BYTES == 434312U,
    "wallpaper PSRAM budget assumes canonical RGB565 size");

typedef void (*wallpaper_controller_modal_abort_cb_t)(void *context);

#define WALLPAPER_NAVIGATION_QUEUE_CAPACITY 32U

typedef enum {
    WALLPAPER_NAV_HEAD_IDLE = 0,
    WALLPAPER_NAV_HEAD_POSTING,
    WALLPAPER_NAV_HEAD_ADMISSION,
    WALLPAPER_NAV_HEAD_PROJECTION,
    WALLPAPER_NAV_HEAD_PRESENTATION,
    WALLPAPER_NAV_HEAD_UNCERTAIN,
} wallpaper_navigation_head_phase_t;

typedef enum {
    WALLPAPER_NAVIGATION_VISIT_READY = 0,
    WALLPAPER_NAVIGATION_FENCED_UNCERTAIN,
    WALLPAPER_NAVIGATION_SESSION_UNAVAILABLE,
} wallpaper_navigation_visit_mode_t;

typedef struct {
    uint64_t session_epoch;
    uint64_t release_ms;
    uint32_t gesture_id;
    uint32_t predecessor_gesture_id;
    uint32_t selection_generation;
    uint32_t catalog_revision;
    uint32_t anchor_item_id;
    uint16_t anchor_visible_index;
    int8_t direction;
    uint8_t preview_result;
    uint32_t presentation_generation;
    uint8_t presentation_result;
    uint8_t presentation_terminal_seen;
    uint8_t reserved[2];
} wallpaper_navigation_intent_t;

typedef struct {
    wallpaper_navigation_intent_t intent;
    wallpaper_navigation_head_phase_t phase;
    uint32_t request_sequence;
    uint32_t payload_digest;
    uint32_t query_nonce;
    uint32_t presentation_generation;
    uint8_t post_attempts;
    uint8_t status_post_attempts;
    uint8_t presentation_terminal_seen;
    uint8_t presentation_result;
} wallpaper_navigation_active_head_t;

typedef struct {
    wallpaper_navigation_active_head_t active;
    wallpaper_navigation_intent_t fifo[WALLPAPER_NAVIGATION_QUEUE_CAPACITY];
    wallpaper_navigation_head_phase_t phase;
    wallpaper_navigation_visit_mode_t visit_mode;
    uint8_t fifo_count, fifo_head, fifo_tail, reserved;
    uint32_t anchor_item_id, active_request_sequence, active_payload_digest;
    uint32_t active_target_item_id, active_presentation_generation;
    uint64_t active_session_epoch;
    uint32_t active_query_nonce;
    uint32_t qualified, submitted, queued, rejected;
    uint32_t task_applied, task_rejected, task_degraded, presented;
    uint32_t last_gesture_id;
    uint8_t last_release_result, input_enabled;
    uint8_t reserved2[2];
} wallpaper_controller_navigation_snapshot_t;

void wallpaper_controller_build(lv_obj_t *screen);
void wallpaper_controller_destroy(void);
void wallpaper_controller_enter(void);
void wallpaper_controller_leave(void);
bool wallpaper_controller_visit_active(void);
bool wallpaper_controller_prepare_modal_preemption(void);
void wallpaper_controller_preempt_navigation(
    wallpaper_navigation_preempt_reason_t reason);
void wallpaper_controller_navigation_tick(uint64_t now_ms);
bool wallpaper_controller_navigation_snapshot(
    wallpaper_controller_navigation_snapshot_t *snapshot);
void wallpaper_controller_set_modal_preemption_abort_callback(
    wallpaper_controller_modal_abort_cb_t callback, void *context);
void wallpaper_controller_state(const app_ui_msg_t *message);
void wallpaper_controller_set_settings_obscured(bool obscured);
bool wallpaper_controller_render_icon(lv_obj_t *parent);
