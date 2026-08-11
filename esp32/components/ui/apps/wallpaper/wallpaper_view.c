#include "wallpaper_view.h"

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_fonts.h"
#include "wallpaper_rgb565_blit.h"

#ifdef ESP_PLATFORM
#include "bsp_display_mask.h"
#include "bsp_eebadge.h"
#include "esp_log.h"
#include "esp_timer.h"
static const char *TAG = "wallpaper_view";
#define WALLPAPER_INPUT_LOG(...) ESP_LOGI(TAG, __VA_ARGS__)
#else
#define WALLPAPER_INPUT_LOG(...) ((void)0)
#endif

#define WALLPAPER_VIEW_IMAGE_PX 464

static lv_obj_t *s_parent;
static lv_obj_t *s_input_target;
static lv_obj_t *s_current_image;
static lv_obj_t *s_neighbor_image;
static const lv_image_dsc_t *s_current_source;
static const lv_image_dsc_t *s_neighbor_source;
static lv_obj_t *s_footer;
static lv_obj_t *s_status;
static lv_obj_t *s_detail;
static lv_obj_t *s_progress;
static lv_obj_t *s_delete_panel;
static lv_obj_t *s_delete_button;
static lv_obj_t *s_delete_label;
static lv_obj_t *s_empty_icon;
static lv_obj_t *s_empty_title;
static lv_obj_t *s_empty_detail;
static lv_obj_t *s_hold_arc;
static lv_obj_t *s_pairing_overlay;
static lv_obj_t *s_pairing_pane;
static lv_obj_t *s_pairing_title;
static lv_obj_t *s_pairing_code;
static lv_obj_t *s_pairing_countdown;
static lv_obj_t *s_pairing_instruction;
static wallpaper_view_drag_t s_pairing_hold_drag;
static bool s_pairing_hold_pressed;
static bool s_pairing_hold_cancelled;
static lv_timer_t *s_ack_timer;
static lv_timer_t *s_delete_ack_timer;
static lv_timer_t *s_close_retry_timer;
static const wallpaper_view_callbacks_t *s_callbacks;
static wallpaper_view_render_data_t s_data;
static wallpaper_view_drag_t s_drag;
static bool s_pressed;
static bool s_interaction_active;
static bool s_hold_cancelled;
static bool s_navigation_requested;
static bool s_navigation_accepted;
static bool s_delete_reveal_requested;
typedef enum {
    WALLPAPER_REVEAL_INTENT_IDLE = 0,
    WALLPAPER_REVEAL_INTENT_ADMITTED,
    WALLPAPER_REVEAL_INTENT_WAITING_OPEN,
    WALLPAPER_REVEAL_INTENT_ACKED_BEFORE_RELEASE,
    WALLPAPER_REVEAL_INTENT_OPEN,
    WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY,
} wallpaper_reveal_intent_state_t;
static wallpaper_reveal_intent_state_t s_reveal_intent;
static uint32_t s_reveal_generation;
static uint32_t s_active_reveal_generation;
static uint32_t s_close_barrier_sequence;
static uint8_t s_close_retry_attempts;
static bool s_close_command_admitted;
static bool s_release_pending;
static bool s_release_wants_commit;
static bool s_settling;
static bool s_vertical_settling;
static bool s_settle_commits;
static bool s_settle_select_current;
static int32_t s_drag_base_y;
static int32_t s_current_y;
static int32_t s_vertical_settle_target;
static bool s_reveal_latched;
static bool s_consume_trailing_click;
static uint8_t s_preview_slot;
static uint32_t s_preview_sequence;
static uint8_t s_preview_retired_slots[3];
static uint32_t s_preview_retired_sequences[3];
static uint8_t s_preview_retired_count;
static uint16_t s_horizontal_position_updates;
static uint32_t s_last_position_tick;
static uint32_t s_max_position_gap_ms;
#ifdef ESP_PLATFORM
static uint8_t s_blit_diagnostic_count;
#endif

static void delete_ack_timer(void)
{
    if (s_ack_timer != NULL) {
        lv_timer_del(s_ack_timer);
        s_ack_timer = NULL;
    }
}

static void delete_reveal_ack_timer(void)
{
    if (s_delete_ack_timer != NULL) {
        lv_timer_del(s_delete_ack_timer);
        s_delete_ack_timer = NULL;
    }
}

void wallpaper_view_drag_begin(
    wallpaper_view_drag_t *drag, int32_t x, int32_t y)
{
    if (drag == NULL) {
        return;
    }
    memset(drag, 0, sizeof(*drag));
    drag->start_x = x;
    drag->start_y = y;
}

wallpaper_view_drag_axis_t wallpaper_view_drag_update(
    wallpaper_view_drag_t *drag, int32_t x, int32_t y)
{
    if (drag == NULL) {
        return WALLPAPER_VIEW_DRAG_UNDECIDED;
    }
    const int32_t dx = x - drag->start_x;
    const int32_t dy = y - drag->start_y;
    if (drag->axis == WALLPAPER_VIEW_DRAG_UNDECIDED) {
        if (abs(dx) < WALLPAPER_VIEW_DIRECTION_LOCK_PX &&
            abs(dy) < WALLPAPER_VIEW_DIRECTION_LOCK_PX) {
            return WALLPAPER_VIEW_DRAG_UNDECIDED;
        }
        drag->axis =
            abs(dx) >= abs(dy)
                ? WALLPAPER_VIEW_DRAG_HORIZONTAL
                : WALLPAPER_VIEW_DRAG_VERTICAL;
    }
    if (drag->axis == WALLPAPER_VIEW_DRAG_HORIZONTAL) {
        drag->offset = dx;
        const int8_t direction = dx < 0 ? 1 : -1;
        if (drag->navigation_direction == 0 ||
            (direction != drag->navigation_direction &&
             abs(dx) >= WALLPAPER_VIEW_DIRECTION_LOCK_PX)) {
            drag->navigation_direction = direction;
        } else if (
            direction != drag->navigation_direction) {
            drag->offset = 0;
        }
    } else {
        drag->offset = dy;
        drag->navigation_direction = 0;
    }
    return (wallpaper_view_drag_axis_t)drag->axis;
}

static lv_obj_t *text(
    lv_obj_t *parent, const char *copy, const lv_font_t *font,
    int32_t width, int32_t y, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    if (label == NULL) {
        return NULL;
    }
    lv_label_set_text(label, copy);
    lv_obj_set_width(label, width);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    return label;
}

static void style_photo_tile(
    lv_obj_t *tile, lv_color_t color, lv_opa_t opacity)
{
    lv_obj_remove_flag(
        tile, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(tile, 14, 0);
    lv_obj_set_style_bg_color(tile, color, 0);
    lv_obj_set_style_bg_opa(tile, opacity, 0);
    lv_obj_set_style_border_color(tile, lv_color_white(), 0);
    lv_obj_set_style_border_width(tile, 4, 0);
    lv_obj_set_style_border_opa(tile, opacity, 0);
    lv_obj_set_style_pad_all(tile, 0, 0);
}

static bool valid(lv_obj_t *object)
{
    return object != NULL && lv_obj_is_valid(object);
}

#ifdef ESP_PLATFORM
static size_t composite_rgb565_surface(
    uint16_t *pixels,
    int32_t x_start, int32_t y_start,
    int32_t x_end, int32_t y_end,
    lv_obj_t *surface,
    const lv_image_dsc_t *source_descriptor)
{
    if (pixels == NULL || !valid(surface) ||
        lv_obj_has_flag(surface, LV_OBJ_FLAG_HIDDEN) ||
        source_descriptor == NULL ||
        source_descriptor->data == NULL ||
        source_descriptor->header.cf != LV_COLOR_FORMAT_RGB565 ||
        source_descriptor->header.w == 0U ||
        source_descriptor->header.h == 0U ||
        (source_descriptor->header.stride & 1U) != 0U ||
        x_start < 0 || y_start < 0 ||
        x_end <= x_start || y_end <= y_start ||
        x_end - x_start > UINT16_MAX ||
        y_end - y_start > UINT16_MAX) {
        return 0U;
    }

    lv_area_t surface_area;
    lv_obj_get_coords(surface, &surface_area);
    lv_area_t copy_area = {
        .x1 = surface_area.x1 > x_start
                  ? surface_area.x1 : x_start,
        .y1 = surface_area.y1 > y_start
                  ? surface_area.y1 : y_start,
        .x2 = surface_area.x2 < x_end - 1
                  ? surface_area.x2 : x_end - 1,
        .y2 = surface_area.y2 < y_end - 1
                  ? surface_area.y2 : y_end - 1,
    };
    if (copy_area.x1 > copy_area.x2 ||
        copy_area.y1 > copy_area.y2) {
        return 0U;
    }

    wallpaper_rgb565_target_t target = {
        .pixels = pixels,
        .stride_pixels = (size_t)(x_end - x_start),
        .width = (uint16_t)(x_end - x_start),
        .height = (uint16_t)(y_end - y_start),
    };
    const wallpaper_rgb565_source_t source = {
        .pixels = (const uint16_t *)source_descriptor->data,
        .stride_pixels = source_descriptor->header.stride / 2U,
        .width = source_descriptor->header.w,
        .height = source_descriptor->header.h,
    };
    const int32_t surface_width =
        surface_area.x2 - surface_area.x1 + 1;
    const int32_t surface_height =
        surface_area.y2 - surface_area.y1 + 1;
    const int32_t source_origin_x =
        ((int32_t)source.width - surface_width) / 2;
    const int32_t source_origin_y =
        ((int32_t)source.height - surface_height) / 2;
    size_t copied_pixels = 0U;
    for (int32_t y = copy_area.y1; y <= copy_area.y2; ++y) {
        int32_t disc_left = 0;
        int32_t disc_right = 0;
        if (!bsp_display_disc_row_span(
                y, source.width, source.height,
                &disc_left, &disc_right)) {
            continue;
        }
        const int32_t row_left =
            copy_area.x1 > disc_left
                ? copy_area.x1 : disc_left;
        const int32_t row_right =
            copy_area.x2 + 1 < disc_right
                ? copy_area.x2 + 1 : disc_right;
        if (row_left >= row_right) {
            continue;
        }
        if ((source_descriptor->header.flags &
                LV_IMAGE_FLAGS_USER1) != 0U) {
            copied_pixels +=
                wallpaper_rgb565_copy_rect_under_nonzero(
                    &target,
                    row_left - x_start,
                    y - y_start,
                    &source,
                    source_origin_x +
                        row_left - surface_area.x1,
                    source_origin_y + y - surface_area.y1,
                    (uint16_t)(row_right - row_left),
                    1U);
        } else {
            copied_pixels +=
                wallpaper_rgb565_copy_rect_under_nonzero_swapped(
                    &target,
                    row_left - x_start,
                    y - y_start,
                    &source,
                    source_origin_x +
                        row_left - surface_area.x1,
                    source_origin_y + y - surface_area.y1,
                    (uint16_t)(row_right - row_left),
                    1U);
        }
    }
    return copied_pixels;
}

static void compose_rgb565_before_submit(
    uint16_t *pixels,
    int32_t x_start, int32_t y_start,
    int32_t x_end, int32_t y_end,
    void *user_ctx)
{
    (void)user_ctx;
    const int64_t started_us = esp_timer_get_time();
    size_t copied_pixels = composite_rgb565_surface(
        pixels, x_start, y_start, x_end, y_end,
        s_current_image, s_current_source);
    copied_pixels += composite_rgb565_surface(
        pixels, x_start, y_start, x_end, y_end,
        s_neighbor_image, s_neighbor_source);
    if (s_blit_diagnostic_count < 8U) {
        ESP_LOGI(
            TAG,
            "EEBADGE_WALLPAPER_COMPOSE seq=%u copied=%u "
            "elapsed_us=%" PRId64 " area=%d,%d..%d,%d",
            (unsigned)s_blit_diagnostic_count++,
            (unsigned)copied_pixels,
            esp_timer_get_time() - started_us,
            x_start, y_start, x_end, y_end);
    }
}
#endif

static void set_image_source(
    lv_obj_t *image,
    const lv_image_dsc_t **slot,
    const lv_image_dsc_t *source)
{
    if (!valid(image) || slot == NULL || *slot == source) {
        return;
    }
#if defined(LV_IMAGE_HEADER_MAGIC) && defined(ESP_PLATFORM)
    lv_obj_invalidate(image);
    *slot = source;
    lv_obj_invalidate(image);
#else
    *slot = source;
    lv_image_set_src(image, source);
#endif
}

static void release_preview_frames(void)
{
    if (s_callbacks != NULL &&
        s_callbacks->frame_draw_complete != NULL) {
        if (s_preview_sequence != 0U) {
            s_callbacks->frame_draw_complete(
                s_preview_slot, s_preview_sequence,
                s_callbacks->context);
        }
        for (uint8_t index = 0U;
             index < s_preview_retired_count; ++index) {
            s_callbacks->frame_draw_complete(
                s_preview_retired_slots[index],
                s_preview_retired_sequences[index],
                s_callbacks->context);
        }
    }
    s_preview_slot = 0U;
    s_preview_sequence = 0U;
    s_preview_retired_count = 0U;
}

static void preview_draw_post_cb(lv_event_t *event)
{
    (void)event;
    if (s_preview_retired_count == 0U ||
        s_callbacks == NULL ||
        s_callbacks->frame_draw_complete == NULL) {
        return;
    }
    for (uint8_t index = 0U;
         index < s_preview_retired_count; ++index) {
        s_callbacks->frame_draw_complete(
            s_preview_retired_slots[index],
            s_preview_retired_sequences[index],
            s_callbacks->context);
    }
    s_preview_retired_count = 0U;
}

static void show(lv_obj_t *object, bool visible)
{
    if (!valid(object)) {
        return;
    }
    if (visible) {
        lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
    }
}

static void reset_horizontal_position_diagnostic(void)
{
    s_horizontal_position_updates = 0U;
    s_max_position_gap_ms = 0U;
#ifdef ESP_PLATFORM
    s_last_position_tick = lv_tick_get();
#else
    s_last_position_tick = 0U;
#endif
}

static void record_horizontal_position_update(void)
{
    uint32_t gap_ms = 0U;
#ifdef ESP_PLATFORM
    gap_ms = lv_tick_elaps(s_last_position_tick);
    s_last_position_tick = lv_tick_get();
#endif
    ++s_horizontal_position_updates;
    if (gap_ms > s_max_position_gap_ms) {
        s_max_position_gap_ms = gap_ms;
    }
}

static void cancel_hold(void)
{
    if (!s_hold_cancelled && s_callbacks != NULL &&
        s_callbacks->hold_cancel != NULL) {
        s_callbacks->hold_cancel(s_callbacks->context);
        s_hold_cancelled = true;
    }
}

static int32_t neighbor_origin(void)
{
    return s_drag.navigation_direction > 0
               ? WALLPAPER_VIEW_IMAGE_PX
               : -WALLPAPER_VIEW_IMAGE_PX;
}

static void position_horizontal(int32_t offset)
{
    if (s_data.neighbor_image == NULL) {
        if (valid(s_current_image)) {
            lv_obj_set_pos(s_current_image, 0, 0);
            s_current_y = 0;
            s_reveal_latched = false;
        }
        if (valid(s_neighbor_image)) {
            lv_obj_set_pos(s_neighbor_image, 0, 0);
        }
        return;
    }
    if (valid(s_current_image)) {
        lv_obj_set_pos(s_current_image, offset, 0);
        s_current_y = 0;
        s_reveal_latched = false;
    }
    if (valid(s_neighbor_image) &&
        s_data.neighbor_image != NULL) {
        lv_obj_set_pos(
            s_neighbor_image, neighbor_origin() + offset, 0);
    }
}

static void clear_horizontal_neighbor(void)
{
    s_data.neighbor_image = NULL;
    s_data.neighbor_item_id = 0U;
    s_data.neighbor_direction = 0;
    s_data.neighbor_failed = false;
    s_drag.offset = 0;
    if (valid(s_current_image)) {
        lv_obj_set_pos(s_current_image, 0, 0);
    }
    if (valid(s_neighbor_image)) {
        set_image_source(
            s_neighbor_image, &s_neighbor_source, NULL);
        show(s_neighbor_image, false);
        lv_obj_set_pos(s_neighbor_image, 0, 0);
    }
}

static void reject_horizontal_neighbor(
    bool transition_active, int8_t direction)
{
    const int32_t offset = s_drag.offset;
    clear_horizontal_neighbor();
    s_drag.offset = offset;
    s_data.neighbor_failed = true;
    s_data.transition_active = transition_active;
    s_data.neighbor_direction = direction;
}

static bool bind_horizontal_neighbor(
    const wallpaper_view_neighbor_t *neighbor)
{
    if (neighbor == NULL || neighbor->image == NULL ||
        neighbor->item_id == 0U || neighbor->direction == 0 ||
        !valid(s_neighbor_image)) {
        clear_horizontal_neighbor();
        return false;
    }
    s_data.neighbor_image = neighbor->image;
    s_data.neighbor_item_id = neighbor->item_id;
    s_data.neighbor_direction = neighbor->direction;
    s_data.neighbor_failed = false;
    set_image_source(
        s_neighbor_image, &s_neighbor_source, neighbor->image);
    show(s_neighbor_image, true);
    lv_obj_set_pos(
        s_neighbor_image,
        neighbor->direction > 0
            ? WALLPAPER_VIEW_IMAGE_PX
            : -WALLPAPER_VIEW_IMAGE_PX,
        0);
    return true;
}

static void position_vertical(int32_t offset)
{
    const int32_t position = s_drag_base_y + offset;
    if (valid(s_current_image)) {
        lv_obj_set_pos(s_current_image, 0, position);
        s_current_y = position;
    }
    if (valid(s_neighbor_image) &&
        s_data.neighbor_image != NULL) {
        const int8_t direction =
            s_data.neighbor_direction != 0
                ? s_data.neighbor_direction
                : s_drag.navigation_direction;
        const int32_t origin =
            direction > 0
                ? WALLPAPER_VIEW_IMAGE_PX
                : -WALLPAPER_VIEW_IMAGE_PX;
        lv_obj_set_pos(s_neighbor_image, origin, position);
    }
}

static void set_image_x(void *object, int32_t value)
{
    lv_obj_set_x((lv_obj_t *)object, value);
}

static void set_image_y(void *object, int32_t value)
{
    lv_obj_set_y((lv_obj_t *)object, value);
    if (object == s_current_image) {
        s_current_y = value;
    }
}

static void cancel_animations(void)
{
    if (valid(s_current_image)) {
        (void)lv_anim_delete(s_current_image, set_image_x);
        (void)lv_anim_delete(s_current_image, set_image_y);
    }
    if (valid(s_neighbor_image)) {
        (void)lv_anim_delete(s_neighbor_image, set_image_x);
        (void)lv_anim_delete(s_neighbor_image, set_image_y);
    }
}

static void complete_interaction(void)
{
    if (!s_interaction_active) {
        return;
    }
    s_interaction_active = false;
    if (s_callbacks != NULL &&
        s_callbacks->interaction_complete != NULL) {
        s_callbacks->interaction_complete(s_callbacks->context);
    }
}

static void settle_ready(lv_anim_t *animation)
{
    (void)animation;
    const bool commit = s_settle_commits;
    const bool select_current = s_settle_select_current;
    s_settling = false;
    s_settle_commits = false;
    s_settle_select_current = false;
    if (s_callbacks == NULL) {
        return;
    }
    if (commit && s_callbacks->transition_complete != NULL &&
        s_data.neighbor_item_id != 0U) {
        s_callbacks->transition_complete(
            s_data.neighbor_item_id, s_callbacks->context);
    } else if (
        select_current &&
        s_callbacks->transition_cancel != NULL &&
        s_data.current_item_id != 0U) {
        s_callbacks->transition_cancel(
            s_data.current_item_id, s_callbacks->context);
    }
    complete_interaction();
}

static void start_animation(
    lv_obj_t *object, lv_anim_exec_xcb_t exec,
    int32_t start, int32_t end,
    lv_anim_completed_cb_t ready)
{
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, object);
    lv_anim_set_exec_cb(&animation, exec);
    lv_anim_set_values(&animation, start, end);
    lv_anim_set_duration(&animation, WALLPAPER_VIEW_SETTLE_MS);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    if (ready != NULL) {
        lv_anim_set_ready_cb(&animation, ready);
    }
    (void)lv_anim_start(&animation);
}

static void begin_horizontal_settle(bool commit)
{
    delete_ack_timer();
    cancel_animations();
    s_release_pending = false;
    s_settling = true;
    s_vertical_settling = false;
    s_settle_commits = commit;
    s_settle_select_current =
        !commit && s_navigation_accepted;
    const bool has_neighbor =
        s_navigation_accepted &&
        s_data.neighbor_image != NULL;
    if (!has_neighbor) {
        position_horizontal(0);
    }
    const int32_t current_start =
        has_neighbor ? s_drag.offset : 0;
    if (commit && s_data.neighbor_image != NULL) {
        const int32_t origin = neighbor_origin();
        start_animation(
            s_neighbor_image, set_image_x,
            origin + current_start, 0, NULL);
        start_animation(
            s_current_image, set_image_x, current_start,
            s_drag.navigation_direction > 0
                ? -WALLPAPER_VIEW_IMAGE_PX
                : WALLPAPER_VIEW_IMAGE_PX,
            settle_ready);
    } else {
        if (s_navigation_accepted &&
            s_data.neighbor_image != NULL) {
            const int32_t origin = neighbor_origin();
            start_animation(
                s_neighbor_image, set_image_x,
                origin + current_start, origin, NULL);
        }
        start_animation(
            s_current_image, set_image_x,
            current_start, 0, settle_ready);
    }
}

static void vertical_settle_ready(lv_anim_t *animation)
{
    (void)animation;
    s_settling = false;
    s_vertical_settling = false;
    s_reveal_latched =
        s_vertical_settle_target ==
        WALLPAPER_VIEW_DELETE_REVEAL_PX;
    complete_interaction();
}

static void begin_vertical_settle(int32_t target)
{
    cancel_animations();
    s_settling = true;
    s_vertical_settling = true;
    s_vertical_settle_target = target;
    start_animation(
        s_current_image, set_image_y,
        s_current_y, target, vertical_settle_ready);
}

static bool state_sequence_after(
    uint32_t sequence, uint32_t baseline)
{
    return (int32_t)(sequence - baseline) > 0;
}

static uint32_t next_reveal_generation(void)
{
    ++s_reveal_generation;
    if (s_reveal_generation == 0U) {
        ++s_reveal_generation;
    }
    return s_reveal_generation;
}

static void delete_close_retry_timer(void)
{
    if (s_close_retry_timer != NULL) {
        lv_timer_del(s_close_retry_timer);
        s_close_retry_timer = NULL;
    }
}

static void close_retry_cb(lv_timer_t *timer);

static void try_close_recovery_admission(void)
{
    if (s_reveal_intent !=
            WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY ||
        s_close_command_admitted) {
        delete_close_retry_timer();
        return;
    }
    if (s_close_retry_timer != NULL) {
        return;
    }
    if (s_close_retry_attempts >=
        WALLPAPER_VIEW_CLOSE_RETRY_LIMIT) {
        delete_close_retry_timer();
        return;
    }
    if (s_callbacks != NULL &&
        s_callbacks->delete_close != NULL &&
        s_callbacks->delete_close(s_callbacks->context)) {
        s_close_command_admitted = true;
        delete_close_retry_timer();
        return;
    }
    ++s_close_retry_attempts;
    if (s_close_retry_attempts >=
        WALLPAPER_VIEW_CLOSE_RETRY_LIMIT) {
        delete_close_retry_timer();
        return;
    }
    if (s_close_retry_timer == NULL) {
        s_close_retry_timer = lv_timer_create(
            close_retry_cb,
            WALLPAPER_VIEW_CLOSE_RETRY_MS, NULL);
    }
}

static void close_retry_cb(lv_timer_t *timer)
{
    if (timer != s_close_retry_timer) {
        return;
    }
    s_close_retry_timer = NULL;
    lv_timer_del(timer);
    try_close_recovery_admission();
}

static void begin_close_recovery(void)
{
    delete_reveal_ack_timer();
    s_delete_reveal_requested = false;
    s_reveal_latched = false;
    if (s_reveal_intent !=
        WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY) {
        s_reveal_intent =
            WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY;
        s_close_barrier_sequence =
            s_data.state_sequence;
        s_close_retry_attempts = 0U;
        s_close_command_admitted = false;
        delete_close_retry_timer();
    }
    try_close_recovery_admission();
    begin_vertical_settle(0);
}

static void restart_close_recovery(void)
{
    if (s_reveal_intent ==
            WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY &&
        !s_close_command_admitted) {
        delete_close_retry_timer();
        s_close_retry_attempts = 0U;
    }
    begin_close_recovery();
}

static void delete_ack_timeout_cb(lv_timer_t *timer)
{
    if (timer != s_delete_ack_timer) {
        return;
    }
    s_delete_ack_timer = NULL;
    lv_timer_del(timer);
    if (s_reveal_intent ==
        WALLPAPER_REVEAL_INTENT_WAITING_OPEN) {
        begin_close_recovery();
    }
}

static void start_delete_ack_timer(void)
{
    if (s_delete_ack_timer != NULL) {
        return;
    }
    s_reveal_intent =
        WALLPAPER_REVEAL_INTENT_WAITING_OPEN;
    s_delete_ack_timer = lv_timer_create(
        delete_ack_timeout_cb,
        WALLPAPER_VIEW_ACK_TIMEOUT_MS, NULL);
    if (s_delete_ack_timer == NULL) {
        begin_close_recovery();
    }
}

static void ack_timeout_cb(lv_timer_t *timer)
{
    if (timer != s_ack_timer) {
        return;
    }
    s_ack_timer = NULL;
    lv_timer_del(timer);
    if (s_release_pending) {
        begin_horizontal_settle(false);
    }
}

static void start_ack_timer(void)
{
    if (s_ack_timer != NULL) {
        return;
    }
    s_ack_timer = lv_timer_create(
        ack_timeout_cb, WALLPAPER_VIEW_ACK_TIMEOUT_MS, NULL);
    if (s_ack_timer == NULL) {
        begin_horizontal_settle(false);
    }
}

static void resolve_release(void)
{
    if (!s_release_pending) {
        return;
    }
    if (!s_navigation_accepted || !s_release_wants_commit) {
        begin_horizontal_settle(false);
        return;
    }
    if (s_data.transition_active &&
        s_data.neighbor_image != NULL) {
        begin_horizontal_settle(true);
    } else if (
        s_data.neighbor_failed) {
        begin_horizontal_settle(false);
    } else {
        start_ack_timer();
    }
}

static void interrupt_ack_for_new_gesture(void)
{
    if (s_ack_timer == NULL) {
        return;
    }
    delete_ack_timer();
    s_release_pending = false;
    if (valid(s_current_image)) {
        lv_obj_set_pos(s_current_image, 0, 0);
    }
    if (s_navigation_accepted &&
        s_callbacks != NULL &&
        s_callbacks->transition_cancel != NULL &&
        s_data.current_item_id != 0U) {
        s_callbacks->transition_cancel(
            s_data.current_item_id, s_callbacks->context);
    }
}

static void interrupt_delete_ack_for_new_gesture(void)
{
    if (s_reveal_intent ==
            WALLPAPER_REVEAL_INTENT_IDLE ||
        s_reveal_intent ==
            WALLPAPER_REVEAL_INTENT_OPEN) {
        return;
    }
    restart_close_recovery();
    cancel_animations();
    s_settling = false;
    s_vertical_settling = false;
    if (valid(s_current_image)) {
        lv_obj_set_pos(s_current_image, 0, s_current_y);
    }
}

static void interrupt_settle_for_new_gesture(void)
{
    if (!s_settling) {
        return;
    }
    const bool vertical_settle = s_vertical_settling;
    const bool cancel_transition =
        s_settle_commits || s_settle_select_current;
    cancel_animations();
    s_settling = false;
    s_vertical_settling = false;
    s_settle_commits = false;
    s_settle_select_current = false;
    if (vertical_settle) {
        return;
    }
    if (valid(s_current_image)) {
        lv_obj_set_pos(s_current_image, 0, 0);
    }
    if (valid(s_neighbor_image)) {
        const int32_t origin =
            s_data.neighbor_image == NULL
                ? 0
                : (s_data.neighbor_direction > 0
                       ? WALLPAPER_VIEW_IMAGE_PX
                       : -WALLPAPER_VIEW_IMAGE_PX);
        lv_obj_set_pos(s_neighbor_image, origin, 0);
    }
    if (cancel_transition && s_callbacks != NULL &&
        s_callbacks->transition_cancel != NULL &&
        s_data.current_item_id != 0U) {
        s_callbacks->transition_cancel(
            s_data.current_item_id, s_callbacks->context);
    }
}

static void read_point(lv_point_t *point)
{
    if (point == NULL) {
        return;
    }
    *point = (lv_point_t){0};
    lv_indev_t *indev = lv_indev_active();
    if (indev != NULL) {
        lv_indev_get_point(indev, point);
    }
}

static bool input_blocked(void)
{
    if (s_data.pairing.visible) {
        return true;
    }
    if (s_data.mode == WALLPAPER_VIEW_MODE_PREVIEW) {
        return false;
    }
    return !s_data.input_enabled ||
           s_data.cache_loading ||
           s_data.delete_state ==
               APP_UI_WALLPAPER_DELETE_PENDING;
}

static void input_event_cb(lv_event_t *event)
{
    if (s_callbacks == NULL) {
        return;
    }
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_CLICKED) {
        if (s_consume_trailing_click) {
            s_consume_trailing_click = false;
            WALLPAPER_INPUT_LOG("trailing-click consumed");
            return;
        }
        if (s_data.mode == WALLPAPER_VIEW_MODE_PREVIEW &&
            s_callbacks->preview_close != NULL) {
            s_callbacks->preview_close(s_callbacks->context);
            return;
        }
        if (!input_blocked() &&
            s_data.mode == WALLPAPER_VIEW_MODE_GALLERY &&
            s_data.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED &&
            s_callbacks->preview_request != NULL &&
            s_data.current_item_id != 0U) {
            (void)s_callbacks->preview_request(
                s_data.current_item_id, s_callbacks->context);
            return;
        }
        if (!input_blocked() &&
            (s_data.delete_state !=
                 APP_UI_WALLPAPER_DELETE_CLOSED ||
             s_reveal_latched) &&
            s_callbacks->delete_close != NULL) {
            restart_close_recovery();
        }
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        if (input_blocked()) {
            s_pressed = false;
            return;
        }
        interrupt_delete_ack_for_new_gesture();
        interrupt_ack_for_new_gesture();
        interrupt_settle_for_new_gesture();
        lv_point_t point;
        read_point(&point);
        wallpaper_view_drag_begin(&s_drag, point.x, point.y);
        s_consume_trailing_click = false;
        s_drag_base_y = s_current_y;
        s_pressed = true;
        s_interaction_active = true;
        s_hold_cancelled = false;
        s_navigation_requested = false;
        s_navigation_accepted = false;
        s_delete_reveal_requested = false;
        s_release_pending = false;
        s_release_wants_commit = false;
        reset_horizontal_position_diagnostic();
        if (s_callbacks->hold_begin != NULL) {
            s_callbacks->hold_begin(s_callbacks->context);
        }
        WALLPAPER_INPUT_LOG(
            "press x=%ld y=%ld total=%u",
            (long)point.x, (long)point.y,
            (unsigned)s_data.total_count);
        return;
    }
    const bool cancel_event =
        code == LV_EVENT_PRESS_LOST ||
        code == LV_EVENT_INDEV_RESET ||
        code == LV_EVENT_CANCEL;
    if (cancel_event) {
        s_consume_trailing_click = false;
        WALLPAPER_INPUT_LOG(
            "cancel code=%d axis=%u offset=%ld total=%u "
            "direction=%d updates=%u max_gap_ms=%lu commit=0 "
            "current=%lu neighbor=%lu delete_state=%u "
            "reveal_intent=%u",
            (int)code, (unsigned)s_drag.axis,
            (long)s_drag.offset, (unsigned)s_data.total_count,
            (int)s_drag.navigation_direction,
            (unsigned)s_horizontal_position_updates,
            (unsigned long)s_max_position_gap_ms,
            (unsigned long)s_data.current_item_id,
            (unsigned long)s_data.neighbor_item_id,
            (unsigned)s_data.delete_state,
            (unsigned)s_reveal_intent);
        if (s_reveal_intent ==
                WALLPAPER_REVEAL_INTENT_WAITING_OPEN ||
            s_reveal_intent ==
                WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY) {
            restart_close_recovery();
            return;
        }
        if (s_ack_timer != NULL) {
            begin_horizontal_settle(false);
            return;
        }
    }
    if (!s_pressed ||
        (input_blocked() && code == LV_EVENT_PRESSING)) {
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        if (s_data.mode == WALLPAPER_VIEW_MODE_PREVIEW) {
            return;
        }
        lv_point_t point;
        read_point(&point);
        const bool axis_was_undecided =
            s_drag.axis == WALLPAPER_VIEW_DRAG_UNDECIDED;
        const int8_t direction_before =
            s_drag.navigation_direction;
        const wallpaper_view_drag_axis_t axis =
            wallpaper_view_drag_update(
                &s_drag, point.x, point.y);
        if (axis == WALLPAPER_VIEW_DRAG_HORIZONTAL) {
            cancel_hold();
            if (direction_before != 0 &&
                s_drag.navigation_direction != direction_before) {
                const int32_t offset = s_drag.offset;
                s_navigation_requested = false;
                s_navigation_accepted = false;
                clear_horizontal_neighbor();
                s_drag.offset = offset;
            }
            if (!s_navigation_requested) {
                s_navigation_requested = true;
                if (s_callbacks->swipe_begin != NULL) {
                    wallpaper_view_neighbor_t neighbor = {0};
                    s_navigation_accepted =
                        s_callbacks->swipe_begin(
                            s_drag.navigation_direction,
                            &neighbor,
                            s_callbacks->context);
                    if (s_navigation_accepted) {
                        s_navigation_accepted =
                            bind_horizontal_neighbor(&neighbor);
                    } else {
                        clear_horizontal_neighbor();
                    }
                }
            }
            if (s_navigation_accepted &&
                s_data.neighbor_image != NULL) {
                record_horizontal_position_update();
                position_horizontal(s_drag.offset);
            } else {
                position_horizontal(0);
            }
        } else if (axis == WALLPAPER_VIEW_DRAG_VERTICAL) {
            cancel_hold();
            position_vertical(s_drag.offset);
            if (!s_delete_reveal_requested &&
                s_drag.offset >=
                    WALLPAPER_VIEW_DELETE_REVEAL_PX &&
                !s_data.delete_blocked &&
                s_callbacks->delete_reveal != NULL &&
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_IDLE) {
                s_delete_reveal_requested = true;
                if (s_callbacks->delete_reveal(
                        s_callbacks->context)) {
                    s_active_reveal_generation =
                        next_reveal_generation();
                    s_reveal_intent =
                        WALLPAPER_REVEAL_INTENT_ADMITTED;
                }
            } else if (
                !s_delete_reveal_requested &&
                s_drag.offset >=
                    WALLPAPER_VIEW_DELETE_REVEAL_PX &&
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY) {
                s_delete_reveal_requested = true;
                begin_close_recovery();
            }
        }
        if (axis_was_undecided &&
            axis != WALLPAPER_VIEW_DRAG_UNDECIDED) {
            WALLPAPER_INPUT_LOG(
                "axis-lock x=%ld y=%ld dx=%ld dy=%ld "
                "axis=%s total=%u nav_accepted=%u "
                "delete_state=%u reveal_intent=%u",
                (long)point.x, (long)point.y,
                (long)(point.x - s_drag.start_x),
                (long)(point.y - s_drag.start_y),
                axis == WALLPAPER_VIEW_DRAG_HORIZONTAL
                    ? "horizontal" : "vertical",
                (unsigned)s_data.total_count,
                s_navigation_accepted ? 1U : 0U,
                (unsigned)s_data.delete_state,
                (unsigned)s_reveal_intent);
        }
        return;
    }
    if (code == LV_EVENT_RELEASED) {
        s_pressed = false;
        s_consume_trailing_click =
            s_drag.axis != WALLPAPER_VIEW_DRAG_UNDECIDED;
        const bool commit_intent =
            s_drag.axis == WALLPAPER_VIEW_DRAG_HORIZONTAL &&
            abs(s_drag.offset) >= WALLPAPER_VIEW_COMMIT_PX &&
            ((s_drag.navigation_direction > 0 &&
              s_drag.offset < 0) ||
             (s_drag.navigation_direction < 0 &&
              s_drag.offset > 0));
        WALLPAPER_INPUT_LOG(
            "release axis=%u offset=%ld total=%u trailing=%u "
            "direction=%d updates=%u max_gap_ms=%lu commit=%u "
            "current=%lu neighbor=%lu delete_state=%u "
            "reveal_intent=%u",
            (unsigned)s_drag.axis, (long)s_drag.offset,
            (unsigned)s_data.total_count,
            s_consume_trailing_click ? 1U : 0U,
            (int)s_drag.navigation_direction,
            (unsigned)s_horizontal_position_updates,
            (unsigned long)s_max_position_gap_ms,
            commit_intent ? 1U : 0U,
            (unsigned long)s_data.current_item_id,
            (unsigned long)s_data.neighbor_item_id,
            (unsigned)s_data.delete_state,
            (unsigned)s_reveal_intent);
        if (s_drag.axis == WALLPAPER_VIEW_DRAG_HORIZONTAL) {
            s_release_pending = true;
            s_release_wants_commit = commit_intent;
            resolve_release();
        } else if (
            s_drag.axis == WALLPAPER_VIEW_DRAG_VERTICAL) {
            if (s_drag.offset < 0 &&
                s_data.delete_state !=
                    APP_UI_WALLPAPER_DELETE_CLOSED &&
                s_callbacks->delete_close != NULL) {
                begin_close_recovery();
            }
            const bool reveal_threshold =
                (s_reveal_intent ==
                     WALLPAPER_REVEAL_INTENT_ADMITTED ||
                 s_reveal_intent ==
                     WALLPAPER_REVEAL_INTENT_ACKED_BEFORE_RELEASE) &&
                s_drag.offset >=
                    WALLPAPER_VIEW_DELETE_REVEAL_PX;
            if (reveal_threshold &&
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_ACKED_BEFORE_RELEASE) {
                s_delete_reveal_requested = false;
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_OPEN;
                s_reveal_latched = true;
                begin_vertical_settle(
                    WALLPAPER_VIEW_DELETE_REVEAL_PX);
            } else if (
                reveal_threshold &&
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_ADMITTED) {
                start_delete_ack_timer();
            } else if (
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY ||
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_ADMITTED ||
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_ACKED_BEFORE_RELEASE) {
                begin_close_recovery();
            } else {
                begin_vertical_settle(0);
            }
        } else if (s_data.mode == WALLPAPER_VIEW_MODE_PREVIEW &&
                   !s_hold_cancelled &&
                   s_callbacks->preview_close != NULL) {
            cancel_hold();
            s_consume_trailing_click = true;
            s_callbacks->preview_close(s_callbacks->context);
            complete_interaction();
        } else if (!s_hold_cancelled &&
                   s_callbacks->hold_release != NULL) {
            s_callbacks->hold_release(s_callbacks->context);
            complete_interaction();
        } else {
            complete_interaction();
        }
        return;
    }
    if (cancel_event) {
        s_pressed = false;
        cancel_hold();
        if (s_data.mode == WALLPAPER_VIEW_MODE_PREVIEW &&
            s_callbacks->preview_close != NULL) {
            s_consume_trailing_click = true;
            s_callbacks->preview_close(s_callbacks->context);
            complete_interaction();
            return;
        }
        if (s_drag.axis == WALLPAPER_VIEW_DRAG_HORIZONTAL) {
            s_release_pending = true;
            s_release_wants_commit = false;
            resolve_release();
        } else if (
            s_drag.axis == WALLPAPER_VIEW_DRAG_VERTICAL) {
            if (s_drag.offset < 0 &&
                s_data.delete_state !=
                    APP_UI_WALLPAPER_DELETE_CLOSED &&
                s_callbacks->delete_close != NULL) {
                begin_close_recovery();
            } else if (
                s_reveal_intent !=
                    WALLPAPER_REVEAL_INTENT_IDLE) {
                begin_close_recovery();
            } else {
                begin_vertical_settle(0);
            }
        } else {
            complete_interaction();
        }
    }
}

static void delete_cb(lv_event_t *event)
{
    (void)event;
    if (s_callbacks != NULL &&
        s_callbacks->delete_tap != NULL &&
        !input_blocked()) {
        s_callbacks->delete_tap(s_callbacks->context);
    }
}

static void register_input_events(void)
{
    static const lv_event_code_t events[] = {
        LV_EVENT_PRESSED,
        LV_EVENT_PRESSING,
        LV_EVENT_RELEASED,
        LV_EVENT_CLICKED,
        LV_EVENT_PRESS_LOST,
        LV_EVENT_INDEV_RESET,
        LV_EVENT_CANCEL,
    };
    for (size_t index = 0U;
         index < sizeof(events) / sizeof(events[0]); ++index) {
        lv_obj_add_event_cb(
            s_input_target, input_event_cb, events[index], NULL);
    }
}

static void unregister_input_events(void)
{
    if (valid(s_input_target)) {
        (void)lv_obj_remove_event_cb_with_user_data(
            s_input_target, input_event_cb, NULL);
    }
}

static bool create_hold_arc(lv_obj_t *parent)
{
    s_hold_arc = lv_arc_create(parent);
    if (s_hold_arc == NULL) {
        return false;
    }
    lv_obj_set_size(s_hold_arc, 420, 420);
    lv_obj_center(s_hold_arc);
    lv_obj_remove_flag(s_hold_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(
        s_hold_arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(s_hold_arc, 0, 100);
    lv_arc_set_rotation(s_hold_arc, 270);
    lv_arc_set_value(s_hold_arc, 0);
    lv_obj_set_style_arc_opa(
        s_hold_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(
        s_hold_arc, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        s_hold_arc, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(
        s_hold_arc, true, LV_PART_INDICATOR);
    lv_obj_add_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
    return true;
}

static void reset_pairing_hold(bool notify_cancel)
{
    if (notify_cancel && s_pairing_hold_pressed &&
        !s_pairing_hold_cancelled && s_callbacks != NULL &&
        s_callbacks->hold_cancel != NULL) {
        s_callbacks->hold_cancel(s_callbacks->context);
    }
    memset(&s_pairing_hold_drag, 0, sizeof(s_pairing_hold_drag));
    s_pairing_hold_pressed = false;
    s_pairing_hold_cancelled = false;
}

static void cancel_pairing_hold(void)
{
    if (!s_pairing_hold_pressed || s_pairing_hold_cancelled) {
        return;
    }
    if (s_callbacks != NULL && s_callbacks->hold_cancel != NULL) {
        s_callbacks->hold_cancel(s_callbacks->context);
    }
    s_pairing_hold_cancelled = true;
}

static void pairing_overlay_event_cb(lv_event_t *event)
{
    if (event == NULL || s_callbacks == NULL) {
        return;
    }
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        if (s_pairing_hold_pressed) {
            return;
        }
        lv_point_t point;
        read_point(&point);
        wallpaper_view_drag_begin(
            &s_pairing_hold_drag, point.x, point.y);
        s_pairing_hold_pressed = true;
        s_pairing_hold_cancelled = false;
        if (s_callbacks->hold_begin != NULL) {
            s_callbacks->hold_begin(s_callbacks->context);
        }
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        if (!s_pairing_hold_pressed || s_pairing_hold_cancelled) {
            return;
        }
        lv_point_t point;
        read_point(&point);
        if (wallpaper_view_drag_update(
                &s_pairing_hold_drag, point.x, point.y) !=
            WALLPAPER_VIEW_DRAG_UNDECIDED) {
            cancel_pairing_hold();
        }
        return;
    }
    if (code == LV_EVENT_RELEASED) {
        if (!s_pairing_hold_pressed) {
            return;
        }
        if (!s_pairing_hold_cancelled &&
            s_callbacks->hold_release != NULL) {
            s_callbacks->hold_release(s_callbacks->context);
        }
        reset_pairing_hold(false);
        return;
    }
    if (code == LV_EVENT_PRESS_LOST ||
        code == LV_EVENT_INDEV_RESET || code == LV_EVENT_CANCEL) {
        cancel_pairing_hold();
        reset_pairing_hold(false);
    }
}

static void register_pairing_overlay_events(void)
{
    static const lv_event_code_t events[] = {
        LV_EVENT_PRESSED,
        LV_EVENT_PRESSING,
        LV_EVENT_RELEASED,
        LV_EVENT_CLICKED,
        LV_EVENT_PRESS_LOST,
        LV_EVENT_INDEV_RESET,
        LV_EVENT_CANCEL,
    };
    for (size_t index = 0U;
         index < sizeof(events) / sizeof(events[0]); ++index) {
        lv_obj_add_event_cb(
            s_pairing_overlay, pairing_overlay_event_cb,
            events[index], NULL);
    }
}

static void destroy_pairing_modal(void)
{
    reset_pairing_hold(true);
    if (valid(s_pairing_title)) {
        lv_label_set_text(s_pairing_title, "");
    }
    if (valid(s_pairing_code)) {
        lv_label_set_text(s_pairing_code, "");
    }
    if (valid(s_pairing_countdown)) {
        lv_label_set_text(s_pairing_countdown, "");
    }
    if (valid(s_pairing_instruction)) {
        lv_label_set_text(s_pairing_instruction, "");
    }
    if (valid(s_pairing_overlay)) {
        lv_obj_delete(s_pairing_overlay);
    }
    s_pairing_overlay = NULL;
    s_pairing_pane = NULL;
    s_pairing_title = NULL;
    s_pairing_code = NULL;
    s_pairing_countdown = NULL;
    s_pairing_instruction = NULL;
}

static bool create_pairing_modal(lv_obj_t *parent)
{
    if (valid(s_pairing_overlay)) {
        return true;
    }
    destroy_pairing_modal();
    s_pairing_overlay = lv_obj_create(parent);
    if (s_pairing_overlay == NULL) {
        return false;
    }
    lv_obj_set_size(
        s_pairing_overlay, WALLPAPER_VIEW_IMAGE_PX,
        WALLPAPER_VIEW_IMAGE_PX);
    lv_obj_center(s_pairing_overlay);
    lv_obj_remove_flag(s_pairing_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_pairing_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_pairing_overlay, 0, 0);
    lv_obj_set_style_clip_corner(s_pairing_overlay, false, 0);
    lv_obj_set_style_bg_color(
        s_pairing_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_pairing_overlay, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_pairing_overlay, 0, 0);
    lv_obj_set_style_pad_all(s_pairing_overlay, 0, 0);
    register_pairing_overlay_events();

    s_pairing_pane = lv_obj_create(s_pairing_overlay);
    if (s_pairing_pane == NULL) {
        destroy_pairing_modal();
        return false;
    }
    lv_obj_set_size(s_pairing_pane, 360, 250);
    lv_obj_center(s_pairing_pane);
    lv_obj_remove_flag(
        s_pairing_pane,
        LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_pairing_pane, 28, 0);
    lv_obj_set_style_bg_color(
        s_pairing_pane, lv_color_hex(0x121B2E), 0);
    lv_obj_set_style_bg_opa(s_pairing_pane, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_pairing_pane, 0, 0);
    lv_obj_set_style_pad_all(s_pairing_pane, 0, 0);

    s_pairing_title = text(
        s_pairing_pane, "Pair new device", UI_FONT_22,
        320, 28, 0xFFFFFF);
    s_pairing_code = text(
        s_pairing_pane, "", UI_FONT_22,
        320, 84, 0x8CB9FF);
    s_pairing_countdown = text(
        s_pairing_pane, "", UI_FONT_16,
        320, 132, 0xFFFFFF);
    s_pairing_instruction = text(
        s_pairing_pane, "Confirm this code on your phone",
        UI_FONT_16, 320, 174, 0xB9C5DC);
    if (s_pairing_title == NULL || s_pairing_code == NULL ||
        s_pairing_countdown == NULL ||
        s_pairing_instruction == NULL) {
        destroy_pairing_modal();
        return false;
    }
    lv_obj_move_foreground(s_pairing_overlay);
    return true;
}

static bool update_pairing_modal(void)
{
    if (!s_data.pairing.visible) {
        destroy_pairing_modal();
        return true;
    }
    if (!create_pairing_modal(s_parent)) {
        return false;
    }
    char countdown[8];
    (void)snprintf(
        countdown, sizeof(countdown), "%us",
        (unsigned)s_data.pairing.seconds_remaining);
    lv_label_set_text(s_pairing_code, s_data.pairing.passkey);
    lv_label_set_text(s_pairing_countdown, countdown);
    lv_obj_move_foreground(s_pairing_overlay);
    return true;
}

static lv_obj_t *create_image(lv_obj_t *parent)
{
#if defined(LV_IMAGE_HEADER_MAGIC) && defined(ESP_PLATFORM)
    lv_obj_t *image = lv_obj_create(parent);
#else
    lv_obj_t *image = lv_image_create(parent);
#endif
    if (image == NULL) {
        return NULL;
    }
    lv_obj_set_size(
        image, WALLPAPER_VIEW_IMAGE_PX,
        WALLPAPER_VIEW_IMAGE_PX);
#if defined(LV_IMAGE_HEADER_MAGIC) && defined(ESP_PLATFORM)
    lv_obj_remove_flag(
        image, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(image, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(image, 0, 0);
    lv_obj_set_style_pad_all(image, 0, 0);
#else
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_CENTER);
#endif
    lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    return image;
}

static bool create_empty_icon(lv_obj_t *parent)
{
    s_empty_icon = lv_obj_create(parent);
    if (s_empty_icon == NULL) {
        return false;
    }
    lv_obj_set_size(s_empty_icon, 84, 64);
    lv_obj_align(s_empty_icon, LV_ALIGN_CENTER, 0, -58);
    style_photo_tile(
        s_empty_icon, lv_color_hex(0x355DA8), LV_OPA_60);
    return true;
}

static bool create_view(lv_obj_t *parent)
{
    s_input_target = lv_obj_create(parent);
    if (s_input_target == NULL) {
        return false;
    }
    lv_obj_set_size(
        s_input_target, WALLPAPER_VIEW_IMAGE_PX,
        WALLPAPER_VIEW_IMAGE_PX);
    lv_obj_center(s_input_target);
    lv_obj_remove_flag(s_input_target, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_input_target, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_input_target, 0, 0);
    lv_obj_set_style_clip_corner(s_input_target, false, 0);
    lv_obj_set_style_bg_color(
        s_input_target, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(
        s_input_target, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_input_target, 0, 0);
    lv_obj_set_style_pad_all(s_input_target, 0, 0);
    s_current_image = create_image(s_input_target);
    s_neighbor_image = create_image(s_input_target);
    if (s_current_image == NULL || s_neighbor_image == NULL) {
        return false;
    }
    lv_obj_add_event_cb(
        s_current_image, preview_draw_post_cb, LV_EVENT_DRAW_POST, NULL);
    register_input_events();

    s_footer = text(
        parent, "", UI_FONT_16, 220, 354, 0xFFFFFF);
    s_status = text(
        parent, "", UI_FONT_16, 220, 28, 0xFFFFFF);
    s_detail = text(
        parent, "", UI_FONT_12, 260, 52, 0xB9C5DC);
    s_progress = lv_arc_create(parent);
    if (s_footer == NULL || s_status == NULL ||
        s_detail == NULL || s_progress == NULL) {
        return false;
    }
    lv_obj_set_size(s_progress, 32, 32);
    lv_obj_align(s_progress, LV_ALIGN_TOP_MID, 130, 84);
    lv_obj_remove_style(
        s_progress, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_obj_remove_flag(s_progress, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_range(s_progress, 0, 100);
    lv_obj_set_style_arc_width(s_progress, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(
        s_progress, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        s_progress, lv_color_hex(0x263454), LV_PART_MAIN);
    lv_obj_set_style_arc_color(
        s_progress, lv_color_hex(0x74A7FF),
        LV_PART_INDICATOR);

    s_delete_panel = lv_obj_create(parent);
    if (s_delete_panel == NULL) {
        return false;
    }
    lv_obj_set_size(s_delete_panel, 248, 66);
    lv_obj_align(s_delete_panel, LV_ALIGN_TOP_MID, 0, 67);
    lv_obj_remove_flag(s_delete_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(s_delete_panel, 30, 0);
    lv_obj_set_style_bg_color(
        s_delete_panel, lv_color_hex(0x121B2E), 0);
    lv_obj_set_style_bg_opa(s_delete_panel, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_delete_panel, 0, 0);
    lv_obj_set_style_pad_all(s_delete_panel, 0, 0);
    s_delete_button = lv_button_create(s_delete_panel);
    if (s_delete_button == NULL) {
        return false;
    }
    lv_obj_set_size(s_delete_button, 180, 50);
    lv_obj_center(s_delete_button);
    lv_obj_set_style_radius(s_delete_button, 25, 0);
    lv_obj_add_event_cb(
        s_delete_button, delete_cb, LV_EVENT_CLICKED, NULL);
    s_delete_label = text(
        s_delete_button, "Delete", UI_FONT_16,
        160, 14, 0xFFFFFF);
    if (s_delete_label == NULL ||
        !create_empty_icon(parent)) {
        return false;
    }
    s_empty_title = text(
        parent, "No wallpapers", UI_FONT_22,
        220, 190, 0xFFFFFF);
    s_empty_detail = text(
        parent, "Add from EEPaki", UI_FONT_16,
        260, 226, 0xB9C5DC);
    if (s_empty_title == NULL || s_empty_detail == NULL ||
        !create_hold_arc(parent)) {
        return false;
    }
#if defined(LV_IMAGE_HEADER_MAGIC) && defined(ESP_PLATFORM)
    WALLPAPER_INPUT_LOG("EEBADGE_WALLPAPER_COMPOSE create_view");
    if (bsp_display_set_rgb565_pre_submit_callback(
            compose_rgb565_before_submit, NULL) != ESP_OK) {
        return false;
    }
#endif
    return true;
}

static void update_view(void)
{
    if (!valid(s_input_target)) {
        return;
    }
    if (s_data.mode != WALLPAPER_VIEW_MODE_PREVIEW) {
        release_preview_frames();
    }
    set_image_source(
        s_current_image, &s_current_source, s_data.current_image);
    show(
        s_current_image,
        !s_data.cache_loading && s_data.current_image != NULL);
    set_image_source(
        s_neighbor_image, &s_neighbor_source, s_data.neighbor_image);
    show(
        s_neighbor_image,
        !s_data.cache_loading && s_data.neighbor_image != NULL);

    if (!s_pressed && !s_settling &&
        !s_release_pending &&
        s_reveal_intent !=
            WALLPAPER_REVEAL_INTENT_WAITING_OPEN &&
        s_reveal_intent !=
            WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY) {
        const int32_t resting_y =
            s_reveal_latched
                ? WALLPAPER_VIEW_DELETE_REVEAL_PX
                : 0;
        lv_obj_set_pos(s_current_image, 0, resting_y);
        s_current_y = resting_y;
        const int32_t origin =
            s_data.neighbor_image == NULL
                ? 0
                : (s_data.neighbor_direction > 0
                       ? WALLPAPER_VIEW_IMAGE_PX
                       : -WALLPAPER_VIEW_IMAGE_PX);
        lv_obj_set_pos(s_neighbor_image, origin, 0);
    } else if (
        s_pressed &&
        s_drag.axis == WALLPAPER_VIEW_DRAG_HORIZONTAL) {
        if (s_navigation_accepted &&
            s_data.neighbor_image != NULL) {
            position_horizontal(s_drag.offset);
        } else {
            position_horizontal(0);
        }
    }

    char footer[WALLPAPER_VIEW_DETAIL_BYTES];
    if (s_data.empty) {
        footer[0] = '\0';
    } else {
        (void)snprintf(
            footer, sizeof(footer), "%s  %u/%u",
            s_data.title,
            (unsigned)(s_data.focused_index + 1U),
            (unsigned)s_data.total_count);
    }
    lv_label_set_text(s_footer, footer);
    show(
        s_footer,
        s_data.mode == WALLPAPER_VIEW_MODE_GALLERY &&
        !s_data.empty &&
            s_data.delete_state ==
                APP_UI_WALLPAPER_DELETE_CLOSED);
    lv_label_set_text(s_status, s_data.status);
    lv_label_set_text(s_detail, s_data.detail);
    show(s_status, s_data.status_visible);
    show(s_detail, s_data.status_visible);
    lv_arc_set_value(s_progress, s_data.transfer_percent);
    show(
        s_progress,
        s_data.status_visible && s_data.transfer_visible);

    show(
        s_delete_panel,
        s_data.mode == WALLPAPER_VIEW_MODE_GALLERY &&
        s_data.delete_state !=
            APP_UI_WALLPAPER_DELETE_CLOSED);
    lv_obj_set_style_bg_color(
        s_delete_button,
        s_data.delete_state ==
                APP_UI_WALLPAPER_DELETE_ARMED
            ? lv_color_hex(0xD5485A)
            : lv_color_hex(0x7A3040),
        0);
    lv_label_set_text(
        s_delete_label,
        s_data.delete_state ==
                APP_UI_WALLPAPER_DELETE_ARMED
            ? "Confirm delete"
            : s_data.delete_state ==
                      APP_UI_WALLPAPER_DELETE_PENDING
                ? "Deleting..."
                : "Delete");
    if (s_data.delete_blocked ||
        s_data.delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED ||
        s_data.delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING) {
        lv_obj_add_state(s_delete_button, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_delete_button, LV_STATE_DISABLED);
    }
    show(s_empty_icon, s_data.empty);
    show(s_empty_title, s_data.empty);
    show(s_empty_detail, s_data.empty);
    resolve_release();
}

bool wallpaper_view_render_icon(lv_obj_t *parent)
{
    if (parent == NULL) {
        return false;
    }
    lv_obj_t *back_tile = lv_obj_create(parent);
    if (back_tile == NULL) {
        return false;
    }
    lv_obj_set_size(back_tile, 92, 72);
    lv_obj_align(back_tile, LV_ALIGN_CENTER, -10, -10);
    style_photo_tile(
        back_tile, lv_color_hex(0x8CB9FF), LV_OPA_60);
    lv_obj_t *front_tile = lv_obj_create(parent);
    if (front_tile == NULL) {
        lv_obj_delete(back_tile);
        return false;
    }
    lv_obj_set_size(front_tile, 92, 72);
    lv_obj_align(front_tile, LV_ALIGN_CENTER, 10, 10);
    style_photo_tile(
        front_tile, lv_color_hex(0x355DA8), LV_OPA_COVER);
    return true;
}

void wallpaper_view_apply_semantic_ack(
    const wallpaper_view_semantic_ack_t *ack)
{
    if (ack == NULL || s_parent == NULL ||
        !valid(s_input_target)) {
        return;
    }
    const bool entering_pending =
        ack->delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING &&
        s_data.delete_state !=
            APP_UI_WALLPAPER_DELETE_PENDING;
    const bool reveal_open =
        ack->delete_state ==
            APP_UI_WALLPAPER_DELETE_REVEALED ||
        ack->delete_state ==
            APP_UI_WALLPAPER_DELETE_ARMED;
    const bool authoritative_closed =
        ack->delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED &&
        state_sequence_after(
            ack->state_sequence,
            s_close_barrier_sequence);
    const bool reveal_rejected =
        s_reveal_intent ==
            WALLPAPER_REVEAL_INTENT_WAITING_OPEN &&
        ack->delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED &&
        ack->delete_blocked;
    bool settle_reveal = false;
    bool settle_closed = false;
    bool ensure_close = false;
    const bool settle_pending_vertical =
        entering_pending && !s_pressed && !s_settling &&
        s_drag.axis == WALLPAPER_VIEW_DRAG_VERTICAL;
    if (!entering_pending) {
        if (reveal_open) {
            if (s_reveal_intent ==
                WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY) {
                s_reveal_latched = false;
                ensure_close = true;
            } else if (
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_WAITING_OPEN &&
                s_active_reveal_generation != 0U) {
                delete_reveal_ack_timer();
                s_delete_reveal_requested = false;
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_OPEN;
                s_reveal_latched = true;
                settle_reveal = !s_pressed;
            } else if (
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_ADMITTED &&
                s_active_reveal_generation != 0U &&
                s_pressed) {
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_ACKED_BEFORE_RELEASE;
                s_reveal_latched = false;
            } else if (
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_IDLE) {
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_OPEN;
                s_reveal_latched = true;
                settle_reveal = !s_pressed;
            } else if (
                s_reveal_intent ==
                WALLPAPER_REVEAL_INTENT_OPEN) {
                s_reveal_latched = true;
            }
        } else if (reveal_rejected) {
            delete_reveal_ack_timer();
            s_delete_reveal_requested = false;
            s_active_reveal_generation = 0U;
            s_reveal_intent =
                WALLPAPER_REVEAL_INTENT_IDLE;
            s_reveal_latched = false;
            settle_closed = !s_pressed;
        } else if (
            ack->delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED) {
            if (s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY &&
                authoritative_closed) {
                delete_close_retry_timer();
                s_close_retry_attempts = 0U;
                s_close_command_admitted = false;
                s_active_reveal_generation = 0U;
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_IDLE;
                s_reveal_latched = false;
                settle_closed = !s_pressed;
            } else if (
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_OPEN ||
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_ACKED_BEFORE_RELEASE) {
                s_active_reveal_generation = 0U;
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_IDLE;
                s_reveal_latched = false;
                settle_closed = !s_pressed;
            }
        }
    }
    s_data.state_sequence = ack->state_sequence;
    s_data.delete_state = ack->delete_state;
    s_data.delete_blocked = ack->delete_blocked;
    if (!s_settling &&
        ack->delete_state !=
            APP_UI_WALLPAPER_DELETE_PENDING) {
        s_data.neighbor_image = ack->neighbor_image;
        s_data.neighbor_item_id = ack->neighbor_item_id;
        s_data.neighbor_direction = ack->neighbor_direction;
        s_data.transition_active = ack->transition_active;
        s_data.neighbor_failed = ack->neighbor_failed;
        if (s_navigation_accepted &&
            s_drag.axis ==
                WALLPAPER_VIEW_DRAG_HORIZONTAL) {
            wallpaper_view_neighbor_t neighbor = {
                .image = ack->neighbor_image,
                .item_id = ack->neighbor_item_id,
                .direction = ack->neighbor_direction,
            };
            if (ack->neighbor_image != NULL &&
                bind_horizontal_neighbor(&neighbor)) {
                position_horizontal(s_drag.offset);
            } else if (
                ack->neighbor_failed ||
                ack->transition_active) {
                reject_horizontal_neighbor(
                    ack->transition_active,
                    ack->neighbor_direction);
            }
        }
    }
    if (entering_pending) {
        delete_reveal_ack_timer();
        delete_close_retry_timer();
        s_delete_reveal_requested = false;
        s_reveal_intent = WALLPAPER_REVEAL_INTENT_IDLE;
        s_active_reveal_generation = 0U;
        s_close_retry_attempts = 0U;
        s_close_command_admitted = false;
    }
    if (ensure_close) {
        try_close_recovery_admission();
    }
    if (settle_pending_vertical) {
        begin_vertical_settle(0);
    } else if (settle_reveal) {
        begin_vertical_settle(
            WALLPAPER_VIEW_DELETE_REVEAL_PX);
    } else if (settle_closed) {
        begin_vertical_settle(0);
    }
    resolve_release();
}

bool wallpaper_view_render_carousel(
    lv_obj_t *parent, const wallpaper_view_render_data_t *data,
    const wallpaper_view_callbacks_t *callbacks)
{
    if (parent == NULL || data == NULL || callbacks == NULL) {
        return false;
    }
    if (s_parent == NULL) {
        s_parent = parent;
        s_callbacks = callbacks;
        if (!create_view(parent)) {
            return false;
        }
    } else if (
        s_parent != parent || !valid(s_input_target)) {
        return false;
    }
    const bool entering_pending =
        data->delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING &&
        s_data.delete_state !=
            APP_UI_WALLPAPER_DELETE_PENDING;
    const bool entering_pairing =
        data->pairing.visible && !s_data.pairing.visible;
    const bool entering_blocked =
        entering_pending || entering_pairing;
    const bool reveal_open =
        data->delete_state ==
            APP_UI_WALLPAPER_DELETE_REVEALED ||
        data->delete_state ==
            APP_UI_WALLPAPER_DELETE_ARMED;
    const bool authoritative_closed =
        data->delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED &&
        state_sequence_after(
            data->state_sequence,
            s_close_barrier_sequence);
    const bool reveal_rejected =
        s_reveal_intent ==
            WALLPAPER_REVEAL_INTENT_WAITING_OPEN &&
        data->delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED &&
        data->delete_blocked;
    bool settle_reveal = false;
    bool settle_closed = false;
    bool ensure_close = false;
    if (!entering_blocked) {
        if (reveal_open) {
            if (s_reveal_intent ==
                WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY) {
                s_reveal_latched = false;
                ensure_close = true;
            } else if (
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_WAITING_OPEN &&
                s_active_reveal_generation != 0U) {
                delete_reveal_ack_timer();
                s_delete_reveal_requested = false;
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_OPEN;
                s_reveal_latched = true;
                settle_reveal = !s_pressed;
            } else if (
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_ADMITTED &&
                s_active_reveal_generation != 0U &&
                s_pressed) {
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_ACKED_BEFORE_RELEASE;
                s_reveal_latched = false;
            } else if (
                s_reveal_intent ==
                WALLPAPER_REVEAL_INTENT_IDLE) {
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_OPEN;
                s_reveal_latched = true;
                settle_reveal = !s_pressed;
            } else if (
                s_reveal_intent ==
                WALLPAPER_REVEAL_INTENT_OPEN) {
                s_reveal_latched = true;
            }
        } else if (reveal_rejected) {
            delete_reveal_ack_timer();
            s_delete_reveal_requested = false;
            s_active_reveal_generation = 0U;
            s_reveal_intent =
                WALLPAPER_REVEAL_INTENT_IDLE;
            s_reveal_latched = false;
            settle_closed = !s_pressed;
        } else if (
            data->delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED) {
            if (s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_CLOSE_RECOVERY &&
                authoritative_closed) {
                delete_close_retry_timer();
                s_close_retry_attempts = 0U;
                s_close_command_admitted = false;
                s_active_reveal_generation = 0U;
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_IDLE;
                s_reveal_latched = false;
                settle_closed = !s_pressed;
            } else if (
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_OPEN ||
                s_reveal_intent ==
                    WALLPAPER_REVEAL_INTENT_ACKED_BEFORE_RELEASE) {
                s_active_reveal_generation = 0U;
                s_reveal_intent =
                    WALLPAPER_REVEAL_INTENT_IDLE;
                s_reveal_latched = false;
                settle_closed = !s_pressed;
            }
        }
    }
    s_callbacks = callbacks;
    s_data = *data;
    if (!update_pairing_modal()) {
        return false;
    }
    if (ensure_close) {
        try_close_recovery_admission();
    }
    if (settle_reveal) {
        begin_vertical_settle(
            WALLPAPER_VIEW_DELETE_REVEAL_PX);
    } else if (settle_closed) {
        begin_vertical_settle(0);
    }
    if (entering_blocked) {
        const bool cancel_transition =
            s_navigation_accepted;
        cancel_hold();
        delete_ack_timer();
        delete_reveal_ack_timer();
        delete_close_retry_timer();
        cancel_animations();
        s_pressed = false;
        s_navigation_requested = false;
        s_navigation_accepted = false;
        s_release_pending = false;
        s_release_wants_commit = false;
        s_delete_reveal_requested = false;
        s_reveal_intent = WALLPAPER_REVEAL_INTENT_IDLE;
        s_active_reveal_generation = 0U;
        s_close_barrier_sequence = s_data.state_sequence;
        s_close_retry_attempts = 0U;
        s_close_command_admitted = false;
        s_settling = false;
        s_vertical_settling = false;
        s_settle_commits = false;
        s_settle_select_current = false;
        memset(&s_drag, 0, sizeof(s_drag));
        if (valid(s_current_image)) {
            lv_obj_set_pos(s_current_image, 0, 0);
            s_current_y = 0;
            s_reveal_latched = false;
        }
        if (valid(s_neighbor_image)) {
            const int32_t origin =
                s_data.neighbor_image == NULL
                    ? 0
                    : (s_data.neighbor_direction > 0
                           ? WALLPAPER_VIEW_IMAGE_PX
                           : -WALLPAPER_VIEW_IMAGE_PX);
            lv_obj_set_pos(s_neighbor_image, origin, 0);
        }
        if (cancel_transition &&
            s_callbacks->transition_cancel != NULL &&
            s_data.current_item_id != 0U) {
            s_callbacks->transition_cancel(
                s_data.current_item_id,
                s_callbacks->context);
        }
        if (entering_pairing) {
            complete_interaction();
        }
    }
    update_view();
    return true;
}

void wallpaper_view_set_hold_progress(bool active, uint8_t percent)
{
    if (!valid(s_hold_arc)) {
        return;
    }
    if (percent > 100U) {
        percent = 100U;
    }
    lv_arc_set_value(s_hold_arc, percent);
    if (s_data.pairing.visible) {
        show(s_hold_arc, false);
        if (valid(s_pairing_overlay)) {
            lv_obj_move_foreground(s_pairing_overlay);
        }
        return;
    }
    show(s_hold_arc, active);
    if (active) {
        lv_obj_move_foreground(s_hold_arc);
    }
}

bool wallpaper_view_set_preview_frame(
    const lv_image_dsc_t *image, uint8_t slot, uint32_t sequence)
{
    if (s_data.mode != WALLPAPER_VIEW_MODE_PREVIEW ||
        !valid(s_current_image) || image == NULL || sequence == 0U) {
        return false;
    }
    if (s_preview_sequence != 0U) {
        if (s_preview_retired_count >=
            sizeof(s_preview_retired_slots) /
                sizeof(s_preview_retired_slots[0])) {
            return false;
        }
        s_preview_retired_slots[s_preview_retired_count] =
            s_preview_slot;
        s_preview_retired_sequences[s_preview_retired_count++] =
            s_preview_sequence;
    }
    s_preview_slot = slot;
    s_preview_sequence = sequence;
    s_data.current_image = image;
    set_image_source(s_current_image, &s_current_source, image);
    show(s_current_image, true);
    return true;
}

bool wallpaper_view_interaction_active(void)
{
    return s_interaction_active;
}

void wallpaper_view_stop(void)
{
#ifdef ESP_PLATFORM
    (void)bsp_display_set_rgb565_pre_submit_callback(NULL, NULL);
#endif
    release_preview_frames();
    unregister_input_events();
    delete_ack_timer();
    delete_reveal_ack_timer();
    delete_close_retry_timer();
    cancel_animations();
    reset_pairing_hold(false);
    destroy_pairing_modal();
    s_parent = NULL;
    s_input_target = NULL;
    s_current_image = NULL;
    s_neighbor_image = NULL;
    s_current_source = NULL;
    s_neighbor_source = NULL;
#ifdef ESP_PLATFORM
    s_blit_diagnostic_count = 0U;
#endif
    s_footer = NULL;
    s_status = NULL;
    s_detail = NULL;
    s_progress = NULL;
    s_delete_panel = NULL;
    s_delete_button = NULL;
    s_delete_label = NULL;
    s_empty_icon = NULL;
    s_empty_title = NULL;
    s_empty_detail = NULL;
    s_hold_arc = NULL;
    s_callbacks = NULL;
    memset(&s_data, 0, sizeof(s_data));
    memset(&s_drag, 0, sizeof(s_drag));
    s_pressed = false;
    s_interaction_active = false;
    s_hold_cancelled = false;
    s_navigation_requested = false;
    s_navigation_accepted = false;
    s_delete_reveal_requested = false;
    s_reveal_intent = WALLPAPER_REVEAL_INTENT_IDLE;
    s_reveal_generation = 0U;
    s_active_reveal_generation = 0U;
    s_close_barrier_sequence = 0U;
    s_close_retry_attempts = 0U;
    s_close_command_admitted = false;
    s_release_pending = false;
    s_release_wants_commit = false;
    s_settling = false;
    s_vertical_settling = false;
    s_settle_commits = false;
    s_settle_select_current = false;
    s_drag_base_y = 0;
    s_current_y = 0;
    s_vertical_settle_target = 0;
    s_reveal_latched = false;
    s_consume_trailing_click = false;
    s_preview_slot = 0U;
    s_preview_sequence = 0U;
    s_preview_retired_count = 0U;
    s_horizontal_position_updates = 0U;
    s_last_position_tick = 0U;
    s_max_position_gap_ms = 0U;
}
