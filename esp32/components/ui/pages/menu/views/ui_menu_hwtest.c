/*
 * 隐藏的硬件测试页：版本信息页连点「固件」10 次进入。
 * 点喇叭/马达触发一次；点麦克风开关实时电平；IMU 持续显示；
 * 按住 Pogo 行把 TX 拉低点亮治具 LED，治具按钮拉高 RX 时显示 RX HIGH。
 * 只做人工判定，不保存结果；离开页面时停掉所有输出。文案为工程用英文。
 */
#include "ui_menu_views.h"
#include "ui_helpers.h"
#include "svc_hwtest.h"

#define ROW_COLOR 0x15171A
#define PRESS_COLOR 0x34373C
#define TEXT_COLOR 0xEDF0F4
#define SECONDARY_COLOR 0x999FA9
#define POLL_MS 100

enum { SPEAKER, MIC, IMU, HAPTIC, POGO, ITEM_COUNT };
static const lv_i18n_key_t names[ITEM_COUNT] = {
    LV_I18N_HWTEST_SPEAKER, LV_I18N_HWTEST_MIC, LV_I18N_HWTEST_IMU,
    LV_I18N_HWTEST_HAPTIC, LV_I18N_HWTEST_POGO,
};
static lv_obj_t *s_list, *s_pogo_row, *s_status[ITEM_COUNT];
static lv_timer_t *s_poll;
static bool s_mic_on, s_pogo_ready, s_tx_low, s_pogo_error;

static void set_status(int item, const char *text)
{
    if (s_status[item]) lv_label_set_text(s_status[item], text);
}

static const char *result_text(esp_err_t err, const char *ok)
{
    return err == ESP_OK ? ok : err == ESP_ERR_INVALID_STATE ? "Busy" : "Error";
}

static bool active_row(lv_event_t *e)
{
    return s_list && lv_obj_get_parent(lv_event_get_current_target_obj(e)) == s_list;
}

static void speaker_clicked(lv_event_t *e)
{
    if (!active_row(e)) return;
    set_status(SPEAKER, result_text(svc_hwtest_speaker_beep(), "Beep 1 kHz"));
}

static void haptic_clicked(lv_event_t *e)
{
    if (!active_row(e)) return;
    set_status(HAPTIC, result_text(svc_hwtest_haptic_pulse(), "Vibrating"));
}

static void mic_clicked(lv_event_t *e)
{
    if (!active_row(e)) return;
    if (s_mic_on) {
        svc_hwtest_mic_stop();
        s_mic_on = false;
        set_status(MIC, "Tap to start");
        return;
    }
    esp_err_t err = svc_hwtest_mic_start();
    s_mic_on = err == ESP_OK;
    set_status(MIC, result_text(err, "Listening..."));
}

static void pogo_set(bool low)
{
    esp_err_t err = svc_hwtest_pogo_tx_low(low);
    if (err == ESP_OK) s_tx_low = low;
    s_pogo_error = err != ESP_OK;
}

static void pogo_event(lv_event_t *e)
{
    if (!active_row(e)) return;
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) pogo_set(true);
    else if (s_tx_low) pogo_set(false);
}

static void pogo_scroll_begin(lv_event_t *e)
{
    /* LVGL 开始滚动时，行仍可能保持按下状态。 */
    if (s_tx_low && lv_event_get_current_target_obj(e) == s_list) pogo_set(false);
}

static void poll(lv_timer_t *timer)
{
    (void)timer;
    if (s_mic_on) {
        if (!svc_hwtest_mic_running()) {
            s_mic_on = false;
            set_status(MIC, "Stopped");
        } else {
            int level = svc_hwtest_mic_level();
            if (level >= 0) lv_label_set_text_fmt(s_status[MIC], "Level %d%%", level);
        }
    }
    int32_t mg[3];
    if (svc_hwtest_imu_get(mg) == ESP_OK)
        lv_label_set_text_fmt(s_status[IMU], "X %d  Y %d  Z %d mg", (int)mg[0], (int)mg[1], (int)mg[2]);
    else
        set_status(IMU, "No data");
    if (!s_pogo_ready) return;
    if (s_tx_low && (!lv_obj_has_state(s_pogo_row, LV_STATE_PRESSED) ||
        lv_obj_has_state(s_list, LV_STATE_SCROLLED))) pogo_set(false);
    lv_label_set_text_fmt(s_status[POGO], "TX %s  RX %s",
        s_pogo_error ? "ERR" : s_tx_low ? "LOW" : "idle",
        svc_hwtest_pogo_rx_high() ? "HIGH" : "low");
}

static lv_obj_t *add_row(int item, lv_event_cb_t cb, lv_event_code_t code, const char *hint)
{
    lv_obj_t *row = lv_obj_create(s_list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), 84);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(row, 22, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(ROW_COLOR), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    if (cb) {
        lv_obj_set_style_bg_color(row, lv_color_hex(PRESS_COLOR), LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, cb, code, NULL);
    } else {
        lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_t *name = ui_i18n_label(row, names[item]);
    ui_i18n_tag(name, names[item], UI_FONT_ROLE_MENU_ITEM);
    ui_apply_font(name, UI_FONT_ROLE_MENU_ITEM);
    lv_obj_set_style_text_color(name, lv_color_hex(TEXT_COLOR), 0);
    lv_obj_remove_flag(name, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 22, -14);
    s_status[item] = ui_label(row, hint);
    ui_apply_font(s_status[item], UI_FONT_ROLE_CAPTION);
    lv_obj_set_style_text_color(s_status[item], lv_color_hex(SECONDARY_COLOR), 0);
    lv_obj_remove_flag(s_status[item], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_status[item], LV_ALIGN_LEFT_MID, 22, 22);
    return row;
}

static esp_err_t hwtest_build(lv_obj_t *parent)
{
    s_mic_on = s_tx_low = s_pogo_error = false;
    s_list = lv_obj_create(parent);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_size(s_list, 466, 402);
    lv_obj_set_pos(s_list, 0, 64);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(s_list, LV_OBJ_FLAG_SCROLL_CHAIN_VER | LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_left(s_list, 46, 0);
    lv_obj_set_style_pad_right(s_list, 46, 0);
    lv_obj_set_style_pad_row(s_list, 8, 0);
    lv_obj_set_style_pad_bottom(s_list, 130, 0);
    lv_obj_t *title = ui_i18n_label(s_list, LV_I18N_HWTEST_TITLE);
    ui_i18n_tag(title, LV_I18N_HWTEST_TITLE, UI_FONT_ROLE_TITLE);
    ui_apply_font(title, UI_FONT_ROLE_TITLE);
    lv_obj_set_style_text_color(title, lv_color_hex(TEXT_COLOR), 0);
    lv_obj_set_width(title, lv_pct(100));
    lv_obj_set_height(title, 52);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);

    add_row(SPEAKER, speaker_clicked, LV_EVENT_CLICKED, "Tap to beep");
    add_row(MIC, mic_clicked, LV_EVENT_CLICKED, "Tap to start");
    add_row(IMU, NULL, LV_EVENT_ALL, "No data");
    add_row(HAPTIC, haptic_clicked, LV_EVENT_CLICKED, "Tap to vibrate");
    s_pogo_ready = svc_hwtest_pogo_begin() == ESP_OK;
    s_pogo_row = add_row(POGO, s_pogo_ready ? pogo_event : NULL, LV_EVENT_PRESSED,
        s_pogo_ready ? "TX idle  RX low" : "TX ERR  RX --");
    if (s_pogo_ready) {
        lv_obj_add_event_cb(s_pogo_row, pogo_event, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(s_pogo_row, pogo_event, LV_EVENT_PRESS_LOST, NULL);
        lv_obj_add_event_cb(s_pogo_row, pogo_event, LV_EVENT_INDEV_RESET, NULL);
        lv_obj_add_event_cb(s_list, pogo_scroll_begin, LV_EVENT_SCROLL_BEGIN, NULL);
    }

    s_poll = lv_timer_create(poll, POLL_MS, NULL);
    if (!s_poll) return ESP_ERR_NO_MEM;
    poll(NULL);
    return ESP_OK;
}

static void hwtest_destroy(void)
{
    if (s_poll) lv_timer_delete(s_poll);
    s_poll = NULL;
    s_list = s_pogo_row = NULL;
    for (unsigned i = 0; i < ITEM_COUNT; ++i) s_status[i] = NULL;
    s_mic_on = s_pogo_ready = s_tx_low = s_pogo_error = false;
    svc_hwtest_stop_all();
}

const ui_menu_view_t ui_menu_hwtest_view = {
    .build = hwtest_build, .destroy = hwtest_destroy, .horizontal_back = true,
};
