#include "lvgl.h"

#include <assert.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

struct lv_timer_t {
    lv_timer_cb_t callback;
    uint32_t period_ms;
    void *user_data;
    bool deleted;
};

#define FAKE_LVGL_MAX_OBJECTS 256U
#define FAKE_LVGL_MAX_TIMERS 16U
#define FAKE_LVGL_MAX_ASYNC_CALLS 32U
#define FAKE_LVGL_MAX_ANIMATIONS 16U
#define FAKE_LVGL_CAPTURE_USER_DATA_BYTES 64U

typedef struct {
    lv_async_cb_t callback;
    void *user_data;
} fake_async_call_t;

static lv_obj_t *s_objects[FAKE_LVGL_MAX_OBJECTS];
static lv_timer_t *s_timers[FAKE_LVGL_MAX_TIMERS];
static fake_async_call_t s_async_calls[FAKE_LVGL_MAX_ASYNC_CALLS];
static lv_anim_t s_animations[FAKE_LVGL_MAX_ANIMATIONS];
static bool s_animation_active[FAKE_LVGL_MAX_ANIMATIONS];
static lv_anim_t s_captured_animations[FAKE_LVGL_MAX_ANIMATIONS];
static unsigned char s_captured_animation_user_data
    [FAKE_LVGL_MAX_ANIMATIONS][FAKE_LVGL_CAPTURE_USER_DATA_BYTES];
static size_t s_captured_animation_user_data_sizes
    [FAKE_LVGL_MAX_ANIMATIONS];
static size_t s_captured_animation_count;
static size_t s_deleted_animation_capture_user_data_size;
static uint32_t s_successful_animation_starts_before_failure;
static bool s_animation_start_failure_armed;
static uint32_t s_async_call_count;
static uint32_t s_next_object_id;
static uint32_t s_next_z_order;
static uint32_t s_object_create_count;
static uint32_t s_object_delete_count;
static uint32_t s_invalidate_count;
static lv_obj_t *s_active_screen;
static lv_obj_t *s_loading_screen;
static lv_obj_t *s_previous_screen;
static bool s_delete_previous;
static lv_obj_t *s_layer_top;
static uint32_t s_timer_handler_calls;
static uint32_t s_timer_create_count;
static uint32_t s_timer_delete_count;
static uint32_t s_timer_double_delete_count;
static bool s_fail_next_timer_create;
static bool s_capture_next_deleted_timer;
static lv_timer_cb_t s_last_deleted_timer_cb;
static void *s_last_deleted_timer_user_data;
static uint32_t s_clean_call_count;
static uint32_t s_label_set_text_count;
static lv_indev_t s_indev;
static lv_display_t s_display;
static uint32_t s_successful_creates_before_failure;
static bool s_create_failure_armed;
static lv_screen_load_anim_t s_last_screen_load_anim;
static uint32_t s_wait_release_count;
static uint32_t s_scroll_to_y_count;
static uint32_t s_tick;

static void delete_object(lv_obj_t *object);

void fake_lvgl_reset(void)
{
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        if (s_objects[index] != NULL && !s_objects[index]->deleted) {
            delete_object(s_objects[index]);
        }
    }
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        free(s_objects[index]);
        s_objects[index] = NULL;
    }
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        free(s_timers[index]);
        s_timers[index] = NULL;
    }
    s_next_object_id = 0U;
    s_next_z_order = 0U;
    s_object_create_count = 0U;
    s_object_delete_count = 0U;
    s_invalidate_count = 0U;
    s_active_screen = NULL;
    s_loading_screen = NULL;
    s_previous_screen = NULL;
    s_delete_previous = false;
    s_layer_top = NULL;
    s_timer_handler_calls = 0U;
    s_timer_create_count = 0U;
    s_timer_delete_count = 0U;
    s_timer_double_delete_count = 0U;
    s_fail_next_timer_create = false;
    s_capture_next_deleted_timer = false;
    s_last_deleted_timer_cb = NULL;
    s_last_deleted_timer_user_data = NULL;
    s_clean_call_count = 0U;
    s_label_set_text_count = 0U;
    memset(s_async_calls, 0, sizeof(s_async_calls));
    s_async_call_count = 0U;
    s_successful_creates_before_failure = 0U;
    s_create_failure_armed = false;
    s_last_screen_load_anim = LV_SCR_LOAD_ANIM_NONE;
    s_wait_release_count = 0U;
    s_scroll_to_y_count = 0U;
    s_tick = 0U;
    memset(&s_indev, 0, sizeof(s_indev));
    s_display = (lv_display_t){
        .horizontal_resolution = 466,
        .vertical_resolution = 466,
    };
    memset(s_animations, 0, sizeof(s_animations));
    memset(s_animation_active, 0, sizeof(s_animation_active));
    memset(s_captured_animations, 0, sizeof(s_captured_animations));
    memset(s_captured_animation_user_data, 0,
           sizeof(s_captured_animation_user_data));
    memset(s_captured_animation_user_data_sizes, 0,
           sizeof(s_captured_animation_user_data_sizes));
    s_captured_animation_count = 0U;
    s_deleted_animation_capture_user_data_size = 0U;
    s_successful_animation_starts_before_failure = 0U;
    s_animation_start_failure_armed = false;
}

lv_obj_t *lv_obj_create(lv_obj_t *parent)
{
    if (s_create_failure_armed) {
        if (s_successful_creates_before_failure == 0U) {
            s_create_failure_armed = false;
            return NULL;
        }
        --s_successful_creates_before_failure;
    }
    (void)parent;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        if (s_objects[index] == NULL) {
            s_objects[index] = calloc(1U, sizeof(*s_objects[index]));
            if (s_objects[index] != NULL) {
                s_objects[index]->id = ++s_next_object_id;
                s_objects[index]->z_order = ++s_next_z_order;
                s_objects[index]->parent = parent;
                ++s_object_create_count;
            }
            return s_objects[index];
        }
    }
    return NULL;
}

void fake_lvgl_fail_create_after(uint32_t successful_creates)
{
    s_successful_creates_before_failure = successful_creates;
    s_create_failure_armed = true;
}

lv_obj_t *lv_button_create(lv_obj_t *parent)
{
    lv_obj_t *button = lv_obj_create(parent);
    if (button != NULL) {
        button->flags |= LV_OBJ_FLAG_CLICKABLE;
    }
    return button;
}

lv_obj_t *lv_label_create(lv_obj_t *parent)
{
    return lv_obj_create(parent);
}

lv_obj_t *lv_arc_create(lv_obj_t *parent)
{
    return lv_obj_create(parent);
}

lv_obj_t *lv_slider_create(lv_obj_t *parent)
{
    lv_obj_t *slider = lv_obj_create(parent);
    if (slider != NULL) {
        slider->flags |= LV_OBJ_FLAG_CLICKABLE;
    }
    return slider;
}

void lv_slider_set_range(lv_obj_t *object, int32_t minimum, int32_t maximum)
{
    (void)object;
    (void)minimum;
    (void)maximum;
}

void lv_slider_set_orientation(lv_obj_t *object, int32_t orientation)
{
    (void)object;
    (void)orientation;
}

void lv_slider_set_value(lv_obj_t *object, int32_t value, int32_t animation)
{
    (void)animation;
    if (object != NULL) {
        object->value = (uint32_t)value;
    }
}

int32_t lv_slider_get_value(const lv_obj_t *object)
{
    return object != NULL ? (int32_t)object->value : 0;
}

lv_obj_t *lv_image_create(lv_obj_t *parent)
{
    return lv_obj_create(parent);
}

lv_obj_t *lv_roller_create(lv_obj_t *parent)
{
    return lv_obj_create(parent);
}

static void delete_object(lv_obj_t *object)
{
    if (object == NULL || object->deleted || object->deleting) {
        return;
    }
    object->deleting = true;
    (void)lv_anim_delete(object, NULL);
    (void)lv_obj_send_event(object, LV_EVENT_DELETE, NULL);
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        if (s_objects[index] != NULL &&
            s_objects[index]->parent == object &&
            !s_objects[index]->deleted) {
            delete_object(s_objects[index]);
        }
    }
    object->deleted = true;
    object->deleting = false;
    ++s_object_delete_count;
}

void lv_obj_delete(lv_obj_t *object)
{
    delete_object(object);
}

void lv_obj_clean(lv_obj_t *object)
{
    if (object == NULL || object->deleted) {
        return;
    }
    ++s_clean_call_count;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        if (s_objects[index] != NULL &&
            s_objects[index]->parent == object &&
            !s_objects[index]->deleted) {
            delete_object(s_objects[index]);
        }
    }
}

bool lv_obj_is_valid(const lv_obj_t *object)
{
    return object != NULL && !object->deleted;
}

void lv_obj_set_size(lv_obj_t *object, int32_t width, int32_t height)
{
    if (lv_obj_is_valid(object)) {
        object->width = width;
        object->height = height;
    }
}

void lv_obj_set_pos(lv_obj_t *object, int32_t x, int32_t y)
{
    if (lv_obj_is_valid(object)) {
        object->align_x = x;
        object->align_y = y;
    }
}

void lv_obj_set_x(lv_obj_t *object, int32_t x)
{
    if (lv_obj_is_valid(object)) {
        object->align_x = x;
    }
}

void lv_obj_set_y(lv_obj_t *object, int32_t y)
{
    if (lv_obj_is_valid(object)) {
        object->align_y = y;
    }
}

void lv_obj_invalidate(lv_obj_t *object)
{
    assert(object != NULL);
    assert(!object->deleted);
    ++s_invalidate_count;
}

void lv_obj_set_align(lv_obj_t *object, int32_t align)
{
    if (lv_obj_is_valid(object)) {
        object->align = align;
        object->align_set = true;
    }
}

int32_t lv_obj_get_x(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->align_x : 0;
}

int32_t lv_obj_get_y(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->align_y : 0;
}

void lv_obj_scroll_to_y(lv_obj_t *object, int32_t y, int32_t animation)
{
    (void)animation;
    if (lv_obj_is_valid(object)) {
        int32_t maximum = 0;
        for (size_t index = 0U;
             index < FAKE_LVGL_MAX_OBJECTS; ++index) {
            const lv_obj_t *child = s_objects[index];
            if (!lv_obj_is_valid(child) || child->parent != object) {
                continue;
            }
            const int32_t child_extent =
                child->align_y + child->height - object->height;
            if (child_extent > maximum) {
                maximum = child_extent;
            }
        }
        if (y < 0) {
            y = 0;
        } else if (y > maximum) {
            y = maximum;
        }
        object->scroll_y = y;
        ++s_scroll_to_y_count;
    }
}

int32_t lv_obj_get_scroll_y(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->scroll_y : 0;
}

lv_obj_t *lv_obj_get_parent(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->parent : NULL;
}

bool lv_obj_has_flag(const lv_obj_t *object, uint32_t flag)
{
    return lv_obj_is_valid(object) &&
           (object->flags & flag) == flag;
}

void lv_obj_set_style_radius(lv_obj_t *object, int32_t radius,
                             uint32_t selector)
{
    if (lv_obj_is_valid(object) &&
        (selector & (LV_STATE_ANY | LV_STATE_PRESSED)) == 0U) {
        object->radius = radius;
    }
}

void lv_obj_set_style_bg_color(lv_obj_t *object, lv_color_t color,
                               uint32_t selector)
{
    if (lv_obj_is_valid(object) &&
        (selector & (LV_STATE_ANY | LV_STATE_PRESSED)) == 0U) {
        object->bg_color = color;
    }
}

#define FAKE_NOOP_OBJECT_3(function_name, type2, type3) \
    void function_name(lv_obj_t *object, type2 value2, type3 value3) \
    { \
        (void)object; \
        (void)value2; \
        (void)value3; \
    }

FAKE_NOOP_OBJECT_3(lv_obj_set_style_border_color, lv_color_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_bg_grad_color, lv_color_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_bg_grad_dir, int32_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_border_width, int32_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_border_opa, lv_opa_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_opa, lv_opa_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_pad_all, int32_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_clip_corner, bool, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_text_font, const lv_font_t *, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_text_align, int32_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_text_line_space, int32_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_arc_rounded, bool, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_shadow_color, lv_color_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_shadow_opa, lv_opa_t, uint32_t)

void lv_obj_set_style_anim_duration(lv_obj_t *object, uint32_t duration,
                                    uint32_t selector)
{
    (void)selector;
    if (lv_obj_is_valid(object)) {
        object->anim_duration = duration;
    }
}

void lv_obj_set_style_shadow_width(lv_obj_t *object, int32_t width,
                                   uint32_t selector)
{
    if (lv_obj_is_valid(object) &&
        (selector & (LV_STATE_ANY | LV_STATE_PRESSED)) == 0U) {
        object->shadow_width = width;
        object->shadow_width_set = true;
    }
}

void lv_obj_set_width(lv_obj_t *object, int32_t width)
{
    if (lv_obj_is_valid(object)) {
        object->width = width;
    }
}

void lv_obj_set_height(lv_obj_t *object, int32_t height)
{
    if (lv_obj_is_valid(object)) {
        object->height = height;
    }
}

void lv_obj_align(lv_obj_t *object, int32_t align, int32_t x, int32_t y)
{
    if (lv_obj_is_valid(object)) {
        object->align = align;
        object->align_x = x;
        object->align_y = y;
        object->align_set = true;
    }
}

void lv_obj_center(lv_obj_t *object)
{
    lv_obj_align(object, LV_ALIGN_CENTER, 0, 0);
}

void lv_obj_add_flag(lv_obj_t *object, uint32_t flags)
{
    if (lv_obj_is_valid(object)) {
        object->flags |= flags;
    }
}

void lv_obj_remove_flag(lv_obj_t *object, uint32_t flags)
{
    if (lv_obj_is_valid(object)) {
        object->flags &= ~flags;
    }
}

void lv_obj_remove_style_all(lv_obj_t *object)
{
    (void)object;
}

void lv_obj_remove_style(lv_obj_t *object, const void *style,
                         uint32_t selector)
{
    (void)object;
    (void)style;
    (void)selector;
}

void lv_obj_move_foreground(lv_obj_t *object)
{
    if (lv_obj_is_valid(object)) {
        object->z_order = ++s_next_z_order;
    }
}

void lv_obj_set_scroll_snap_y(lv_obj_t *object, int32_t snap)
{
    if (lv_obj_is_valid(object)) {
        object->scroll_snap_y = snap;
    }
}

void lv_obj_add_state(lv_obj_t *object, uint32_t state)
{
    if (lv_obj_is_valid(object)) {
        object->states |= state;
    }
}

void lv_obj_remove_state(lv_obj_t *object, uint32_t state)
{
    if (lv_obj_is_valid(object)) {
        object->states &= ~state;
    }
}

void lv_obj_set_style_bg_opa(lv_obj_t *object, lv_opa_t opacity,
                             uint32_t selector)
{
    if (lv_obj_is_valid(object) &&
        (selector & (LV_STATE_ANY | LV_STATE_PRESSED)) == 0U) {
        object->bg_opa = opacity;
    }
}

void lv_obj_set_style_text_color(lv_obj_t *object, lv_color_t color,
                                 uint32_t selector)
{
    if (lv_obj_is_valid(object) &&
        (selector & (LV_STATE_ANY | LV_STATE_PRESSED)) == 0U) {
        object->text_color = color;
    }
}

void lv_obj_set_style_arc_width(lv_obj_t *object, int32_t width,
                                uint32_t selector)
{
    if (!lv_obj_is_valid(object)) {
        return;
    }
    if ((selector & LV_PART_MAIN) != 0U) {
        object->arc_width_main = width;
    }
    if ((selector & LV_PART_INDICATOR) != 0U) {
        object->arc_width_indicator = width;
    }
}

void lv_obj_set_style_arc_color(lv_obj_t *object, lv_color_t color,
                                uint32_t selector)
{
    if (!lv_obj_is_valid(object)) {
        return;
    }
    if ((selector & LV_PART_MAIN) != 0U) {
        object->arc_color_main = color;
    }
    if ((selector & LV_PART_INDICATOR) != 0U) {
        object->arc_color_indicator = color;
    }
}

void lv_obj_set_style_arc_opa(lv_obj_t *object, lv_opa_t opacity,
                              uint32_t selector)
{
    if (!lv_obj_is_valid(object)) {
        return;
    }
    if ((selector & LV_PART_MAIN) != 0U) {
        object->arc_opa_main = opacity;
    }
    if ((selector & LV_PART_INDICATOR) != 0U) {
        object->arc_opa_indicator = opacity;
    }
}

void lv_obj_set_user_data(lv_obj_t *object, void *user_data)
{
    if (object != NULL) {
        object->user_data = user_data;
    }
}

void *lv_obj_get_user_data(const lv_obj_t *object)
{
    return object != NULL ? object->user_data : NULL;
}

lv_event_dsc_t *lv_obj_add_event_cb(lv_obj_t *object, lv_event_cb_t callback,
                                    lv_event_code_t filter, void *user_data)
{
    if (!lv_obj_is_valid(object) || callback == NULL ||
        object->event_count >= FAKE_LVGL_MAX_EVENTS_PER_OBJECT) {
        return NULL;
    }
    lv_event_dsc_t *descriptor = &object->events[object->event_count++];
    descriptor->callback = callback;
    descriptor->filter = filter;
    descriptor->user_data = user_data;
    return descriptor;
}

uint32_t lv_obj_remove_event_cb_with_user_data(
    lv_obj_t *object, lv_event_cb_t callback, void *user_data)
{
    if (!lv_obj_is_valid(object) || callback == NULL) {
        return 0U;
    }
    uint32_t removed = 0U;
    size_t output = 0U;
    for (size_t index = 0U; index < object->event_count; ++index) {
        const lv_event_dsc_t descriptor = object->events[index];
        if (descriptor.callback == callback &&
            descriptor.user_data == user_data) {
            ++removed;
            continue;
        }
        object->events[output++] = descriptor;
    }
    object->event_count = output;
    return removed;
}

static lv_result_t send_event_to_current(
    lv_obj_t *original, lv_obj_t *current, lv_event_code_t code,
    void *parameter)
{
    (void)parameter;
    if (!lv_obj_is_valid(original) || !lv_obj_is_valid(current)) {
        return LV_RESULT_INVALID;
    }
    const size_t event_count = current->event_count;
    for (size_t index = 0U; index < event_count; ++index) {
        const lv_event_dsc_t descriptor = current->events[index];
        if (descriptor.callback == NULL ||
            (descriptor.filter != LV_EVENT_ALL &&
             descriptor.filter != code)) {
            continue;
        }
        lv_event_t event = {
            .code = code,
            .target = original,
            .current_target = current,
            .user_data = descriptor.user_data,
        };
        descriptor.callback(&event);
    }

    const bool can_bubble = code != LV_EVENT_DELETE &&
                            code != LV_EVENT_DRAW_POST &&
                            lv_obj_is_valid(current) &&
                            (current->flags & LV_OBJ_FLAG_EVENT_BUBBLE) != 0U;
    lv_obj_t *parent = can_bubble ? current->parent : NULL;
    if (lv_obj_is_valid(parent)) {
        return send_event_to_current(
            original, parent, code, parameter);
    }
    return LV_RESULT_OK;
}

lv_result_t lv_obj_send_event(lv_obj_t *object, lv_event_code_t code,
                              void *parameter)
{
    return send_event_to_current(object, object, code, parameter);
}

lv_event_code_t lv_event_get_code(const lv_event_t *event)
{
    return event != NULL ? event->code : LV_EVENT_ALL;
}

lv_obj_t *lv_event_get_target(const lv_event_t *event)
{
    return event != NULL ? event->target : NULL;
}

lv_obj_t *lv_event_get_current_target(const lv_event_t *event)
{
    return event != NULL ? event->current_target : NULL;
}

void *lv_event_get_user_data(const lv_event_t *event)
{
    return event != NULL ? event->user_data : NULL;
}

void lv_label_set_text(lv_obj_t *object, const char *text)
{
    if (!lv_obj_is_valid(object)) {
        return;
    }
    ++s_label_set_text_count;
    const char *source = text != NULL ? text : "";
    (void)strncpy(object->text, source, sizeof(object->text) - 1U);
    object->text[sizeof(object->text) - 1U] = '\0';
}

void lv_label_set_long_mode(lv_obj_t *object, int32_t mode)
{
    if (lv_obj_is_valid(object)) {
        object->label_long_mode = mode;
    }
}

void lv_arc_set_range(lv_obj_t *object, int32_t minimum, int32_t maximum)
{
    if (lv_obj_is_valid(object)) {
        object->arc_min = minimum;
        object->arc_max = maximum;
    }
}

void lv_arc_set_rotation(lv_obj_t *object, int32_t rotation)
{
    if (lv_obj_is_valid(object)) {
        object->arc_rotation = rotation;
    }
}

void lv_arc_set_bg_angles(lv_obj_t *object, int32_t start, int32_t end)
{
    if (lv_obj_is_valid(object)) {
        object->arc_bg_start = start;
        object->arc_bg_end = end;
    }
}

void lv_arc_set_value(lv_obj_t *object, int32_t value)
{
    if (object != NULL) {
        object->value = (uint32_t)value;
    }
}

void lv_image_set_src(lv_obj_t *object, const void *source)
{
    if (lv_obj_is_valid(object)) {
        object->image_source = source;
    }
}

void lv_image_set_scale(lv_obj_t *object, uint32_t scale)
{
    (void)object;
    (void)scale;
}

void lv_image_set_inner_align(lv_obj_t *object, int32_t align)
{
    if (lv_obj_is_valid(object)) {
        object->image_inner_align = align;
    }
}

void lv_roller_set_options(lv_obj_t *object, const char *options,
                           int32_t mode)
{
    if (!lv_obj_is_valid(object)) {
        return;
    }
    const char *source = options != NULL ? options : "";
    (void)strncpy(
        object->roller_options, source,
        sizeof(object->roller_options) - 1U);
    object->roller_options[sizeof(object->roller_options) - 1U] = '\0';
    object->roller_option_count = 1U;
    for (const char *cursor = source; *cursor != '\0'; ++cursor) {
        if (*cursor == '\n') {
            ++object->roller_option_count;
        }
    }
    object->roller_mode = mode;
}

void lv_roller_set_visible_row_count(lv_obj_t *object, uint32_t count)
{
    if (lv_obj_is_valid(object)) {
        object->roller_visible_rows = count;
    }
}

void lv_roller_set_selected(lv_obj_t *object, uint32_t selected,
                            int32_t animation)
{
    (void)animation;
    if (lv_obj_is_valid(object) &&
        object->roller_option_count > 0U) {
        object->value =
            selected < object->roller_option_count
                ? selected
                : object->roller_option_count - 1U;
    }
}

uint32_t lv_roller_get_selected(const lv_obj_t *object)
{
    return object != NULL ? object->value : 0U;
}

lv_color_t lv_color_hex(uint32_t value)
{
    return value;
}

lv_color_t lv_color_white(void)
{
    return 0xFFFFFFU;
}

lv_color_t lv_color_black(void)
{
    return 0U;
}

lv_result_t lv_async_call(lv_async_cb_t callback, void *user_data)
{
    if (callback == NULL ||
        s_async_call_count >= FAKE_LVGL_MAX_ASYNC_CALLS) {
        return LV_RESULT_INVALID;
    }
    s_async_calls[s_async_call_count++] = (fake_async_call_t){
        .callback = callback,
        .user_data = user_data,
    };
    return LV_RESULT_OK;
}

lv_result_t lv_async_call_cancel(
    lv_async_cb_t callback, void *user_data)
{
    return fake_lvgl_cancel_async(callback, user_data) > 0U
               ? LV_RESULT_OK
               : LV_RESULT_INVALID;
}

uint32_t fake_lvgl_pending_async_count(void)
{
    return s_async_call_count;
}

void fake_lvgl_drain_async(void)
{
    while (s_async_call_count > 0U) {
        const fake_async_call_t call = s_async_calls[0];
        for (uint32_t index = 1U; index < s_async_call_count; ++index) {
            s_async_calls[index - 1U] = s_async_calls[index];
        }
        --s_async_call_count;
        s_async_calls[s_async_call_count] = (fake_async_call_t){0};
        call.callback(call.user_data);
    }
}

uint32_t fake_lvgl_cancel_async(
    lv_async_cb_t callback, void *user_data)
{
    if (callback == NULL) {
        return 0U;
    }
    uint32_t removed = 0U;
    uint32_t output = 0U;
    for (uint32_t index = 0U; index < s_async_call_count; ++index) {
        const fake_async_call_t call = s_async_calls[index];
        if (call.callback == callback && call.user_data == user_data) {
            ++removed;
            continue;
        }
        s_async_calls[output++] = call;
    }
    for (uint32_t index = output; index < s_async_call_count; ++index) {
        s_async_calls[index] = (fake_async_call_t){0};
    }
    s_async_call_count = output;
    return removed;
}

lv_indev_t *lv_indev_active(void)
{
    return &s_indev;
}

lv_dir_t lv_indev_get_gesture_dir(const lv_indev_t *indev)
{
    return indev != NULL ? indev->gesture_dir : LV_DIR_NONE;
}

void lv_indev_get_point(const lv_indev_t *indev, lv_point_t *point)
{
    if (point != NULL) {
        *point = indev != NULL ? indev->point : (lv_point_t){0};
    }
}

void lv_anim_init(lv_anim_t *animation)
{
    if (animation != NULL) {
        memset(animation, 0, sizeof(*animation));
    }
}

void lv_anim_set_var(lv_anim_t *animation, void *variable)
{
    if (animation != NULL) {
        animation->var = variable;
    }
}

void lv_anim_set_exec_cb(
    lv_anim_t *animation, lv_anim_exec_xcb_t callback)
{
    if (animation != NULL) {
        animation->exec_cb = callback;
    }
}

void lv_anim_set_values(
    lv_anim_t *animation, int32_t start, int32_t end)
{
    if (animation != NULL) {
        animation->start_value = start;
        animation->end_value = end;
    }
}

void lv_anim_set_duration(lv_anim_t *animation, uint32_t duration)
{
    if (animation != NULL) {
        animation->duration = duration;
    }
}

void lv_anim_set_path_cb(
    lv_anim_t *animation, int32_t (*callback)(const lv_anim_t *))
{
    (void)animation;
    (void)callback;
}

void lv_anim_set_ready_cb(
    lv_anim_t *animation, lv_anim_completed_cb_t callback)
{
    if (animation != NULL) {
        animation->completed_cb = callback;
    }
}

void lv_anim_set_deleted_cb(
    lv_anim_t *animation, lv_anim_deleted_cb_t callback)
{
    if (animation != NULL) {
        animation->deleted_cb = callback;
    }
}

void lv_anim_set_user_data(lv_anim_t *animation, void *user_data)
{
    if (animation != NULL) {
        animation->user_data = user_data;
    }
}

void *lv_anim_get_user_data(const lv_anim_t *animation)
{
    return animation != NULL ? animation->user_data : NULL;
}

lv_anim_t *lv_anim_start(const lv_anim_t *animation)
{
    if (animation == NULL || animation->var == NULL ||
        animation->exec_cb == NULL) {
        return NULL;
    }
    (void)lv_anim_delete(animation->var, animation->exec_cb);
    if (s_animation_start_failure_armed) {
        if (s_successful_animation_starts_before_failure == 0U) {
            s_animation_start_failure_armed = false;
            return NULL;
        }
        --s_successful_animation_starts_before_failure;
    }
    for (size_t index = 0U;
         index < FAKE_LVGL_MAX_ANIMATIONS; ++index) {
        if (!s_animation_active[index]) {
            s_animations[index] = *animation;
            s_animation_active[index] = true;
            animation->exec_cb(
                animation->var, animation->start_value);
            return &s_animations[index];
        }
    }
    return NULL;
}

bool lv_anim_delete(void *variable, lv_anim_exec_xcb_t callback)
{
    bool removed = false;
    for (size_t index = 0U;
         index < FAKE_LVGL_MAX_ANIMATIONS; ++index) {
        if (s_animation_active[index] &&
            s_animations[index].var == variable &&
            (callback == NULL ||
             s_animations[index].exec_cb == callback)) {
            lv_anim_t deleted = s_animations[index];
            s_animation_active[index] = false;
            s_animations[index] = (lv_anim_t){0};
            if (s_deleted_animation_capture_user_data_size != 0U &&
                deleted.completed_cb != NULL &&
                s_captured_animation_count <
                    FAKE_LVGL_MAX_ANIMATIONS) {
                const size_t captured_index =
                    s_captured_animation_count++;
                s_captured_animations[captured_index] = deleted;
                assert(s_deleted_animation_capture_user_data_size <=
                       FAKE_LVGL_CAPTURE_USER_DATA_BYTES);
                if (deleted.user_data != NULL) {
                    memcpy(
                        s_captured_animation_user_data[captured_index],
                        deleted.user_data,
                        s_deleted_animation_capture_user_data_size);
                    s_captured_animation_user_data_sizes[captured_index] =
                        s_deleted_animation_capture_user_data_size;
                    s_captured_animations[captured_index].user_data =
                        s_captured_animation_user_data[captured_index];
                }
            }
            if (deleted.deleted_cb != NULL) {
                deleted.deleted_cb(&deleted);
            }
            removed = true;
        }
    }
    return removed;
}

int32_t lv_anim_path_ease_out(const lv_anim_t *animation)
{
    return animation != NULL ? animation->end_value : 0;
}

void *lv_malloc(size_t size)
{
    return malloc(size);
}

void lv_free(void *pointer)
{
    free(pointer);
}

lv_obj_t *lv_screen_active(void)
{
    return s_active_screen;
}

lv_obj_t *lv_display_get_screen_loading(lv_display_t *display)
{
    (void)display;
    return lv_obj_is_valid(s_loading_screen)
        ? s_loading_screen : NULL;
}

lv_obj_t *lv_display_get_screen_prev(lv_display_t *display)
{
    (void)display;
    return lv_obj_is_valid(s_previous_screen)
        ? s_previous_screen : NULL;
}

static void start_screen_transition(void)
{
    if (!lv_obj_is_valid(s_loading_screen) ||
        s_active_screen == s_loading_screen) {
        return;
    }
    s_previous_screen = s_active_screen;
    s_active_screen = s_loading_screen;
}

void lv_anim_refr_now(void)
{
    start_screen_transition();
}

static void complete_screen_transition(void)
{
    start_screen_transition();
    lv_obj_t *previous = s_previous_screen;
    const bool auto_delete = s_delete_previous;
    s_loading_screen = NULL;
    s_previous_screen = NULL;
    s_delete_previous = false;
    if (!lv_obj_is_valid(previous)) {
        return;
    }
    (void)lv_obj_send_event(
        previous, LV_EVENT_SCREEN_UNLOADED, NULL);
    if (auto_delete && lv_obj_is_valid(previous)) {
        lv_obj_delete(previous);
    }
}

static void force_load_pending_screen(void)
{
    if (!lv_obj_is_valid(s_loading_screen) ||
        s_active_screen == s_loading_screen) {
        return;
    }
    lv_obj_t *old_active = s_active_screen;
    s_previous_screen = old_active;
    s_active_screen = s_loading_screen;
    s_loading_screen = NULL;
    if (lv_obj_is_valid(old_active)) {
        (void)lv_obj_send_event(
            old_active, LV_EVENT_SCREEN_UNLOADED, NULL);
    }
}

void lv_indev_wait_release(lv_indev_t *indev)
{
    (void)indev;
    ++s_wait_release_count;
}

uint32_t fake_lvgl_wait_release_count(void)
{
    return s_wait_release_count;
}

int32_t lv_display_get_horizontal_resolution(const lv_display_t *display)
{
    const lv_display_t *selected = display != NULL ? display : &s_display;
    return selected->horizontal_resolution;
}

int32_t lv_display_get_vertical_resolution(const lv_display_t *display)
{
    const lv_display_t *selected = display != NULL ? display : &s_display;
    return selected->vertical_resolution;
}

lv_obj_t *lv_layer_top(void)
{
    if (!lv_obj_is_valid(s_layer_top)) {
        s_layer_top = lv_obj_create(NULL);
    }
    return s_layer_top;
}

void lv_screen_load(lv_obj_t *screen)
{
    lv_screen_load_anim(
        screen, LV_SCR_LOAD_ANIM_NONE, 0U, 0U, false);
}

void lv_screen_load_anim(lv_obj_t *screen, lv_screen_load_anim_t animation,
                         uint32_t time, uint32_t delay, bool auto_delete)
{
    s_last_screen_load_anim = animation;
    (void)time;
    (void)delay;
    if (screen == s_active_screen || screen == s_loading_screen) {
        return;
    }
    if (lv_obj_is_valid(s_loading_screen) &&
        s_active_screen != s_loading_screen) {
        force_load_pending_screen();
    }
    if (lv_obj_is_valid(s_previous_screen) && s_delete_previous) {
        lv_obj_delete(s_previous_screen);
    }
    s_previous_screen = NULL;
    if (time == 0U && delay == 0U) {
        lv_obj_t *old_active = s_active_screen;
        s_active_screen = screen;
        s_loading_screen = NULL;
        s_delete_previous = false;
        if (lv_obj_is_valid(old_active)) {
            (void)lv_obj_send_event(
                old_active, LV_EVENT_SCREEN_UNLOADED, NULL);
        }
        if (auto_delete && lv_obj_is_valid(old_active)) {
            lv_obj_delete(old_active);
        }
    } else {
        s_loading_screen = screen;
        s_delete_previous = auto_delete;
    }
}

lv_timer_t *lv_timer_create(lv_timer_cb_t callback, uint32_t period,
                            void *user_data)
{
    (void)period;
    if (s_fail_next_timer_create) {
        s_fail_next_timer_create = false;
        return NULL;
    }
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        if (s_timers[index] == NULL) {
            s_timers[index] = calloc(1U, sizeof(*s_timers[index]));
            if (s_timers[index] != NULL) {
                s_timers[index]->callback = callback;
                s_timers[index]->period_ms = period;
                s_timers[index]->user_data = user_data;
                ++s_timer_create_count;
            }
            return s_timers[index];
        }
    }
    return NULL;
}

void fake_lvgl_fail_next_timer_create(void)
{
    s_fail_next_timer_create = true;
}

void fake_lvgl_capture_next_deleted_timer(void)
{
    s_capture_next_deleted_timer = true;
}

void lv_timer_set_repeat_count(lv_timer_t *timer, int32_t repeat_count)
{
    (void)timer;
    (void)repeat_count;
}

void lv_timer_del(lv_timer_t *timer)
{
    if (timer != NULL) {
        if (timer->deleted) {
            ++s_timer_double_delete_count;
            return;
        }
        if (s_capture_next_deleted_timer) {
            s_capture_next_deleted_timer = false;
            s_last_deleted_timer_cb = timer->callback;
            s_last_deleted_timer_user_data = timer->user_data;
        }
        timer->deleted = true;
        ++s_timer_delete_count;
    }
}

static void fire_ready_timers(void)
{
    lv_timer_t *ready[FAKE_LVGL_MAX_TIMERS];
    memcpy(ready, s_timers, sizeof(ready));
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        lv_timer_t *timer = s_timers[index];
        if (timer != NULL && timer == ready[index] &&
            !timer->deleted && timer->callback != NULL) {
            timer->callback(timer);
        }
        if (timer != NULL && timer->deleted) {
            free(timer);
            s_timers[index] = NULL;
        }
    }
}

static lv_timer_t *only_live_timer(void)
{
    lv_timer_t *result = NULL;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        if (s_timers[index] != NULL && !s_timers[index]->deleted) {
            assert(result == NULL);
            result = s_timers[index];
        }
    }
    return result;
}

void fake_lvgl_replay_last_deleted_timer_on_only_live_timer(void)
{
    lv_timer_t *live = only_live_timer();
    assert(live != NULL);
    assert(s_last_deleted_timer_cb != NULL);
    void *const current = live->user_data;
    live->user_data = s_last_deleted_timer_user_data;
    s_last_deleted_timer_cb(live);
    if (!live->deleted) {
        live->user_data = current;
    }
}

void *lv_timer_get_user_data(lv_timer_t *timer)
{
    return timer != NULL ? timer->user_data : NULL;
}

void fake_lvgl_fire_timers_before_screen_transition(void)
{
    fire_ready_timers();
}

void fake_lvgl_complete_screen_transition(void)
{
    complete_screen_transition();
}

void fake_lvgl_fire_timers(void)
{
    complete_screen_transition();
    fire_ready_timers();
}

uint32_t fake_lvgl_live_object_count(void)
{
    uint32_t count = 0U;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        if (s_objects[index] != NULL && !s_objects[index]->deleted) {
            ++count;
        }
    }
    return count;
}

uint32_t fake_lvgl_object_create_count(void)
{
    return s_object_create_count;
}

uint32_t fake_lvgl_object_delete_count(void)
{
    return s_object_delete_count;
}

uint32_t fake_lvgl_invalidate_count(void)
{
    return s_invalidate_count;
}

uint32_t fake_lvgl_live_timer_count(void)
{
    uint32_t count = 0U;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        if (s_timers[index] != NULL && !s_timers[index]->deleted) {
            ++count;
        }
    }
    return count;
}

uint32_t fake_lvgl_live_timer_period_ms(void)
{
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        if (s_timers[index] != NULL && !s_timers[index]->deleted) {
            return s_timers[index]->period_ms;
        }
    }
    return 0U;
}

uint32_t fake_lvgl_timer_handler_calls(void)
{
    return s_timer_handler_calls;
}

uint32_t fake_lvgl_registered_callback_count(void)
{
    uint32_t count = 0U;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        if (s_objects[index] != NULL && !s_objects[index]->deleted) {
            count += (uint32_t)s_objects[index]->event_count;
        }
    }
    return count;
}

uint32_t fake_lvgl_clean_call_count(void)
{
    return s_clean_call_count;
}

uint32_t fake_lvgl_label_set_text_count(void)
{
    return s_label_set_text_count;
}

lv_obj_t *fake_lvgl_child_at(lv_obj_t *parent, size_t index)
{
    size_t found = 0U;
    for (size_t slot = 0U; slot < FAKE_LVGL_MAX_OBJECTS; ++slot) {
        if (s_objects[slot] == NULL || s_objects[slot]->deleted ||
            s_objects[slot]->parent != parent) {
            continue;
        }
        if (found++ == index) {
            return s_objects[slot];
        }
    }
    return NULL;
}

size_t fake_lvgl_child_count(const lv_obj_t *parent)
{
    size_t count = 0U;
    for (size_t slot = 0U; slot < FAKE_LVGL_MAX_OBJECTS; ++slot) {
        if (s_objects[slot] != NULL && !s_objects[slot]->deleted &&
            s_objects[slot]->parent == parent) {
            ++count;
        }
    }
    return count;
}

bool fake_lvgl_is_top_child(const lv_obj_t *object)
{
    if (!lv_obj_is_valid(object)) {
        return false;
    }
    for (size_t slot = 0U; slot < FAKE_LVGL_MAX_OBJECTS; ++slot) {
        const lv_obj_t *candidate = s_objects[slot];
        if (candidate != NULL && !candidate->deleted &&
            candidate->parent == object->parent &&
            candidate->z_order > object->z_order) {
            return false;
        }
    }
    return true;
}

bool fake_lvgl_is_effectively_visible(const lv_obj_t *object)
{
    if (!lv_obj_is_valid(object)) {
        return false;
    }
    for (const lv_obj_t *current = object;
         current != NULL; current = current->parent) {
        if (!lv_obj_is_valid(current) ||
            (current->flags & LV_OBJ_FLAG_HIDDEN) != 0U) {
            return false;
        }
    }
    return true;
}

static bool descendant_of(
    const lv_obj_t *object, const lv_obj_t *ancestor)
{
    for (const lv_obj_t *current = object;
         current != NULL; current = current->parent) {
        if (current->parent == ancestor) {
            return true;
        }
    }
    return false;
}

lv_obj_t *fake_lvgl_find_descendant_by_text(
    const lv_obj_t *parent, const char *text)
{
    if (parent == NULL || text == NULL) {
        return NULL;
    }
    for (size_t slot = 0U; slot < FAKE_LVGL_MAX_OBJECTS; ++slot) {
        lv_obj_t *candidate = s_objects[slot];
        if (lv_obj_is_valid(candidate) &&
            descendant_of(candidate, parent) &&
            strcmp(candidate->text, text) == 0) {
            return candidate;
        }
    }
    return NULL;
}

size_t fake_lvgl_event_count(const lv_obj_t *object,
                             lv_event_code_t filter)
{
    if (!lv_obj_is_valid(object)) {
        return 0U;
    }
    size_t count = 0U;
    for (size_t index = 0U; index < object->event_count; ++index) {
        if (object->events[index].filter == filter) {
            ++count;
        }
    }
    return count;
}

int32_t fake_lvgl_width(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->width : 0;
}

int32_t fake_lvgl_height(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->height : 0;
}

int32_t fake_lvgl_align(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->align : 0;
}

bool fake_lvgl_align_was_set(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) && object->align_set;
}

int32_t fake_lvgl_align_x(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->align_x : 0;
}

int32_t fake_lvgl_align_y(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->align_y : 0;
}

int32_t fake_lvgl_radius(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->radius : 0;
}

int32_t fake_lvgl_shadow_width(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->shadow_width : 0;
}

bool fake_lvgl_shadow_width_was_set(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) && object->shadow_width_set;
}

uint32_t fake_lvgl_flags(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->flags : 0U;
}

lv_color_t fake_lvgl_bg_color(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->bg_color : 0U;
}

lv_color_t fake_lvgl_text_color(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->text_color : 0U;
}

lv_opa_t fake_lvgl_bg_opa(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->bg_opa : 0U;
}

const char *fake_lvgl_label_text(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->text : "";
}

int32_t fake_lvgl_label_long_mode(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->label_long_mode : 0;
}

int32_t fake_lvgl_arc_min(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->arc_min : 0;
}

int32_t fake_lvgl_arc_max(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->arc_max : 0;
}

int32_t fake_lvgl_arc_rotation(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->arc_rotation : 0;
}

int32_t fake_lvgl_arc_bg_start(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->arc_bg_start : 0;
}

int32_t fake_lvgl_arc_bg_end(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->arc_bg_end : 0;
}

int32_t fake_lvgl_arc_value(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? (int32_t)object->value : 0;
}

int32_t fake_lvgl_arc_width(const lv_obj_t *object, uint32_t part)
{
    if (!lv_obj_is_valid(object)) {
        return 0;
    }
    return part == LV_PART_INDICATOR ? object->arc_width_indicator
                                     : object->arc_width_main;
}

lv_color_t fake_lvgl_arc_color(const lv_obj_t *object, uint32_t part)
{
    if (!lv_obj_is_valid(object)) {
        return 0U;
    }
    return part == LV_PART_INDICATOR ? object->arc_color_indicator
                                     : object->arc_color_main;
}

const char *fake_lvgl_roller_options(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->roller_options : "";
}

int32_t fake_lvgl_roller_mode(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->roller_mode : 0;
}

uint32_t fake_lvgl_roller_visible_rows(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->roller_visible_rows : 0U;
}

uint32_t fake_lvgl_roller_selected(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->value : 0U;
}

uint32_t fake_lvgl_roller_option_count(const lv_obj_t *object)
{
    return lv_obj_is_valid(object)
        ? object->roller_option_count
        : 0U;
}

static lv_result_t fake_lvgl_roller_finish(
    lv_obj_t *object, uint32_t selected, lv_event_code_t terminal)
{
    if (!lv_obj_is_valid(object) ||
        object->roller_option_count == 0U) {
        return LV_RESULT_INVALID;
    }
    lv_roller_set_selected(object, selected, LV_ANIM_OFF);
    lv_result_t result =
        lv_obj_send_event(object, LV_EVENT_VALUE_CHANGED, NULL);
    if (result != LV_RESULT_OK) {
        return result;
    }
    return lv_obj_send_event(object, terminal, NULL);
}

lv_result_t fake_lvgl_roller_release(
    lv_obj_t *object, uint32_t selected)
{
    return fake_lvgl_roller_finish(
        object, selected, LV_EVENT_RELEASED);
}

lv_result_t fake_lvgl_roller_press_lost(
    lv_obj_t *object, uint32_t selected)
{
    return fake_lvgl_roller_finish(
        object, selected, LV_EVENT_PRESS_LOST);
}

int32_t fake_lvgl_scroll_snap_y(const lv_obj_t *object)
{
    return lv_obj_is_valid(object) ? object->scroll_snap_y : 0;
}

uint32_t fake_lvgl_scroll_to_y_count(void)
{
    return s_scroll_to_y_count;
}

bool fake_lvgl_has_state(const lv_obj_t *object, uint32_t state)
{
    return lv_obj_is_valid(object) && (object->states & state) != 0U;
}

void fake_lvgl_set_gesture_dir(lv_dir_t direction)
{
    s_indev.gesture_dir = direction;
}

void fake_lvgl_set_point(int32_t x, int32_t y)
{
    s_indev.point = (lv_point_t){
        .x = x,
        .y = y,
    };
}

uint32_t lv_tick_get(void)
{
    return s_tick;
}

void fake_lvgl_set_tick(uint32_t tick)
{
    s_tick = tick;
}

void fake_lvgl_set_display_resolution(int32_t width, int32_t height)
{
    s_display.horizontal_resolution = width;
    s_display.vertical_resolution = height;
}

lv_screen_load_anim_t fake_lvgl_last_screen_load_anim(void)
{
    return s_last_screen_load_anim;
}

size_t fake_lvgl_active_animation_count(void)
{
    size_t count = 0U;
    for (size_t index = 0U;
         index < FAKE_LVGL_MAX_ANIMATIONS; ++index) {
        if (s_animation_active[index]) {
            ++count;
        }
    }
    return count;
}

bool fake_lvgl_all_animations_have_duration(uint32_t duration)
{
    bool found = false;
    for (size_t index = 0U;
         index < FAKE_LVGL_MAX_ANIMATIONS; ++index) {
        if (!s_animation_active[index]) {
            continue;
        }
        found = true;
        if (s_animations[index].duration != duration) {
            return false;
        }
    }
    return found;
}

size_t fake_lvgl_capture_active_animation_callbacks(void)
{
    return fake_lvgl_capture_active_animation_callbacks_with_user_data(0U);
}

size_t fake_lvgl_capture_active_animation_callbacks_with_user_data(
    size_t user_data_size)
{
    assert(user_data_size <= FAKE_LVGL_CAPTURE_USER_DATA_BYTES);
    memset(s_captured_animations, 0, sizeof(s_captured_animations));
    memset(s_captured_animation_user_data, 0,
           sizeof(s_captured_animation_user_data));
    memset(s_captured_animation_user_data_sizes, 0,
           sizeof(s_captured_animation_user_data_sizes));
    s_captured_animation_count = 0U;
    for (size_t index = 0U;
         index < FAKE_LVGL_MAX_ANIMATIONS; ++index) {
        if (!s_animation_active[index] ||
            s_animations[index].completed_cb == NULL) {
            continue;
        }
        const size_t captured_index = s_captured_animation_count++;
        s_captured_animations[captured_index] = s_animations[index];
        if (user_data_size != 0U &&
            s_animations[index].user_data != NULL) {
            memcpy(s_captured_animation_user_data[captured_index],
                   s_animations[index].user_data, user_data_size);
            s_captured_animation_user_data_sizes[captured_index] =
                user_data_size;
            s_captured_animations[captured_index].user_data =
                s_captured_animation_user_data[captured_index];
        }
    }
    return s_captured_animation_count;
}

void fake_lvgl_capture_deleted_animation_callbacks_with_user_data(
    size_t user_data_size)
{
    assert(user_data_size <= FAKE_LVGL_CAPTURE_USER_DATA_BYTES);
    memset(s_captured_animations, 0, sizeof(s_captured_animations));
    memset(s_captured_animation_user_data, 0,
           sizeof(s_captured_animation_user_data));
    memset(s_captured_animation_user_data_sizes, 0,
           sizeof(s_captured_animation_user_data_sizes));
    s_captured_animation_count = 0U;
    s_deleted_animation_capture_user_data_size = user_data_size;
}

size_t fake_lvgl_captured_animation_callback_count(void)
{
    return s_captured_animation_count;
}

void fake_lvgl_fire_captured_animation_callbacks(void)
{
    lv_anim_t captured[FAKE_LVGL_MAX_ANIMATIONS];
    unsigned char captured_user_data
        [FAKE_LVGL_MAX_ANIMATIONS][FAKE_LVGL_CAPTURE_USER_DATA_BYTES];
    size_t captured_user_data_sizes[FAKE_LVGL_MAX_ANIMATIONS];
    const size_t count = s_captured_animation_count;
    memcpy(captured, s_captured_animations, sizeof(captured));
    memcpy(captured_user_data, s_captured_animation_user_data,
           sizeof(captured_user_data));
    memcpy(captured_user_data_sizes,
           s_captured_animation_user_data_sizes,
           sizeof(captured_user_data_sizes));
    for (size_t index = 0U; index < count; ++index) {
        if (captured_user_data_sizes[index] != 0U) {
            captured[index].user_data = captured_user_data[index];
        }
    }
    memset(s_captured_animations, 0, sizeof(s_captured_animations));
    memset(s_captured_animation_user_data, 0,
           sizeof(s_captured_animation_user_data));
    memset(s_captured_animation_user_data_sizes, 0,
           sizeof(s_captured_animation_user_data_sizes));
    s_captured_animation_count = 0U;
    s_deleted_animation_capture_user_data_size = 0U;
    for (size_t index = 0U; index < count; ++index) {
        captured[index].completed_cb(&captured[index]);
    }
}

void fake_lvgl_finish_animations(void)
{
    for (;;) {
        size_t index = FAKE_LVGL_MAX_ANIMATIONS;
        for (size_t candidate = 0U;
             candidate < FAKE_LVGL_MAX_ANIMATIONS;
             ++candidate) {
            if (s_animation_active[candidate]) {
                index = candidate;
                break;
            }
        }
        if (index == FAKE_LVGL_MAX_ANIMATIONS) {
            return;
        }
        const lv_anim_t animation = s_animations[index];
        s_animation_active[index] = false;
        s_animations[index] = (lv_anim_t){0};
        animation.exec_cb(
            animation.var, animation.end_value);
        if (animation.completed_cb != NULL) {
            lv_anim_t completed = animation;
            animation.completed_cb(&completed);
        }
        if (animation.deleted_cb != NULL) {
            lv_anim_t deleted = animation;
            animation.deleted_cb(&deleted);
        }
    }
}

void fake_lvgl_fail_animation_start_after(uint32_t successful_starts)
{
    s_successful_animation_starts_before_failure = successful_starts;
    s_animation_start_failure_armed = true;
}

uint32_t fake_lvgl_timer_create_count(void)
{
    return s_timer_create_count;
}

uint32_t fake_lvgl_timer_delete_count(void)
{
    return s_timer_delete_count;
}

uint32_t fake_lvgl_timer_double_delete_count(void)
{
    return s_timer_double_delete_count;
}

void fake_lvgl_complete_draw(lv_obj_t *object)
{
    (void)lv_obj_send_event(object, LV_EVENT_DRAW_POST, NULL);
}

const void *fake_lvgl_image_source(const lv_obj_t *object)
{
    return lv_obj_is_valid(object)
        ? object->image_source
        : NULL;
}

int32_t fake_lvgl_image_inner_align(const lv_obj_t *object)
{
    return lv_obj_is_valid(object)
        ? object->image_inner_align
        : 0;
}
