#pragma once
#include "esp_err.h"
#include "lvgl.h"
esp_err_t esp_lv_adapter_set_dummy_draw(lv_display_t *,bool);
esp_err_t esp_lv_adapter_dummy_draw_blit(lv_display_t *,int,int,int,int,const void *,bool);
