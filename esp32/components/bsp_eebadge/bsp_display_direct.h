/* 仅供 BSP 内部使用；direct 状态由持有显示锁的调用方管理。 */
#pragma once
#include <stdatomic.h>
#include "bsp_display.h"
#include "freertos/FreeRTOS.h"
#define BSP_LCD_TEAR_TE_SYNC (0)
extern lv_display_t *s_bsp_display;
extern atomic_bool s_direct_mode,s_direct_last;
extern TaskHandle_t s_direct_task;
