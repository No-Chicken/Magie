/*
 * 显示栈：CO5300 AMOLED 走 QSPI，加 LVGL adapter 和电容触摸。
 *
 * 这是唯一一个「起来了之后还要拿锁」的外设：LVGL 不是线程安全的，而面板刷新和本 BSP 的
 * 其它写操作（比如亮度）共用同一条 QSPI 总线。
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 显示旋转，取值与 CO5300 用的面板 MADCTL 对应。 */
typedef enum {
    BSP_DISPLAY_ROTATE_0   = 0,
    BSP_DISPLAY_ROTATE_90  = 1,
    BSP_DISPLAY_ROTATE_180 = 2,
    BSP_DISPLAY_ROTATE_270 = 3,
} bsp_display_rotation_t;

/**
 * @brief 初始化整个显示栈并启动 LVGL。
 *
 * 拉起 QSPI、CO5300 面板、CST9217 触摸和 LVGL adapter 任务。
 * @return LVGL display 句柄，失败返回 NULL。
 */
lv_display_t *bsp_display_start(void);

/**
 * @brief 在自己的任务里碰任何 LVGL API 之前，先拿这把 LVGL 互斥锁。
 * @param timeout_ms  等待超时（ms），-1 表示无限等。
 */
esp_err_t bsp_display_lock(uint32_t timeout_ms);

/** @brief 释放 bsp_display_lock() 拿到的 LVGL 互斥锁。 */
void bsp_display_unlock(void);

/* UI 持有显示锁时调用。适配器仲裁 LVGL 与独占条带送屏。
 * blit 同步等待 DMA 完成，源缓冲可在返回后复用；全宽且 y/rows 偶数。 */
esp_err_t bsp_display_direct_begin(lv_display_t *display);
void bsp_display_direct_enabled_set(bool enabled);
bool bsp_display_direct_enabled_get(void);
bool bsp_display_direct_active_get(void);
esp_err_t bsp_display_direct_end(lv_display_t *display);
bool bsp_display_direct_buffer_supported(const void *pixels);
esp_err_t bsp_display_direct_blit(lv_display_t *display,int y,int rows,
                                  const void *pixels,bool last);

/**
 * @brief 设置面板亮度（CO5300 命令 0x51）。
 * @param brightness_percent  0..100
 */
esp_err_t bsp_display_brightness_set(int brightness_percent);

/** @brief 取最后一次设置的亮度百分比（0..100），未就绪返回 -1。 */
int bsp_display_brightness_get(void);

/** @brief 设置显示旋转（写 CO5300 MADCTL）。 */
esp_err_t bsp_display_rotation_set(bsp_display_rotation_t rotation);

#ifdef __cplusplus
}
#endif
