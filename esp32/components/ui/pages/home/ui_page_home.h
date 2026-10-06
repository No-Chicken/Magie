/*
 * ui_page_home —— 主页：全屏壁纸 + 顶部下拉设置栏。
 *
 * 职责只有两件：壁纸左右轮播，以及把 lv_lib_sheet 抽屉和
 * ui_page_home_panel 面板装到一起。抽屉怎么跟手在 common/lv_lib_sheet.*，
 * 面板里有什么控件在 pages/ui_page_home_panel.*。
 *
 * 壁纸张数不设上限（能显示目录里全部的静态图），解码走 ui_wallpaper 的滑动窗口
 * 缓存 —— 相邻切换零解码，内存预算固定 1.27 MB。见 common/ui_wallpaper.h。
 */
#pragma once

#include <stdint.h>

#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_lib_pm_page_t ui_page_home;

/* 快捷入口已点击、接收 View 尚在展开；此时也不能被充电页抢占。 */
bool ui_page_home_transfer_pending(void);
bool ui_page_home_is_locked(void);
/* LVGL 任务中关闭抽屉并锁定；动画未停稳时返回 false，调用方下轮重试。 */
bool ui_page_home_lock(void);
/* Reopen the app hall inside the same vertical drawer after a guest exits. */
void ui_page_home_open_app_hall(void);
#if CONFIG_TINYRT_TEST_CONSOLE
void ui_page_home_test_transfer(int action);
void ui_page_home_test_menu(void);
#endif

/**
 * @brief 当前显示的是第几张壁纸（从 0 数，只数 ASSET_KIND_IMAGE）。
 *
 * 给删除入口用：用户要删的是「眼前这张」，而 svc_assets_delete_nth_of_kind()
 * 要的正是这个编号。不在首页上时返回值无意义。
 */
uint16_t ui_page_home_wallpaper_index(void);

/**
 * @brief 删掉当前显示的这张壁纸，并把页面切到剩下的某一张。
 *
 * 这是给删除入口调的**唯一**接口 —— 直接调 svc_assets_delete_nth_of_kind() 会
 * 留下一个指向已删素材的 lv_image（缓存按编号索引，删掉中间一张会让后面所有编号
 * 前移），表现是「删了 A，屏幕上却变成了 B 的旧内容」。这个函数负责那次重建。
 *
 * 入口本身（双击？长按？）还没定，所以这里只提供能力。删到一张不剩时页面退化成
 * 纯色底，和出厂空盘一样。
 *
 * 必须在 LVGL 任务里调（它会重建 widget）。从 LVGL 回调里调是安全的；从别处调
 * 要先 bsp_display_lock()。
 *
 * @return ESP_OK；ESP_ERR_INVALID_STATE 不在首页上，或正在收素材；
 *         ESP_ERR_NOT_FOUND 当前没有壁纸可删
 */
esp_err_t ui_page_home_delete_current_wallpaper(void);

#ifdef __cplusplus
}
#endif
