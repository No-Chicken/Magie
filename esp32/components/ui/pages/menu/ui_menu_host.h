#pragma once
#include "esp_err.h"
#include "lvgl.h"
#include "ui_menu_model.h"

typedef struct {
    esp_err_t (*build)(lv_obj_t *);
    void (*destroy)(void);
    void (*notify)(int, const void *);
    bool busy;
    bool block_swipe;
} ui_menu_view_t;

/* 全部接口在 LVGL 任务或 display lock 下调用。只有活动 View 保留 widget。 */
esp_err_t ui_menu_host_create(lv_obj_t *parent, void (*home_cb)(void));
void ui_menu_host_destroy(void);
void ui_menu_host_reset(void);
void ui_menu_host_set_active(bool active);
esp_err_t ui_menu_host_push(const ui_menu_view_t *view);
void ui_menu_host_pop(void);
void ui_menu_host_go_home(void);
/* 上滑返回 Launcher 根并清整个子 App/editor 栈；不收回 Sheet。
 * busy/block_swipe 视图拒绝退出。KEY Back 仍通过 back() 逐层 pop。
 * 从 widget 事件中调用须异步执行，避免删除正在分发事件的 target。 */
bool ui_menu_host_return_to_launcher(void);
/* Home 装配手势策略；全局 destroy 不回调，避免修改旧 screen。 */
void ui_menu_host_set_swipe_cb(void (*cb)(bool enabled));
void ui_menu_host_notify(int id, const void *data);
bool ui_menu_host_busy(void);
bool ui_menu_host_active(void);
/* 子页优先返回；true 表示本次按键已消费，调用者不能再收起抽屉。 */
bool ui_menu_host_back(void);
