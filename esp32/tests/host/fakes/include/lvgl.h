#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint32_t lv_color_t;
typedef uint8_t lv_opa_t;
typedef uint32_t lv_style_selector_t;

typedef struct {
    uint16_t line_height;
} lv_font_t;

#define LV_IMAGE_HEADER_MAGIC 0x19U
#define LV_COLOR_FORMAT_RGB565 0x12U

typedef struct {
    uint32_t magic : 8;
    uint32_t cf : 8;
    uint32_t flags : 16;
    uint32_t w : 16;
    uint32_t h : 16;
    uint32_t stride : 16;
    uint32_t reserved_2 : 16;
} lv_image_header_t;

typedef struct {
    lv_image_header_t header;
    size_t data_size;
    const uint8_t *data;
    uint32_t reserved;
} lv_image_dsc_t;

typedef enum {
    LV_EVENT_ALL = 0,
    LV_EVENT_PRESSED,
    LV_EVENT_PRESSING,
    LV_EVENT_RELEASED,
    LV_EVENT_CLICKED,
    LV_EVENT_GESTURE,
    LV_EVENT_PRESS_LOST,
    LV_EVENT_INDEV_RESET,
    LV_EVENT_CANCEL,
    LV_EVENT_DELETE,
    LV_EVENT_VALUE_CHANGED,
    LV_EVENT_SCROLL_BEGIN,
    LV_EVENT_DRAW_POST,
    LV_EVENT_SCREEN_UNLOADED,
} lv_event_code_t;

typedef enum {
    LV_RESULT_OK = 0,
    LV_RESULT_INVALID,
} lv_result_t;

typedef enum {
    LV_DIR_NONE = 0,
    LV_DIR_LEFT,
    LV_DIR_RIGHT,
    LV_DIR_TOP,
    LV_DIR_BOTTOM,
} lv_dir_t;

typedef struct lv_obj_t lv_obj_t;
typedef struct lv_event_t lv_event_t;
typedef struct lv_event_dsc_t lv_event_dsc_t;
typedef struct lv_indev_t lv_indev_t;
typedef struct lv_display_t lv_display_t;
typedef struct lv_anim_t lv_anim_t;
typedef void (*lv_event_cb_t)(lv_event_t *event);
typedef void (*lv_async_cb_t)(void *user_data);
typedef void (*lv_anim_exec_xcb_t)(void *variable, int32_t value);
typedef void (*lv_anim_completed_cb_t)(lv_anim_t *animation);
typedef void (*lv_anim_deleted_cb_t)(lv_anim_t *animation);

typedef struct {
    int32_t x;
    int32_t y;
} lv_point_t;

struct lv_event_dsc_t {
    lv_event_cb_t callback;
    lv_event_code_t filter;
    void *user_data;
};

#define FAKE_LVGL_MAX_EVENTS_PER_OBJECT 32U
#define FAKE_LVGL_TEXT_CAPACITY 128U

struct lv_obj_t {
    uint32_t id;
    uint32_t z_order;
    bool deleted;
    bool deleting;
    lv_obj_t *parent;
    void *user_data;
    uint32_t value;
    int32_t width;
    int32_t height;
    int32_t align;
    int32_t align_x;
    int32_t align_y;
    bool align_set;
    int32_t radius;
    uint32_t flags;
    lv_color_t bg_color;
    lv_color_t text_color;
    lv_opa_t bg_opa;
    int32_t shadow_width;
    bool shadow_width_set;
    char text[FAKE_LVGL_TEXT_CAPACITY];
    int32_t label_long_mode;
    int32_t arc_min;
    int32_t arc_max;
    int32_t arc_rotation;
    int32_t arc_bg_start;
    int32_t arc_bg_end;
    int32_t arc_width_main;
    int32_t arc_width_indicator;
    lv_color_t arc_color_main;
    lv_color_t arc_color_indicator;
    lv_opa_t arc_opa_main;
    lv_opa_t arc_opa_indicator;
    char roller_options[FAKE_LVGL_TEXT_CAPACITY];
    uint32_t roller_option_count;
    int32_t roller_mode;
    uint32_t roller_visible_rows;
    int32_t scroll_y;
    int32_t scroll_snap_y;
    uint32_t states;
    uint32_t anim_duration;
    const void *image_source;
    int32_t image_inner_align;
    lv_event_dsc_t events[FAKE_LVGL_MAX_EVENTS_PER_OBJECT];
    size_t event_count;
};

struct lv_event_t {
    lv_event_code_t code;
    lv_obj_t *target;
    lv_obj_t *current_target;
    void *user_data;
};

struct lv_indev_t {
    lv_dir_t gesture_dir;
    lv_point_t point;
};

struct lv_display_t {
    int32_t horizontal_resolution;
    int32_t vertical_resolution;
};

struct lv_anim_t {
    void *var;
    void *user_data;
    lv_anim_exec_xcb_t exec_cb;
    lv_anim_completed_cb_t completed_cb;
    lv_anim_deleted_cb_t deleted_cb;
    int32_t start_value;
    int32_t end_value;
    uint32_t duration;
};

typedef struct lv_timer_t lv_timer_t;
typedef void (*lv_timer_cb_t)(lv_timer_t *timer);

typedef enum {
    LV_SCR_LOAD_ANIM_NONE = 0,
    LV_SCR_LOAD_ANIM_MOVE_LEFT,
    LV_SCR_LOAD_ANIM_MOVE_RIGHT,
    LV_SCR_LOAD_ANIM_MOVE_TOP,
    LV_SCR_LOAD_ANIM_MOVE_BOTTOM,
} lv_screen_load_anim_t;

/* LVGL 9 also exports this compatibility name in lv_api_map_v8.h. */
typedef lv_screen_load_anim_t lv_scr_load_anim_t;

#define LV_OBJ_FLAG_SCROLLABLE (1U << 0)
#define LV_OBJ_FLAG_CLICKABLE (1U << 1)
#define LV_OBJ_FLAG_HIDDEN (1U << 2)
#define LV_OBJ_FLAG_OVERFLOW_VISIBLE (1U << 3)
#define LV_OBJ_FLAG_SCROLL_MOMENTUM (1U << 4)
#define LV_OBJ_FLAG_SCROLL_ELASTIC (1U << 5)
#define LV_OBJ_FLAG_EVENT_BUBBLE (1U << 6)
#define LV_OBJ_FLAG_GESTURE_BUBBLE (1U << 7)
#define LV_OBJ_FLAG_CHECKABLE (1U << 8)

#define LV_PART_MAIN (1U << 0)
#define LV_PART_INDICATOR (1U << 1)
#define LV_PART_KNOB (1U << 2)
#define LV_PART_SELECTED (1U << 3)
#define LV_STATE_ANY (1U << 8)
#define LV_STATE_PRESSED (1U << 9)
#define LV_STATE_DISABLED (1U << 10)
#define LV_STATE_CHECKED (1U << 11)

#define LV_ALIGN_CENTER 0
#define LV_ALIGN_TOP_MID 1
#define LV_ALIGN_BOTTOM_MID 2

#define LV_RADIUS_CIRCLE 32767

#define LV_OPA_TRANSP 0U
#define LV_OPA_30 77U
#define LV_OPA_60 153U
#define LV_OPA_80 204U
#define LV_OPA_COVER 255U

#define LV_LABEL_LONG_DOT 1
#define LV_LABEL_LONG_MODE_DOTS LV_LABEL_LONG_DOT
#define LV_TEXT_ALIGN_CENTER 0
#define LV_ROLLER_MODE_NORMAL 0
#define LV_ROLLER_MODE_INFINITE 1
#define LV_ANIM_OFF 0
#define LV_ANIM_ON 1
#define LV_SCROLL_SNAP_NONE 0
#define LV_SCROLL_SNAP_CENTER 1
#define LV_IMAGE_ALIGN_CENTER 9
#define LV_IMAGE_ALIGN_COVER 14
#define LV_GRAD_DIR_VER 1
#define LV_SLIDER_ORIENTATION_VERTICAL 1

#define LV_IMAGE_DECLARE(name) extern const lv_image_dsc_t name
#define LV_FONT_DECLARE(name) extern const lv_font_t name
#define lv_pct(value) (value)

lv_obj_t *lv_obj_create(lv_obj_t *parent);
lv_obj_t *lv_button_create(lv_obj_t *parent);
lv_obj_t *lv_label_create(lv_obj_t *parent);
lv_obj_t *lv_arc_create(lv_obj_t *parent);
lv_obj_t *lv_slider_create(lv_obj_t *parent);
lv_obj_t *lv_image_create(lv_obj_t *parent);
lv_obj_t *lv_roller_create(lv_obj_t *parent);
void lv_slider_set_range(lv_obj_t *object, int32_t minimum, int32_t maximum);
void lv_slider_set_orientation(lv_obj_t *object, int32_t orientation);
void lv_slider_set_value(lv_obj_t *object, int32_t value, int32_t animation);
int32_t lv_slider_get_value(const lv_obj_t *object);
void lv_obj_delete(lv_obj_t *object);
void lv_obj_invalidate(lv_obj_t *object);
void lv_obj_clean(lv_obj_t *object);
bool lv_obj_is_valid(const lv_obj_t *object);
void lv_obj_set_size(lv_obj_t *object, int32_t width, int32_t height);
void lv_obj_set_width(lv_obj_t *object, int32_t width);
void lv_obj_set_height(lv_obj_t *object, int32_t height);
void lv_obj_set_pos(lv_obj_t *object, int32_t x, int32_t y);
void lv_obj_set_x(lv_obj_t *object, int32_t x);
void lv_obj_set_y(lv_obj_t *object, int32_t y);
void lv_obj_set_align(lv_obj_t *object, int32_t align);
int32_t lv_obj_get_x(const lv_obj_t *object);
int32_t lv_obj_get_y(const lv_obj_t *object);
void lv_obj_scroll_to_y(lv_obj_t *object, int32_t y, int32_t animation);
int32_t lv_obj_get_scroll_y(const lv_obj_t *object);
lv_obj_t *lv_obj_get_parent(const lv_obj_t *object);
bool lv_obj_has_flag(const lv_obj_t *object, uint32_t flag);
void lv_obj_align(lv_obj_t *object, int32_t align, int32_t x, int32_t y);
void lv_obj_center(lv_obj_t *object);
void lv_obj_add_flag(lv_obj_t *object, uint32_t flags);
void lv_obj_remove_flag(lv_obj_t *object, uint32_t flags);
void lv_obj_remove_style(lv_obj_t *object, const void *style,
                         uint32_t selector);
void lv_obj_remove_style_all(lv_obj_t *object);
void lv_obj_set_style_radius(lv_obj_t *object, int32_t radius,
                             uint32_t selector);
void lv_obj_set_style_bg_color(lv_obj_t *object, lv_color_t color,
                               uint32_t selector);
void lv_obj_set_style_bg_opa(lv_obj_t *object, lv_opa_t opacity,
                             uint32_t selector);
void lv_obj_set_style_opa(lv_obj_t *object, lv_opa_t opacity,
                          uint32_t selector);
void lv_obj_set_style_bg_grad_color(
    lv_obj_t *object, lv_color_t color, uint32_t selector);
void lv_obj_set_style_bg_grad_dir(
    lv_obj_t *object, int32_t direction, uint32_t selector);
void lv_obj_set_style_border_color(lv_obj_t *object, lv_color_t color,
                                   uint32_t selector);
void lv_obj_set_style_border_width(lv_obj_t *object, int32_t width,
                                   uint32_t selector);
void lv_obj_set_style_border_opa(lv_obj_t *object, lv_opa_t opacity,
                                 uint32_t selector);
void lv_obj_set_style_pad_all(lv_obj_t *object, int32_t value,
                              uint32_t selector);
void lv_obj_set_style_clip_corner(lv_obj_t *object, bool enabled,
                                  uint32_t selector);
void lv_obj_set_style_text_font(lv_obj_t *object, const lv_font_t *font,
                                uint32_t selector);
void lv_obj_set_style_text_color(lv_obj_t *object, lv_color_t color,
                                 uint32_t selector);
void lv_obj_set_style_text_align(lv_obj_t *object, int32_t align,
                                 uint32_t selector);
void lv_obj_set_style_text_line_space(lv_obj_t *object, int32_t value,
                                      uint32_t selector);
void lv_obj_set_style_anim_duration(lv_obj_t *object, uint32_t duration,
                                    uint32_t selector);
void lv_obj_set_style_shadow_width(lv_obj_t *object, int32_t width,
                                   uint32_t selector);
void lv_obj_set_style_shadow_color(
    lv_obj_t *object, lv_color_t color, uint32_t selector);
void lv_obj_set_style_shadow_opa(
    lv_obj_t *object, lv_opa_t opacity, uint32_t selector);
void lv_obj_set_style_arc_width(lv_obj_t *object, int32_t width,
                                uint32_t selector);
void lv_obj_set_style_arc_color(lv_obj_t *object, lv_color_t color,
                                uint32_t selector);
void lv_obj_set_style_arc_opa(lv_obj_t *object, lv_opa_t opacity,
                              uint32_t selector);
void lv_obj_set_style_arc_rounded(lv_obj_t *object, bool rounded,
                                  uint32_t selector);
void lv_obj_move_foreground(lv_obj_t *object);
void lv_obj_set_scroll_snap_y(lv_obj_t *object, int32_t snap);
void lv_obj_add_state(lv_obj_t *object, uint32_t state);
void lv_obj_remove_state(lv_obj_t *object, uint32_t state);
void lv_obj_set_user_data(lv_obj_t *object, void *user_data);
void *lv_obj_get_user_data(const lv_obj_t *object);
lv_event_dsc_t *lv_obj_add_event_cb(lv_obj_t *object, lv_event_cb_t callback,
                                    lv_event_code_t filter, void *user_data);
uint32_t lv_obj_remove_event_cb_with_user_data(
    lv_obj_t *object, lv_event_cb_t callback, void *user_data);
lv_result_t lv_obj_send_event(lv_obj_t *object, lv_event_code_t code,
                              void *parameter);
lv_event_code_t lv_event_get_code(const lv_event_t *event);
lv_obj_t *lv_event_get_target(const lv_event_t *event);
lv_obj_t *lv_event_get_current_target(const lv_event_t *event);
void *lv_event_get_user_data(const lv_event_t *event);
void lv_label_set_text(lv_obj_t *object, const char *text);
void lv_label_set_long_mode(lv_obj_t *object, int32_t mode);
void lv_arc_set_range(lv_obj_t *object, int32_t minimum, int32_t maximum);
void lv_arc_set_rotation(lv_obj_t *object, int32_t rotation);
void lv_arc_set_bg_angles(lv_obj_t *object, int32_t start, int32_t end);
void lv_arc_set_value(lv_obj_t *object, int32_t value);
void lv_image_set_src(lv_obj_t *object, const void *source);
void lv_image_set_scale(lv_obj_t *object, uint32_t scale);
void lv_image_set_inner_align(lv_obj_t *object, int32_t align);
void lv_roller_set_options(lv_obj_t *object, const char *options,
                           int32_t mode);
void lv_roller_set_visible_row_count(lv_obj_t *object, uint32_t count);
void lv_roller_set_selected(lv_obj_t *object, uint32_t selected,
                            int32_t animation);
uint32_t lv_roller_get_selected(const lv_obj_t *object);
lv_color_t lv_color_hex(uint32_t value);
lv_color_t lv_color_white(void);
lv_color_t lv_color_black(void);
lv_result_t lv_async_call(lv_async_cb_t callback, void *user_data);
lv_result_t lv_async_call_cancel(
    lv_async_cb_t callback, void *user_data);
lv_indev_t *lv_indev_active(void);
lv_dir_t lv_indev_get_gesture_dir(const lv_indev_t *indev);
void lv_indev_get_point(const lv_indev_t *indev, lv_point_t *point);
void lv_indev_wait_release(lv_indev_t *indev);
int32_t lv_display_get_horizontal_resolution(const lv_display_t *display);
int32_t lv_display_get_vertical_resolution(const lv_display_t *display);
uint32_t lv_tick_get(void);
void lv_anim_init(lv_anim_t *animation);
void lv_anim_set_var(lv_anim_t *animation, void *variable);
void lv_anim_set_exec_cb(
    lv_anim_t *animation, lv_anim_exec_xcb_t callback);
void lv_anim_set_values(
    lv_anim_t *animation, int32_t start, int32_t end);
void lv_anim_set_duration(lv_anim_t *animation, uint32_t duration);
void lv_anim_set_path_cb(
    lv_anim_t *animation, int32_t (*callback)(const lv_anim_t *));
void lv_anim_set_ready_cb(
    lv_anim_t *animation, lv_anim_completed_cb_t callback);
void lv_anim_set_deleted_cb(
    lv_anim_t *animation, lv_anim_deleted_cb_t callback);
void lv_anim_set_user_data(lv_anim_t *animation, void *user_data);
void *lv_anim_get_user_data(const lv_anim_t *animation);
#define lv_anim_set_completed_cb lv_anim_set_ready_cb
lv_anim_t *lv_anim_start(const lv_anim_t *animation);
bool lv_anim_delete(void *variable, lv_anim_exec_xcb_t callback);
int32_t lv_anim_path_ease_out(const lv_anim_t *animation);
void *lv_malloc(size_t size);
void lv_free(void *pointer);
lv_obj_t *lv_screen_active(void);
lv_obj_t *lv_display_get_screen_loading(lv_display_t *display);
lv_obj_t *lv_display_get_screen_prev(lv_display_t *display);
void lv_anim_refr_now(void);
lv_obj_t *lv_layer_top(void);
void lv_screen_load(lv_obj_t *screen);
void lv_screen_load_anim(lv_obj_t *screen, lv_screen_load_anim_t animation,
                         uint32_t time, uint32_t delay, bool auto_delete);
lv_timer_t *lv_timer_create(lv_timer_cb_t callback, uint32_t period,
                            void *user_data);
void lv_timer_set_repeat_count(lv_timer_t *timer, int32_t repeat_count);
void *lv_timer_get_user_data(lv_timer_t *timer);
void lv_timer_del(lv_timer_t *timer);

void fake_lvgl_reset(void);
void fake_lvgl_capture_next_deleted_timer(void);
void fake_lvgl_replay_last_deleted_timer_on_only_live_timer(void);
void fake_lvgl_fail_create_after(uint32_t successful_creates);
void fake_lvgl_fail_next_timer_create(void);
void fake_lvgl_fire_timers_before_screen_transition(void);
void fake_lvgl_complete_screen_transition(void);
void fake_lvgl_fire_timers(void);
uint32_t fake_lvgl_live_object_count(void);
uint32_t fake_lvgl_object_create_count(void);
uint32_t fake_lvgl_object_delete_count(void);
uint32_t fake_lvgl_invalidate_count(void);
uint32_t fake_lvgl_live_timer_count(void);
uint32_t fake_lvgl_live_timer_period_ms(void);
uint32_t fake_lvgl_timer_create_count(void);
uint32_t fake_lvgl_timer_delete_count(void);
uint32_t fake_lvgl_timer_double_delete_count(void);
uint32_t fake_lvgl_timer_handler_calls(void);
uint32_t fake_lvgl_pending_async_count(void);
void fake_lvgl_drain_async(void);
uint32_t fake_lvgl_cancel_async(
    lv_async_cb_t callback, void *user_data);
uint32_t fake_lvgl_registered_callback_count(void);
uint32_t fake_lvgl_clean_call_count(void);
uint32_t fake_lvgl_label_set_text_count(void);
uint32_t fake_lvgl_wait_release_count(void);
lv_obj_t *fake_lvgl_child_at(lv_obj_t *parent, size_t index);
size_t fake_lvgl_child_count(const lv_obj_t *parent);
bool fake_lvgl_is_top_child(const lv_obj_t *object);
bool fake_lvgl_is_effectively_visible(const lv_obj_t *object);
lv_obj_t *fake_lvgl_find_descendant_by_text(
    const lv_obj_t *parent, const char *text);
size_t fake_lvgl_event_count(const lv_obj_t *object,
                             lv_event_code_t filter);
int32_t fake_lvgl_width(const lv_obj_t *object);
int32_t fake_lvgl_height(const lv_obj_t *object);
int32_t fake_lvgl_align(const lv_obj_t *object);
bool fake_lvgl_align_was_set(const lv_obj_t *object);
int32_t fake_lvgl_align_x(const lv_obj_t *object);
int32_t fake_lvgl_align_y(const lv_obj_t *object);
int32_t fake_lvgl_radius(const lv_obj_t *object);
int32_t fake_lvgl_shadow_width(const lv_obj_t *object);
bool fake_lvgl_shadow_width_was_set(const lv_obj_t *object);
uint32_t fake_lvgl_flags(const lv_obj_t *object);
lv_color_t fake_lvgl_bg_color(const lv_obj_t *object);
lv_color_t fake_lvgl_text_color(const lv_obj_t *object);
lv_opa_t fake_lvgl_bg_opa(const lv_obj_t *object);
const char *fake_lvgl_label_text(const lv_obj_t *object);
int32_t fake_lvgl_label_long_mode(const lv_obj_t *object);
int32_t fake_lvgl_arc_min(const lv_obj_t *object);
int32_t fake_lvgl_arc_max(const lv_obj_t *object);
int32_t fake_lvgl_arc_rotation(const lv_obj_t *object);
int32_t fake_lvgl_arc_bg_start(const lv_obj_t *object);
int32_t fake_lvgl_arc_bg_end(const lv_obj_t *object);
int32_t fake_lvgl_arc_value(const lv_obj_t *object);
int32_t fake_lvgl_arc_width(const lv_obj_t *object, uint32_t part);
lv_color_t fake_lvgl_arc_color(const lv_obj_t *object, uint32_t part);
const char *fake_lvgl_roller_options(const lv_obj_t *object);
int32_t fake_lvgl_roller_mode(const lv_obj_t *object);
uint32_t fake_lvgl_roller_visible_rows(const lv_obj_t *object);
uint32_t fake_lvgl_roller_selected(const lv_obj_t *object);
uint32_t fake_lvgl_roller_option_count(const lv_obj_t *object);
lv_result_t fake_lvgl_roller_release(
    lv_obj_t *object, uint32_t selected);
lv_result_t fake_lvgl_roller_press_lost(
    lv_obj_t *object, uint32_t selected);
int32_t fake_lvgl_scroll_snap_y(const lv_obj_t *object);
uint32_t fake_lvgl_scroll_to_y_count(void);
bool fake_lvgl_has_state(const lv_obj_t *object, uint32_t state);
void fake_lvgl_set_gesture_dir(lv_dir_t direction);
void fake_lvgl_set_point(int32_t x, int32_t y);
void fake_lvgl_set_tick(uint32_t tick);
void fake_lvgl_set_display_resolution(int32_t width, int32_t height);
lv_screen_load_anim_t fake_lvgl_last_screen_load_anim(void);
size_t fake_lvgl_active_animation_count(void);
bool fake_lvgl_all_animations_have_duration(uint32_t duration);
size_t fake_lvgl_capture_active_animation_callbacks(void);
size_t fake_lvgl_capture_active_animation_callbacks_with_user_data(
    size_t user_data_size);
void fake_lvgl_capture_deleted_animation_callbacks_with_user_data(
    size_t user_data_size);
size_t fake_lvgl_captured_animation_callback_count(void);
void fake_lvgl_fire_captured_animation_callbacks(void);
void fake_lvgl_finish_animations(void);
void fake_lvgl_fail_animation_start_after(uint32_t successful_starts);
void fake_lvgl_complete_draw(lv_obj_t *object);
const void *fake_lvgl_image_source(const lv_obj_t *object);
int32_t fake_lvgl_image_inner_align(const lv_obj_t *object);
