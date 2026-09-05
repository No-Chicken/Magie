#pragma once
#include "ui_notify.h"
/* 仅从 LVGL 任务或持显示锁的上下文调用。 */
void ui_input_key(ui_notify_id_t key);
