#include "ui_menu_views.h"
#include "ui_transfer_state.h"
#include "svc_apps.h"
#include "svc_power.h"
#include "ui_modal.h"
#include "ui_icons.h"
#include "ui_notify.h"
#include "ui_transfer_layout.h"
#include "lv_lib_animation.h"
#include "esp_timer.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define UPDATE_MIN_BATTERY_PERCENT 15
static lv_obj_t *s_battery_warning, *s_battery_hint;

#define SUCCESS_COLOR 0x00A870
#define FAILURE_COLOR 0xCD4746
#define CANCEL_COLOR 0x70362C
#define ACTION_DELAY_US 5000000
static bool s_firmware;
static lv_obj_t *s_pair_button;
static lv_obj_t *s_icon, *s_state, *s_bar, *s_percent, *s_detail;
static lv_obj_t *s_action;
static lv_color_t s_action_blue;
static ui_transfer_status_t s_status;
static int64_t s_deadline;
static bool s_action_done;
static lv_timer_t *s_poll, *s_motion;
static int64_t s_session;
static esp_err_t s_enable_error;
static int s_drawn_state = -1, s_drawn_percent = -1;
static bool s_drawn_bonded, s_drawn_authenticated;
static esp_err_t s_drawn_error;
static bool s_drawn_firmware, s_drawn_total_known;
static uint32_t s_drawn_passkey;
static int s_angle;
static const char *s_target_icon;
static uint32_t s_target_color;
static bool s_target_searching;
static enum { ICON_IDLE, ICON_FADING_OUT, ICON_FADING_IN } s_icon_phase;

static void apply_icon_target(void)
{
    lv_label_set_text(s_icon, s_target_icon);
    lv_obj_set_style_text_color(s_icon, lv_color_hex(s_target_color), 0);
    s_angle = 0;
    lv_obj_align(s_icon, LV_ALIGN_TOP_MID, 0, 86);
    if (s_target_searching) lv_timer_resume(s_motion);
}

static void fade_in_done(lv_anim_t *a)
{
    (void)a;
    s_icon_phase = ICON_IDLE;
}

static void fade_out_done(lv_anim_t *a)
{
    (void)a;
    /* 全透明时才换字形/颜色和归位；淡出期间只保留最新目标。 */
    apply_icon_target();
    s_icon_phase = ICON_FADING_IN;
    if (!lv_lib_anim_fade_to(s_icon, LV_OPA_COVER, 140, fade_in_done, NULL)) {
        lv_obj_set_style_opa(s_icon, LV_OPA_COVER, 0);
        s_icon_phase = ICON_IDLE;
    }
}

static void update_icon(const char *icon, uint32_t color, bool searching)
{
    if (s_target_icon && !strcmp(icon, s_target_icon) &&
        color == s_target_color && searching == s_target_searching) return;
    bool first = s_target_icon == NULL;
    bool same_appearance = !first && !strcmp(icon, s_target_icon) && color == s_target_color;
    s_target_icon = icon;
    s_target_color = color;
    s_target_searching = searching;
    lv_timer_pause(s_motion);
    if (first || same_appearance) {
        /* 同一个放大镜只切换运动状态；连接/断开直接归位，保持完全不透明。 */
        lv_lib_anim_fade_cancel(s_icon);
        s_icon_phase = ICON_IDLE;
        lv_obj_set_style_opa(s_icon, LV_OPA_COVER, 0);
        apply_icon_target();
        return;
    }
    if (s_icon_phase == ICON_FADING_OUT) return;
    s_icon_phase = ICON_FADING_OUT;
    if (!lv_lib_anim_fade_to(s_icon, LV_OPA_TRANSP, 100, fade_out_done, NULL)) {
        apply_icon_target();
        lv_obj_set_style_opa(s_icon, LV_OPA_COVER, 0);
        s_icon_phase = ICON_IDLE;
    }
}

static void complete_action(void)
{
    if (s_action_done || !ui_menu_host_active()) return;
    s_action_done = true;
    if (s_status.firmware) {
        esp_err_t err = svc_ota_reboot();
        if (err != ESP_OK) s_enable_error = err;
    } else ui_menu_host_go_home();
}

static void update_action(ui_transfer_status_t st)
{
    bool success = st.state == UI_TRANSFER_SUCCESS;
    bool countdown = success;
    if (!countdown || s_status.state != st.state ||
        st.started_us != s_status.started_us || st.firmware != s_status.firmware) {
        s_deadline = countdown ? esp_timer_get_time() + ACTION_DELAY_US : 0;
        s_action_done = false;
    }
    s_status = st;
    lv_obj_set_style_bg_color(s_action, success ? s_action_blue : lv_color_hex(CANCEL_COLOR), 0);
    lv_obj_set_style_text_color(s_action, lv_color_white(), 0);
    lv_obj_t *label = lv_obj_get_child(s_action, 0);
    lv_i18n_key_t key = !success ? LV_I18N_TRANSFER_CANCEL :
                        st.firmware ? LV_I18N_TRANSFER_REBOOT : LV_I18N_BACK;
    /* 动态文案由本页翻译；避免 Home 全屏重译用静态 key 覆盖倒计时。 */
    lv_obj_set_user_data(label, NULL);
    ui_apply_font(label, UI_FONT_ROLE_BODY);
    if (countdown) {
        int64_t remaining = s_deadline - esp_timer_get_time();
        int seconds = remaining > 0 ? (int)((remaining + 999999) / 1000000) : 0;
        lv_label_set_text_fmt(label, "%s(%ds)", _(key), seconds);
        if (!seconds) complete_action();
    } else lv_label_set_text(label, _(key));
}

static void orbit_cb(lv_timer_t *t)
{
    (void)t;
    s_angle = (s_angle + 12) % 360;
    int x = lv_trigo_cos(s_angle) * 10 / 32767;
    int y = lv_trigo_sin(s_angle) * 10 / 32767;
    lv_obj_align(s_icon, LV_ALIGN_TOP_MID, x, 86 + y);
}

static void draw(ui_transfer_status_t st)
{
    svc_apps_connection_t connection={0};
    svc_apps_connection_get(&connection);
    int percent = st.total ? (int)((uint64_t)st.received * 100 / st.total) : 0;
    if (percent > 100) percent = 100;
    if (st.state == UI_TRANSFER_SUCCESS) percent = 100;
    if ((int)st.state == s_drawn_state && percent == s_drawn_percent &&
        st.err == s_drawn_error && st.firmware == s_drawn_firmware &&
        (st.total != 0) == s_drawn_total_known &&
        connection.bonded==s_drawn_bonded && connection.authenticated==s_drawn_authenticated &&
        st.passkey == s_drawn_passkey) return;
    s_drawn_state = st.state;
    s_drawn_percent = percent;
    s_drawn_error = st.err;
    s_drawn_firmware = st.firmware;
    s_drawn_total_known = st.total != 0;
    s_drawn_bonded=connection.bonded;s_drawn_authenticated=connection.authenticated;
    s_drawn_passkey = st.passkey;
    const char *icon = UI_ICON_SEARCH;
    lv_i18n_key_t text = s_firmware?LV_I18N_WAIT_FIRMWARE:LV_I18N_WAIT_IMAGES;
    uint32_t color = 0xFFFFFF;
    bool waiting = st.state == UI_TRANSFER_WAITING || st.state == UI_TRANSFER_CONNECTED ||
                   st.state == UI_TRANSFER_PAIRING;
    switch (st.state) {
    case UI_TRANSFER_CONNECTED: break;
    case UI_TRANSFER_PAIRING: text = LV_I18N_APPS_PAIR_CODE; break;
    case UI_TRANSFER_RECEIVING:
        icon = st.firmware ? UI_ICON_UPGRADE : UI_ICON_TRANSFER;
        text = st.firmware ? LV_I18N_TRANSFER_FIRMWARE : LV_I18N_TRANSFER_ASSET;
        break;
    case UI_TRANSFER_SUCCESS:
        icon = UI_ICON_SUCCESS;
        text = s_firmware?LV_I18N_DONE_FIRMWARE:LV_I18N_DONE_IMAGES;
        color = SUCCESS_COLOR;
        break;
    case UI_TRANSFER_FAILED:
        icon = UI_ICON_FAILURE;
        text = LV_I18N_TRANSFER_FAILED;
        color = FAILURE_COLOR;
        break;
    default: break;
    }
    update_icon(icon, color, st.state == UI_TRANSFER_WAITING);
    lv_label_set_text(s_state, _(text));
    ui_i18n_tag(s_state, text, UI_FONT_ROLE_BODY);
    ui_apply_font(s_state, UI_FONT_ROLE_BODY);
    ui_transfer_pairing_layout(s_state,s_percent,s_detail,st.state == UI_TRANSFER_PAIRING);
    if (waiting || st.state == UI_TRANSFER_FAILED) {
        lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_percent, LV_OBJ_FLAG_HIDDEN);
        if (st.state == UI_TRANSFER_PAIRING) {
            lv_obj_remove_flag(s_percent, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text_fmt(s_percent, "%06" PRIu32, st.passkey);
            lv_obj_set_style_text_font(s_percent,&ui_font_pairing64,0);
        }
    } else {
        lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_percent, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(s_bar, lv_color_hex(color), LV_PART_INDICATOR);
        lv_bar_set_value(s_bar, percent, LV_ANIM_OFF);
        if (!st.total && st.state == UI_TRANSFER_RECEIVING)
            lv_label_set_text(s_percent, _(LV_I18N_TRANSFER_UNKNOWN));
        else lv_label_set_text_fmt(s_percent, "%d%%", percent);
        ui_apply_font(s_percent, UI_FONT_ROLE_BODY);
    }
    if (st.state == UI_TRANSFER_FAILED)
        lv_label_set_text_fmt(s_detail, "err 0x%x", (unsigned)st.err);
    else if (st.state == UI_TRANSFER_PAIRING)
        lv_label_set_text(s_detail, _(LV_I18N_APPS_CODE_HINT));
    else if(waiting) {
        lv_label_set_text(s_detail,_(connection.authenticated?LV_I18N_RECEIVE_CONNECTED:
            connection.bonded?LV_I18N_RECEIVE_BOUND:LV_I18N_RECEIVE_UNBOUND));
        lv_label_set_text(lv_obj_get_child(s_pair_button,0),_(LV_I18N_PAIR_TITLE));
    } else lv_label_set_text(s_detail,"");
    /* 只在未配对时引导去配对；解除配对只放在设置里，等待页不提供。 */
    bool unpaired=!connection.bonded && !connection.authenticated;
    bool pair=(waiting && st.state!=UI_TRANSFER_PAIRING && unpaired) || st.state==UI_TRANSFER_FAILED;
    if(st.state==UI_TRANSFER_FAILED) lv_label_set_text(lv_obj_get_child(s_pair_button,0),_(LV_I18N_TRANSFER_RETRY));
    if(pair) lv_obj_remove_flag(s_pair_button,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_pair_button,LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(s_action,LV_ALIGN_BOTTOM_MID,pair?-78:0,-64);
    /* 等待态无论一个还是两个按钮，说明文字位置一致，不贴着按钮。 */
    if(pair || (waiting && st.state!=UI_TRANSFER_PAIRING)) lv_obj_align(s_detail,LV_ALIGN_TOP_MID,0,282);
    ui_apply_font(s_detail, UI_FONT_ROLE_CAPTION);
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    svc_ota_status_t ota = {0};
    svc_assets_status_t asset = {0};
    esp_err_t err = svc_ota_status_get(&ota);
    if (err == ESP_OK) {
        if (!s_firmware) err = svc_assets_status_get(&asset);
    }
    ui_transfer_status_t st = ui_transfer_select(s_session,
        s_enable_error != ESP_OK ? s_enable_error : err, &ota, &asset);
    st.firmware=s_firmware;
    draw(st);
    /* 不放进 draw 的缓存分支：百分比不变时倒计时也必须刷新。 */
    update_action(st);
}

static void cancel_cb(lv_event_t *e)
{
    if (!ui_menu_host_active() || lv_event_get_target(e) != s_action) return;
    poll_cb(NULL); /* 点击时重新确认是否有更新的传输，不能执行旧成功动作。 */
    if (!s_action || lv_event_get_target(e) != s_action) return;
    if (s_status.state == UI_TRANSFER_SUCCESS) complete_action();
    else {
        /* 确认服务停止成功后才能销毁本页。 */
        esp_err_t err = svc_ota_disable();
        if (err == ESP_OK) ui_menu_host_pop();
        else { s_enable_error = err; poll_cb(NULL); }
    }
}

static void pair_deferred(void *unused)
{
    (void)unused;
    esp_err_t err=s_status.state==UI_TRANSFER_FAILED?svc_ota_disable():svc_ota_close_idle();
    if(err!=ESP_OK) return;
    if(s_status.state==UI_TRANSFER_FAILED) {
        s_session=esp_timer_get_time();s_enable_error=svc_ota_enable(s_firmware);poll_cb(NULL);return;
    }
    ui_menu_host_pop();
    ui_menu_host_push(&ui_menu_settings_view);
    ui_menu_host_push(&ui_menu_pairing_view);
}
static void pair_click(lv_event_t *e)
{ (void)e;lv_async_call(pair_deferred,NULL); }

static void battery_back_deferred(void *unused)
{
    (void)unused;
    if (s_battery_warning && ui_menu_host_active()) ui_menu_host_pop();
}

static void battery_back(lv_event_t *event)
{
    (void)event;
    lv_async_call(battery_back_deferred, NULL);
}

static void battery_hint_refresh(void)
{
    ui_apply_font(s_battery_hint, UI_FONT_ROLE_CAPTION);
    lv_label_set_text_fmt(s_battery_hint, _(LV_I18N_UPDATE_LOW_BATTERY_HINT),
                          (unsigned)UPDATE_MIN_BATTERY_PERCENT);
}

static esp_err_t battery_warning_build(lv_obj_t *parent, int percent)
{
    char value[16];
    snprintf(value, sizeof(value), "%d%%", percent);
    ui_modal_t w = ui_modal_settings_confirm_create(parent,
        LV_I18N_UPDATE_LOW_BATTERY_TITLE, value, LV_I18N_UPDATE_LOW_BATTERY_HINT,
        LV_I18N_BACK, battery_back, NULL, NULL);
    s_battery_warning = w.root;
    s_battery_hint = w.detail;
    /* 动态格式化阈值，不由全屏重译覆盖为原始占位符。 */
    lv_obj_set_user_data(s_battery_hint, NULL);
    lv_obj_add_flag(w.cancel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(w.primary, LV_ALIGN_TOP_MID, 0, 316);
    lv_obj_set_style_bg_color(w.primary, lv_color_hex(UI_MODAL_CANCEL_COLOR), 0);
    lv_obj_t *icon = lv_obj_get_child(w.root, -1);
    lv_label_set_text(icon, UI_ICON_CHARGE);
    lv_obj_set_style_text_font(icon, &ui_font_iconfont60, 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(0xFF3B30), 0);
    battery_hint_refresh();
    return ESP_OK;
}

static esp_err_t build(lv_obj_t *parent)
{
    s_session = esp_timer_get_time();
    s_enable_error = ESP_OK;
    s_drawn_state = -1;
    s_drawn_percent = -1;
    s_angle = 0;
    s_target_icon = NULL;
    s_icon_phase = ICON_IDLE;
    s_status = (ui_transfer_status_t){0};
    s_deadline = 0;
    s_action_done = false;
    ui_transfer_widgets_t w=ui_transfer_layout_create(parent,cancel_cb);
    s_icon=w.icon;s_state=w.state;s_bar=w.bar;s_percent=w.value;s_detail=w.detail;s_action=w.action;
    lv_label_set_text(s_icon, UI_ICON_SEARCH);
    lv_label_set_text(s_state,_(s_firmware?LV_I18N_WAIT_FIRMWARE:LV_I18N_WAIT_IMAGES));
    lv_obj_set_width(s_state, 360);
    s_action_blue = lv_obj_get_style_bg_color(s_action, 0);
    lv_obj_align(s_action, LV_ALIGN_BOTTOM_MID, 0, -64);
    s_motion = lv_timer_create(orbit_cb, 40, NULL);
    s_poll = lv_timer_create(poll_cb, 200, NULL);
    if (!s_motion || !s_poll) return ESP_ERR_NO_MEM;
    s_pair_button=ui_button(parent,LV_I18N_PAIR_TITLE,pair_click,NULL);
    lv_obj_set_size(s_pair_button,140,56);lv_obj_align(s_pair_button,LV_ALIGN_BOTTOM_MID,78,-64);
    lv_obj_set_style_bg_color(s_pair_button,lv_color_hex(0x389BFF),0);
    s_enable_error = svc_ota_enable(s_firmware);
    poll_cb(NULL);
    return ESP_OK;
}

static void destroy(void)
{
    lv_async_call_cancel(battery_back_deferred, NULL);
    if (s_battery_warning) {
        s_battery_warning = s_battery_hint = NULL;
        return; /* 尚未打开接收服务。 */
    }
    lv_async_call_cancel(pair_deferred,NULL);s_pair_button=NULL;
    lv_lib_anim_fade_cancel(s_icon);
    s_target_icon = NULL;
    s_icon_phase = ICON_IDLE;
    if (s_poll) lv_timer_delete(s_poll);
    if (s_motion) lv_timer_delete(s_motion);
    s_poll = s_motion = NULL;
    svc_ota_disable();
    s_icon = s_state = s_bar = s_percent = s_detail = NULL;
    s_action = NULL;
    s_deadline = 0;
    s_action_done = false;
}

static void notify(int id, const void *data)
{
    (void)data;
    /* 按键不打断传输；成功与搜索超时动作由按钮或倒计时执行。 */
    if (id == UI_NOTIFY_KEY_SHORT || id == UI_NOTIFY_KEY_DOUBLE || id == UI_NOTIFY_KEY_LONG) return;
    if (s_battery_warning) {
        if (id == UI_NOTIFY_LANG_CHANGED) {
            ui_retranslate(s_battery_warning);
            battery_hint_refresh();
        }
        return;
    }
    if (id == UI_NOTIFY_LANG_CHANGED) {
        s_drawn_state = -1;
        poll_cb(NULL);
    }
}

static esp_err_t firmware_build(lv_obj_t *parent)
{
    s_firmware = true;
    svc_battery_t battery = {0};
    /* 入口读一次最新电量；无有效读数时不把未知值当作 0%。 */
    if (svc_power_battery_get(&battery) == ESP_OK && battery.battery_present &&
        battery.percent >= 0 && battery.percent < UPDATE_MIN_BATTERY_PERCENT)
        return battery_warning_build(parent, battery.percent);
    return build(parent);
}
static esp_err_t images_build(lv_obj_t *parent) {s_firmware=false;return build(parent);}
const ui_menu_view_t ui_menu_images_view={.build=images_build,.destroy=destroy,.notify=notify,.busy=true,.block_swipe=true};
const ui_menu_view_t ui_menu_transfer_view = {
    .build = firmware_build, .destroy = destroy, .notify = notify, .busy = true, .block_swipe = true,
};
