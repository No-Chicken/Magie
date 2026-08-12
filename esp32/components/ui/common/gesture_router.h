#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_GESTURE_NONE = 0,
    UI_GESTURE_LEFT,
    UI_GESTURE_RIGHT,
    UI_GESTURE_UP,
    UI_GESTURE_DOWN,
} ui_gesture_t;

typedef void (*ui_gesture_handler_t)(ui_gesture_t gesture, void *context);

#define GESTURE_ROUTER_DIRECTION_LOCK_PX 12

typedef enum {
    GESTURE_OWNER_NONE = 0,
    GESTURE_OWNER_MODAL,
    GESTURE_OWNER_SETTINGS_SHEET,
    GESTURE_OWNER_LAUNCHER,
    GESTURE_OWNER_WALLPAPER,
    GESTURE_OWNER_PAGE,
} gesture_owner_t;

typedef struct {
    lv_point_t origin;
    lv_point_t point;
    int32_t display_width;
    int32_t display_height;
    int32_t top_edge_px;
    int32_t bottom_edge_px;
    gesture_owner_t current_capture;
    bool modal_capture;
    bool sheet_control_hit;
    bool sheet_open;
    bool drawer_open;
    bool transition_active;
    bool delete_lock;
    bool preview_lock;
    bool page_local;
} gesture_router_input_t;

typedef struct {
    gesture_owner_t owner;
    lv_point_t origin;
    bool pressing;
    bool blocked;
} gesture_router_t;

void gesture_router_init(gesture_router_t *router);
gesture_owner_t gesture_router_press(
    gesture_router_t *router, const gesture_router_input_t *input);
gesture_owner_t gesture_router_update(
    gesture_router_t *router, const gesture_router_input_t *input);
gesture_owner_t gesture_router_release(gesture_router_t *router);
void gesture_router_cancel(gesture_router_t *router);
void gesture_router_press_lost(gesture_router_t *router);
void gesture_router_indev_reset(gesture_router_t *router);
gesture_owner_t gesture_router_owner(const gesture_router_t *router);

ui_gesture_t gesture_router_decode(lv_dir_t direction);
esp_err_t gesture_router_attach(lv_obj_t *object,
                                ui_gesture_handler_t handler,
                                void *context);

#ifdef __cplusplus
}
#endif
