#include "lvgl.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

struct lv_timer_t {
    lv_timer_cb_t callback;
    bool deleted;
};

#define FAKE_LVGL_MAX_OBJECTS 256U
#define FAKE_LVGL_MAX_TIMERS 16U

static lv_obj_t *s_objects[FAKE_LVGL_MAX_OBJECTS];
static lv_timer_t *s_timers[FAKE_LVGL_MAX_TIMERS];
static uint32_t s_next_object_id;
static lv_obj_t *s_active_screen;
static lv_obj_t *s_auto_delete_screen;
static uint32_t s_timer_handler_calls;
static lv_indev_t s_indev;
static uint32_t s_successful_creates_before_failure;
static bool s_create_failure_armed;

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
    s_active_screen = NULL;
    s_auto_delete_screen = NULL;
    s_timer_handler_calls = 0U;
    s_successful_creates_before_failure = 0U;
    s_create_failure_armed = false;
    memset(&s_indev, 0, sizeof(s_indev));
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
                s_objects[index]->parent = parent;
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
    return lv_obj_create(parent);
}

lv_obj_t *lv_label_create(lv_obj_t *parent)
{
    return lv_obj_create(parent);
}

lv_obj_t *lv_arc_create(lv_obj_t *parent)
{
    return lv_obj_create(parent);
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
    if (object == NULL || object->deleted) {
        return;
    }
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        if (s_objects[index] != NULL &&
            s_objects[index]->parent == object &&
            !s_objects[index]->deleted) {
            delete_object(s_objects[index]);
        }
    }
    (void)lv_obj_send_event(object, LV_EVENT_DELETE, NULL);
    object->deleted = true;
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

#define FAKE_NOOP_OBJECT_3(function_name, type2, type3) \
    void function_name(lv_obj_t *object, type2 value2, type3 value3) \
    { \
        (void)object; \
        (void)value2; \
        (void)value3; \
    }

FAKE_NOOP_OBJECT_3(lv_obj_set_size, int32_t, int32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_pos, int32_t, int32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_radius, int32_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_bg_color, lv_color_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_bg_opa, lv_opa_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_border_color, lv_color_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_border_width, int32_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_border_opa, lv_opa_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_pad_all, int32_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_clip_corner, bool, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_text_font, const lv_font_t *, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_text_color, lv_color_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_text_align, int32_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_arc_width, int32_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_arc_color, lv_color_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_arc_opa, lv_opa_t, uint32_t)
FAKE_NOOP_OBJECT_3(lv_obj_set_style_arc_rounded, bool, uint32_t)

void lv_obj_set_width(lv_obj_t *object, int32_t width)
{
    (void)object;
    (void)width;
}

void lv_obj_align(lv_obj_t *object, int32_t align, int32_t x, int32_t y)
{
    (void)object;
    (void)align;
    (void)x;
    (void)y;
}

void lv_obj_center(lv_obj_t *object)
{
    (void)object;
}

void lv_obj_add_flag(lv_obj_t *object, uint32_t flags)
{
    (void)object;
    (void)flags;
}

void lv_obj_remove_flag(lv_obj_t *object, uint32_t flags)
{
    (void)object;
    (void)flags;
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
    (void)object;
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

lv_result_t lv_obj_send_event(lv_obj_t *object, lv_event_code_t code,
                              void *parameter)
{
    (void)parameter;
    if (!lv_obj_is_valid(object)) {
        return LV_RESULT_INVALID;
    }
    const size_t event_count = object->event_count;
    for (size_t index = 0U; index < event_count; ++index) {
        const lv_event_dsc_t descriptor = object->events[index];
        if (descriptor.callback == NULL ||
            (descriptor.filter != LV_EVENT_ALL &&
             descriptor.filter != code)) {
            continue;
        }
        lv_event_t event = {
            .code = code,
            .target = object,
            .current_target = object,
            .user_data = descriptor.user_data,
        };
        descriptor.callback(&event);
    }
    return LV_RESULT_OK;
}

lv_event_code_t lv_event_get_code(const lv_event_t *event)
{
    return event != NULL ? event->code : LV_EVENT_ALL;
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
    (void)object;
    (void)text;
}

void lv_label_set_long_mode(lv_obj_t *object, int32_t mode)
{
    (void)object;
    (void)mode;
}

void lv_arc_set_range(lv_obj_t *object, int32_t minimum, int32_t maximum)
{
    (void)object;
    (void)minimum;
    (void)maximum;
}

void lv_arc_set_rotation(lv_obj_t *object, int32_t rotation)
{
    (void)object;
    (void)rotation;
}

void lv_arc_set_value(lv_obj_t *object, int32_t value)
{
    if (object != NULL) {
        object->value = (uint32_t)value;
    }
}

void lv_image_set_src(lv_obj_t *object, const void *source)
{
    (void)object;
    (void)source;
}

void lv_image_set_scale(lv_obj_t *object, uint32_t scale)
{
    (void)object;
    (void)scale;
}

void lv_image_set_inner_align(lv_obj_t *object, int32_t align)
{
    (void)object;
    (void)align;
}

void lv_roller_set_options(lv_obj_t *object, const char *options,
                           int32_t mode)
{
    (void)object;
    (void)options;
    (void)mode;
}

void lv_roller_set_visible_row_count(lv_obj_t *object, uint32_t count)
{
    (void)object;
    (void)count;
}

void lv_roller_set_selected(lv_obj_t *object, uint32_t selected,
                            int32_t animation)
{
    (void)animation;
    if (object != NULL) {
        object->value = selected;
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
    if (callback == NULL) {
        return LV_RESULT_INVALID;
    }
    callback(user_data);
    return LV_RESULT_OK;
}

lv_indev_t *lv_indev_active(void)
{
    return &s_indev;
}

lv_dir_t lv_indev_get_gesture_dir(const lv_indev_t *indev)
{
    return indev != NULL ? indev->gesture_dir : LV_DIR_NONE;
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

void lv_screen_load(lv_obj_t *screen)
{
    s_active_screen = screen;
}

void lv_screen_load_anim(lv_obj_t *screen, lv_screen_load_anim_t animation,
                         uint32_t time, uint32_t delay, bool auto_delete)
{
    (void)animation;
    (void)time;
    (void)delay;
    if (auto_delete) {
        s_auto_delete_screen = s_active_screen;
    }
    s_active_screen = screen;
}

lv_timer_t *lv_timer_create(lv_timer_cb_t callback, uint32_t period,
                            void *user_data)
{
    (void)period;
    (void)user_data;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        if (s_timers[index] == NULL) {
            s_timers[index] = calloc(1U, sizeof(*s_timers[index]));
            if (s_timers[index] != NULL) {
                s_timers[index]->callback = callback;
            }
            return s_timers[index];
        }
    }
    return NULL;
}

void lv_timer_set_repeat_count(lv_timer_t *timer, int32_t repeat_count)
{
    (void)timer;
    (void)repeat_count;
}

void lv_timer_del(lv_timer_t *timer)
{
    if (timer != NULL) {
        timer->deleted = true;
    }
}

void fake_lvgl_fire_timers(void)
{
    if (s_auto_delete_screen != NULL) {
        lv_obj_delete(s_auto_delete_screen);
        s_auto_delete_screen = NULL;
    }
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        lv_timer_t *timer = s_timers[index];
        if (timer != NULL && !timer->deleted && timer->callback != NULL) {
            timer->callback(timer);
        }
        if (timer != NULL && timer->deleted) {
            free(timer);
            s_timers[index] = NULL;
        }
    }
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

uint32_t fake_lvgl_timer_handler_calls(void)
{
    return s_timer_handler_calls;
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

void fake_lvgl_set_gesture_dir(lv_dir_t direction)
{
    s_indev.gesture_dir = direction;
}
