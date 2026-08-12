#include "gesture_router.h"

#include <stdlib.h>

static void reset_router(gesture_router_t *router)
{
    if (router != NULL) {
        router->owner = GESTURE_OWNER_NONE;
        router->origin = (lv_point_t){0};
        router->pressing = false;
        router->blocked = false;
    }
}

void gesture_router_init(gesture_router_t *router)
{
    reset_router(router);
}

static bool started_in_top(const gesture_router_t *router,
                           const gesture_router_input_t *input)
{
    return router->origin.y >= 0 &&
           router->origin.y < input->top_edge_px;
}

static bool started_in_bottom(const gesture_router_t *router,
                              const gesture_router_input_t *input)
{
    return input->display_height > 0 && input->bottom_edge_px > 0 &&
           router->origin.y >=
               input->display_height - input->bottom_edge_px &&
           router->origin.y < input->display_height;
}

gesture_owner_t gesture_router_press(
    gesture_router_t *router, const gesture_router_input_t *input)
{
    if (router == NULL || input == NULL) {
        return GESTURE_OWNER_NONE;
    }
    reset_router(router);
    router->pressing = true;
    router->origin = input->origin;

    if (input->modal_capture) {
        router->owner = GESTURE_OWNER_MODAL;
    } else if (input->current_capture != GESTURE_OWNER_NONE) {
        router->owner = input->current_capture;
    } else if (input->sheet_control_hit || input->sheet_open) {
        router->owner = GESTURE_OWNER_SETTINGS_SHEET;
    } else if (input->drawer_open || input->transition_active ||
               input->delete_lock || input->preview_lock) {
        router->blocked = true;
    }
    return router->owner;
}

gesture_owner_t gesture_router_update(
    gesture_router_t *router, const gesture_router_input_t *input)
{
    if (router == NULL || input == NULL || !router->pressing ||
        router->blocked || router->owner != GESTURE_OWNER_NONE) {
        return router != NULL ? router->owner : GESTURE_OWNER_NONE;
    }

    const int32_t dx = input->point.x - router->origin.x;
    const int32_t dy = input->point.y - router->origin.y;
    const int32_t adx = abs(dx);
    const int32_t ady = abs(dy);
    if (adx < GESTURE_ROUTER_DIRECTION_LOCK_PX &&
        ady < GESTURE_ROUTER_DIRECTION_LOCK_PX) {
        return GESTURE_OWNER_NONE;
    }

    const bool horizontal = adx >= ady;
    if (!horizontal && dy > 0 && started_in_top(router, input)) {
        router->owner = GESTURE_OWNER_SETTINGS_SHEET;
    } else if (!horizontal && dy < 0 &&
               started_in_bottom(router, input)) {
        router->owner = GESTURE_OWNER_LAUNCHER;
    } else if (horizontal) {
        router->owner = GESTURE_OWNER_WALLPAPER;
    } else if (input->page_local) {
        router->owner = GESTURE_OWNER_PAGE;
    } else {
        router->blocked = true;
    }
    return router->owner;
}

gesture_owner_t gesture_router_release(gesture_router_t *router)
{
    if (router == NULL || !router->pressing) {
        return GESTURE_OWNER_NONE;
    }
    const gesture_owner_t owner = router->owner;
    reset_router(router);
    return owner;
}

void gesture_router_cancel(gesture_router_t *router)
{
    reset_router(router);
}

void gesture_router_press_lost(gesture_router_t *router)
{
    reset_router(router);
}

void gesture_router_indev_reset(gesture_router_t *router)
{
    reset_router(router);
}

gesture_owner_t gesture_router_owner(const gesture_router_t *router)
{
    return router != NULL ? router->owner : GESTURE_OWNER_NONE;
}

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
