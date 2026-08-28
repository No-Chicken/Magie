#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "app_bridge.h"
#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    app_id_t app_id;
    const char *display_name;
    const lv_lib_pm_page_t *page;
    bool (*render_launcher_icon)(lv_obj_t *parent);
    void (*on_state)(const app_ui_msg_t *message);
    void (*activate)(void);
    void (*deactivate)(void);
} ui_app_descriptor_t;

void app_registry_init(void);
esp_err_t app_registry_register(const ui_app_descriptor_t *descriptor);
size_t app_registry_count(void);
const ui_app_descriptor_t *app_registry_at(size_t index);
const ui_app_descriptor_t *app_registry_find(app_id_t app_id);
bool app_registry_route_state(const app_ui_msg_t *message);

#ifdef __cplusplus
}
#endif
