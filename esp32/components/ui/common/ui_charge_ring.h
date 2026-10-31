/*
 * ui_charge_ring —— 屏幕边缘的电量环。
 *
 * 环从底部向两侧对称展开，长度表示电量，颜色和面板电池图标共用三档。这里提供
 * 环本身的绘制（充电展示页复用），以及插线时播放一次、不跳页的叠加层。
 *
 * 叠加层建在 lv_layer_top() 上，触摸穿透到下面的页面，播完删除，不留常驻对象。
 * 所有函数都必须在 LVGL 上下文调用。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_CHARGE_RING_GLOWS (3)
#define UI_CHARGE_RING_FULL_DEG (180)

typedef struct {
    lv_obj_t *glow[UI_CHARGE_RING_GLOWS];
    lv_obj_t *core;
    lv_obj_t *pulse[2];
} ui_charge_ring_t;

/** 电量对应的环色（0xRRGGBB）。percent < 0 按 0 处理。 */
uint32_t ui_charge_ring_color(int32_t percent);

/** 电量对应的单侧展开角度：最短 10°，保证低电量也看得见。 */
int32_t ui_charge_ring_half_deg(int32_t percent);

/** 在 parent 上建一个环；对象随 parent 一起销毁。 */
void ui_charge_ring_create(ui_charge_ring_t *ring, lv_obj_t *parent);

/** 设置长度和颜色。core_opa 是核心环不透明度，glow_opa 再乘到三层光晕上。 */
void ui_charge_ring_set(const ui_charge_ring_t *ring, int32_t half_deg, uint32_t color,
                        lv_opa_t core_opa, lv_opa_t glow_opa);

/** 设置两侧脉冲亮段，角度从底部算起；opa 为 0 时隐藏。 */
void ui_charge_ring_set_pulse(const ui_charge_ring_t *ring, int32_t from_deg, int32_t to_deg,
                              uint32_t color, lv_opa_t opa);

/** 脉冲走完一程的位置：head 是亮段前端的角度，opa 两头淡。progress 为 0..1024。 */
void ui_charge_ring_pulse_at(const ui_charge_ring_t *ring, int32_t half_deg, uint32_t color,
                             int32_t progress);

/** 插线时播一次。locked 时刷新率很低，只淡入静态环，不扫开。percent < 0 不播。 */
void ui_charge_ring_play(int32_t percent, bool locked);

/** 充满时播一次：两端在顶部合拢。 */
void ui_charge_ring_play_full(void);

/** 拔线：200 ms 内淡出。没有在播时无操作。 */
void ui_charge_ring_dismiss(void);

/** 立刻删除叠加层。子应用要接管屏幕或进入展示页时调用。 */
void ui_charge_ring_stop(void);

bool ui_charge_ring_active(void);

#ifdef __cplusplus
}
#endif
