#include "ui_menu_root.h"
#include "ui_icons.h"
#include "svc_settings.h"
#include <stdlib.h>

#define COPIES 3
#define ITEM_COUNT (COPIES * UI_MENU_COUNT)
#define SPACING 150
#define BALL_D 144

static lv_obj_t *s_root, *s_track, *s_ball, *s_title;
static lv_obj_t *s_icons[ITEM_COUNT], *s_dots[UI_MENU_COUNT];
static lv_timer_t *s_timer;
static void (*s_activate)(ui_menu_id_t);
static int s_physical;
/* 本次开机的逻辑选择，跨 Root/Home 控件重建保留，不写 NVS。 */
static int s_selected;
static int s_pending = -1;
static bool s_active, s_visible, s_internal, s_needs_lock, s_recovering;

static bool pointer_down(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) {
        if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) return true;
    }
    return false;
}

static void diameter(void *obj, int32_t value)
{
    lv_obj_set_size(obj, value, value);
    lv_obj_center(obj);
}

static void animate_ball(int32_t to, uint32_t ms, lv_anim_completed_cb_t done)
{
    lv_anim_delete(s_ball, NULL);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_ball);
    lv_anim_set_exec_cb(&a, diameter);
    lv_anim_set_values(&a, lv_obj_get_width(s_ball), to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}

void ui_menu_root_retranslate(void)
{
    if (!s_title) return;
    lv_i18n_key_t key = ui_menu_items[s_physical % UI_MENU_COUNT].title;
    lv_label_set_text(s_title, _(key));
    ui_i18n_tag(s_title, key, UI_FONT_ROLE_MENU_TITLE);
    ui_apply_font(s_title, UI_FONT_ROLE_MENU_TITLE);
}

static void update_icon_colors(void)
{
    int x = lv_obj_get_scroll_x(s_track);
    for (int i = 0; i < ITEM_COUNT; ++i) {
        int distance = abs(i * SPACING - x);
        /* 只有距离中心不足一个间距的两项参与渐变。
           不用逻辑选中索引判断方向，中途反向和循环归位也自然连续。 */
        uint8_t light = distance >= SPACING ? 255 : distance * 255 / SPACING;
        lv_color_t color = lv_color_make(light, light, light);
        if (!lv_color_eq(lv_obj_get_style_text_color(s_icons[i], 0), color))
            lv_obj_set_style_text_color(s_icons[i], color, 0);
    }
}

static void style_locked(void)
{
    update_icon_colors();
    for (int i = 0; i < UI_MENU_COUNT; ++i)
        lv_obj_set_style_bg_color(s_dots[i], i == s_physical % UI_MENU_COUNT ?
                                 lv_color_white() : lv_color_hex(0x55585b), 0);
    ui_menu_root_retranslate();
}

static void recovery_done(lv_anim_t *a)
{
    (void)a;
    s_recovering = false;
    int action = s_pending;
    s_pending = -1;
    /* Host 可能已开始纵向关闭；只在当前 Root 仍活跃时交付点击。 */
    if (s_root && s_active && s_visible && action >= 0 && s_activate)
        s_activate((ui_menu_id_t)action);
}

static void overshoot_done(lv_anim_t *a)
{
    (void)a;
    if (s_ball) animate_ball(BALL_D, 40, recovery_done);
}

static void shrink(void)
{
    s_pending = -1;
    s_recovering = false;
    s_needs_lock = true;
    update_icon_colors();
    animate_ball(BALL_D * 85 / 100, 100, NULL);
    lv_timer_resume(s_timer);
}

static void check_lock(lv_timer_t *timer)
{
    (void)timer;
    if (!s_active || !s_visible || pointer_down() || lv_obj_is_scrolling(s_track)) return;
    if (!s_needs_lock || s_recovering) {
        lv_timer_pause(s_timer);
        return;
    }
    int x = lv_obj_get_scroll_x(s_track);
    int index = (x + SPACING / 2) / SPACING;
    if (index < 0 || index >= ITEM_COUNT || abs(x - index * SPACING) > 1) return;
    s_physical = UI_MENU_COUNT + index % UI_MENU_COUNT;
    s_selected = index % UI_MENU_COUNT;
    /* 三副本只用于连续滚动。归位触发的 SCROLL 不得开启第二次反馈。 */
    s_internal = true;
    lv_obj_scroll_to_x(s_track, s_physical * SPACING, LV_ANIM_OFF);
    s_internal = false;
    s_needs_lock = false;
    s_recovering = true;
    style_locked();
    lv_timer_pause(s_timer);
    animate_ball(BALL_D * 104 / 100, 140, overshoot_done);
}

static void track_cb(lv_event_t *e)
{
    if (s_internal || !s_active || !s_visible) return;
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        shrink();
        break;
    case LV_EVENT_SCROLL_BEGIN:
        s_pending = -1;
        if (!s_needs_lock) shrink();
        break;
    case LV_EVENT_SCROLL:
        s_pending = -1;
        s_needs_lock = true;
        update_icon_colors();
        lv_timer_resume(s_timer);
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
    case LV_EVENT_SCROLL_END:
        lv_timer_resume(s_timer);
        break;
    default: break;
    }
}

static void item_cb(lv_event_t *e)
{
    if (!s_active || !s_visible || lv_obj_is_scrolling(s_track)) return;
    int index = (int)(intptr_t)lv_event_get_user_data(e);
    if (index == s_physical) {
        s_pending = s_physical % UI_MENU_COUNT;
        s_needs_lock = true;
        lv_timer_resume(s_timer);
    } else {
        shrink();
        int next = s_physical + (index > s_physical ? 1 : -1);
        lv_obj_scroll_to_x(s_track, next * SPACING, LV_ANIM_ON);
    }
}

esp_err_t ui_menu_root_create(lv_obj_t *parent, void (*activate)(ui_menu_id_t))
{
    s_activate = activate;
    s_root = lv_obj_create(parent);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(s_root);
    int width = lv_obj_get_width(s_root);
    s_ball = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_ball);
    lv_obj_set_size(s_ball, BALL_D, BALL_D);
    lv_obj_center(s_ball);
    lv_obj_set_style_radius(s_ball, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_ball, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_ball, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_ball, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_title = ui_label(s_root, "");
    lv_obj_set_width(s_title, width - 64);
    lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(s_title, LV_ALIGN_CENTER, 0, -123);

    s_track = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_track);
    lv_obj_set_size(s_track, width, 164);
    lv_obj_center(s_track);
    lv_obj_set_style_pad_left(s_track, (width - SPACING) / 2, 0);
    lv_obj_set_style_pad_right(s_track, (width - SPACING) / 2, 0);
    lv_obj_set_scroll_dir(s_track, LV_DIR_HOR);
    lv_obj_set_scroll_snap_x(s_track, LV_SCROLL_SNAP_CENTER);
    lv_obj_set_scrollbar_mode(s_track, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(s_track, LV_OBJ_FLAG_SCROLL_ONE);
    lv_obj_remove_flag(s_track, LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM);
    for (int i = 0; i < ITEM_COUNT; ++i) {
        lv_obj_t *item = lv_obj_create(s_track);
        lv_obj_remove_style_all(item);
        lv_obj_set_size(item, SPACING, 164);
        lv_obj_set_pos(item, i * SPACING, 0);
        lv_obj_remove_flag(item, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(item, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_event_cb(item, item_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_icons[i] = lv_label_create(item);
        lv_label_set_text(s_icons[i], ui_menu_items[i % UI_MENU_COUNT].icon);
        lv_obj_set_style_text_font(s_icons[i], &ui_font_iconfont96, 0);
        lv_obj_center(s_icons[i]);
    }
    for (int i = 0; i < UI_MENU_COUNT; ++i) {
        s_dots[i] = lv_obj_create(s_root);
        lv_obj_remove_style_all(s_dots[i]);
        lv_obj_set_size(s_dots[i], 10, 10);
        lv_obj_align(s_dots[i], LV_ALIGN_CENTER, (2 * i - UI_MENU_COUNT + 1) * 14, 144);
        lv_obj_set_style_radius(s_dots[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(s_dots[i], LV_OPA_COVER, 0);
        lv_obj_remove_flag(s_dots[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }
    s_timer = lv_timer_create(check_lock, 20, NULL);
    if (!s_timer) return ESP_ERR_NO_MEM;
    lv_timer_pause(s_timer);
    lv_obj_add_event_cb(s_track, track_cb, LV_EVENT_ALL, NULL);
    s_visible = true;
    s_physical = UI_MENU_COUNT + s_selected;
    ui_menu_root_set_active(false);
    return ESP_OK;
}

void ui_menu_root_set_active(bool active)
{
    s_active = active;
    if (!s_root || active) return;
    s_pending = -1;
    s_needs_lock = false;
    s_recovering = false;
    if (s_timer) lv_timer_pause(s_timer);
    lv_anim_delete(s_ball, NULL);
    diameter(s_ball, BALL_D);
    /* 中断横向动画时收敛到当前逻辑选择，不能停在半图标位置。 */
    s_internal = true;
    lv_obj_scroll_to_x(s_track, s_physical * SPACING, LV_ANIM_OFF);
    s_internal = false;
    style_locked();
}

void ui_menu_root_show(bool show)
{
    if (!s_root) return;
    s_visible = show;
    if (show) {
        const char *icon = svc_settings_transfer_get() == SVC_TRANSFER_USB ? UI_ICON_USB : UI_ICON_BLUETOOTH;
        for (int i = UI_MENU_TRANSFER; i < ITEM_COUNT; i += UI_MENU_COUNT)
            lv_label_set_text(s_icons[i], icon);
        lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    }
    else {
        ui_menu_root_set_active(false);
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_menu_root_reset(void)
{
    if (!s_root) return;
    ui_menu_root_set_active(false);
    s_physical = UI_MENU_COUNT;
    s_selected = 0;
    s_internal = true;
    lv_obj_scroll_to_x(s_track, s_physical * SPACING, LV_ANIM_OFF);
    s_internal = false;
    style_locked();
}

void ui_menu_root_destroy(void)
{
    s_active = false;
    s_visible = false;
    s_pending = -1;
    s_needs_lock = false;
    s_recovering = false;
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = NULL;
    if (s_ball) lv_anim_delete(s_ball, NULL);
    s_root = s_track = s_ball = s_title = NULL;
    for (int i = 0; i < ITEM_COUNT; ++i) s_icons[i] = NULL;
    for (int i = 0; i < UI_MENU_COUNT; ++i) s_dots[i] = NULL;
    s_activate = NULL;
}
