#pragma once
#include "esp_err.h"
#include "lvgl.h"
#include "ui_menu_model.h"

typedef struct {
    esp_err_t (*build)(lv_obj_t *);
    void (*destroy)(void);
    void (*notify)(int, const void *);
    bool busy;
} ui_menu_view_t;

/* 全部接口在 LVGL 任务或 display lock 下调用。只有活动 View 保留 widget。 */
esp_err_t ui_menu_host_create(lv_obj_t *parent, void (*home_cb)(void));
void ui_menu_host_destroy(void);
void ui_menu_host_reset(void);
void ui_menu_host_set_active(bool active);
esp_err_t ui_menu_host_push(const ui_menu_view_t *view);
void ui_menu_host_pop(void);
void ui_menu_host_notify(int id, const void *data);
bool ui_menu_host_busy(void);
bool ui_menu_host_active(void);
