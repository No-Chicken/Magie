#pragma once
#include "esp_err.h"
#include "ui_menu_model.h"
esp_err_t ui_menu_root_create(lv_obj_t *parent, void (*activate)(ui_menu_id_t));
void ui_menu_root_destroy(void);
void ui_menu_root_reset(void);
void ui_menu_root_set_active(bool active);
void ui_menu_root_show(bool show);
void ui_menu_root_retranslate(void);
