#pragma once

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

ui_gesture_t gesture_router_decode(lv_dir_t direction);
esp_err_t gesture_router_attach(lv_obj_t *object,
                                ui_gesture_handler_t handler,
                                void *context);

#ifdef __cplusplus
}
#endif
