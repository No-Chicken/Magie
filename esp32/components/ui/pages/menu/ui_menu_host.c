#include "ui_menu_host.h"
#include "ui_menu_root.h"
#include "views/ui_menu_views.h"
#include "views/ui_menu_apps.h"
#include "ui_notify.h"
#include "esp_log.h"

static const char *TAG = "ui_menu_host";
#define STACK_CAPACITY 4
static lv_obj_t *s_host;
static lv_obj_t *s_child;
static const ui_menu_view_t *s_stack[STACK_CAPACITY];
static unsigned s_depth;
static bool s_active;
static void (*s_home_cb)(void);
static void (*s_swipe_cb)(bool);
static lv_obj_t *s_handle;

static const ui_menu_view_t *current(void)
{
    return s_depth ? s_stack[s_depth - 1] : NULL;
}

static void update_swipe(void)
{
    bool blocked = current() && current()->block_swipe;
    if (s_handle) {
        if (blocked) lv_obj_add_flag(s_handle, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(s_handle, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_swipe_cb) s_swipe_cb(!blocked);
}

void ui_menu_host_set_swipe_cb(void (*cb)(bool enabled))
{
    s_swipe_cb = cb;
    update_swipe();
}

void ui_menu_host_go_home(void)
{
    if (s_active && s_home_cb) s_home_cb();
}

/* 只在局部导航时删 child；全局 destroy 时 widget 必须留给 screen 动画。 */
static void unmount(bool delete_widgets)
{
    const ui_menu_view_t *view = current();
    if (view && view->destroy) view->destroy();
    if (delete_widgets && s_child) lv_obj_delete(s_child);
    s_child = NULL;
}

static esp_err_t mount(const ui_menu_view_t *view)
{
    s_child = lv_obj_create(s_host);
    lv_obj_remove_style_all(s_child);
    lv_obj_set_size(s_child, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_child, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    esp_err_t err = view->build(s_child);
    if (err != ESP_OK) {
        if (view->destroy) view->destroy();
        lv_obj_delete(s_child);
        s_child = NULL;
    }
    return err;
}

static void activate(ui_menu_id_t id)
{
    if (!s_active || s_depth) return;
    switch (id) {
    case UI_MENU_HOME: if (s_home_cb) s_home_cb(); break;
    case UI_MENU_SETTINGS: ui_menu_host_push(&ui_menu_settings_view); break;
    case UI_MENU_GAMES: ui_menu_host_push(&ui_menu_games_view); break;
    case UI_MENU_WEATHER: ui_menu_host_push(&ui_menu_weather_view); break;
    case UI_MENU_POMODORO: ui_menu_host_push(&ui_menu_pomodoro_view); break;
    case UI_MENU_CODEX_USAGE: ui_menu_host_push(&ui_menu_codex_usage_view); break;
    case UI_MENU_TRANSFER: ui_menu_host_push(&ui_menu_transfer_view); break;
    default: break;
    }
}

esp_err_t ui_menu_host_create(lv_obj_t *parent, void (*home_cb)(void))
{
    if (!parent || s_host) return ESP_ERR_INVALID_STATE;
    s_home_cb = home_cb;
    s_host = lv_obj_create(parent);
    lv_obj_remove_style_all(s_host);
    lv_obj_set_size(s_host, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_host, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_host, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_host, LV_OPA_COVER, 0);
    if (ui_menu_root_create(s_host, activate) != ESP_OK) {
        ui_menu_host_destroy();
        return ESP_ERR_NO_MEM;
    }
    /* 热区放在 child 之后的固定前景层；子页每次 mount 后移到它下面。 */
    lv_obj_t *handle = lv_obj_create(s_host);
    s_handle = handle;
    lv_obj_remove_style_all(handle);
    lv_obj_set_size(handle, 120, 64);
    lv_obj_align(handle, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_remove_flag(handle, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *line = lv_obj_create(handle);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, 64, 6);
    lv_obj_align(line, LV_ALIGN_TOP_MID, 0, 24);
    lv_obj_set_style_radius(line, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(line, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return ESP_OK;
}

esp_err_t ui_menu_host_push(const ui_menu_view_t *view)
{
    if (!s_host || !s_active || !view || !view->build) return ESP_ERR_INVALID_STATE;
    if (s_depth == STACK_CAPACITY) return ESP_ERR_NO_MEM;
    unmount(true);
    ui_menu_root_show(false);
    esp_err_t err = mount(view);
    if (err != ESP_OK) {
        /* 构建失败统一回根，不留下已卸载页面的半截历史。 */
        s_depth = 0;
        update_swipe();
        ui_menu_root_show(true);
        ui_menu_root_set_active(s_active);
        ESP_LOGE(TAG, "view build failed: %s", esp_err_to_name(err));
        return err;
    }
    s_stack[s_depth++] = view;
    update_swipe();
    lv_obj_move_to_index(s_child, 1); /* Root=0, Child=1, Handle=2 */
    return ESP_OK;
}

void ui_menu_host_pop(void)
{
    if (!s_host || !s_depth) return;
    unmount(true);
    s_stack[--s_depth] = NULL;
    if (s_depth && mount(current()) == ESP_OK) {
        update_swipe();
        lv_obj_move_to_index(s_child, 1);
        return;
    }
    s_depth = 0;
    update_swipe();
    ui_menu_root_show(true);
    ui_menu_root_set_active(s_active);
}

void ui_menu_host_reset(void)
{
    if (!s_host) return;
    /* 清子页和待执行动作，不清用户的菜单选择。 */
    ui_menu_root_set_active(false);
    unmount(true);
    s_depth = 0;
    for (unsigned i = 0; i < STACK_CAPACITY; ++i) s_stack[i] = NULL;
    update_swipe();
    ui_menu_root_show(true);
    ui_menu_root_set_active(s_active);
}

void ui_menu_host_destroy(void)
{
    s_active = false;
    unmount(false);
    ui_menu_root_destroy();
    s_depth = 0;
    for (unsigned i = 0; i < STACK_CAPACITY; ++i) s_stack[i] = NULL;
    s_host = NULL;
    s_home_cb = NULL;
    s_handle = NULL;
    s_swipe_cb = NULL;
}

void ui_menu_host_set_active(bool active)
{
    s_active = active && s_host;
    ui_menu_root_set_active(s_active && s_depth == 0);
}

bool ui_menu_host_active(void) { return s_active; }
bool ui_menu_host_busy(void) { return current() && current()->busy; }

bool ui_menu_host_back(void)
{
    if (!s_active || !s_depth) return false;
    /* 忙碌视图自行决定能否取消，不能绕过它直接销毁资源。 */
    if (current()->busy) {
        if (current()->notify) current()->notify(UI_NOTIFY_KEY_SHORT, NULL);
    } else ui_menu_host_pop();
    return true;
}

void ui_menu_host_notify(int id, const void *data)
{
    if (!s_host) return;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        ui_retranslate(s_host);
        ui_menu_root_retranslate();
    }
    const ui_menu_view_t *view = current();
    if (view && view->notify) view->notify(id, data);
}
