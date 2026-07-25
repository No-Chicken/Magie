#include "gesture_router.h"

typedef struct {
    ui_gesture_handler_t handler;
    void *context;
} gesture_binding_t;

ui_gesture_t gesture_router_decode(lv_dir_t direction)
{
    switch (direction) {
        case LV_DIR_LEFT:
            return UI_GESTURE_LEFT;
        case LV_DIR_RIGHT:
            return UI_GESTURE_RIGHT;
        case LV_DIR_TOP:
            return UI_GESTURE_UP;
        case LV_DIR_BOTTOM:
            return UI_GESTURE_DOWN;
        default:
            return UI_GESTURE_NONE;
    }
}

static void gesture_event_cb(lv_event_t *event)
{
    gesture_binding_t *binding = lv_event_get_user_data(event);
    if (binding == NULL || binding->handler == NULL) {
        return;
    }
    const ui_gesture_t gesture =
        gesture_router_decode(
            lv_indev_get_gesture_dir(lv_indev_active()));
    if (gesture != UI_GESTURE_NONE) {
        binding->handler(gesture, binding->context);
    }
}

static void binding_delete_cb(lv_event_t *event)
{
    lv_free(lv_event_get_user_data(event));
}

esp_err_t gesture_router_attach(lv_obj_t *object,
                                ui_gesture_handler_t handler,
                                void *context)
{
    if (object == NULL || handler == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    gesture_binding_t *binding = lv_malloc(sizeof(*binding));
    if (binding == NULL) {
        return ESP_ERR_NO_MEM;
    }
    binding->handler = handler;
    binding->context = context;
    lv_obj_add_event_cb(
        object, gesture_event_cb, LV_EVENT_GESTURE, binding);
    lv_obj_add_event_cb(
        object, binding_delete_cb, LV_EVENT_DELETE, binding);
    return ESP_OK;
}
