/* 仅供 BSP 内部使用；direct 状态由持有显示锁的调用方管理。 */
#pragma once
#include <stdatomic.h>
#include "bsp_display.h"
#include "freertos/FreeRTOS.h"
#define BSP_LCD_TEAR_TE_SYNC (0)
extern lv_display_t *bsp_display_handle;
extern atomic_bool bsp_display_direct_mode,bsp_display_direct_last;
extern TaskHandle_t bsp_display_direct_task;
