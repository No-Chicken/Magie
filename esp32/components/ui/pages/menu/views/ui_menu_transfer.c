#include "ui_menu_views.h"
#include "ui_transfer_state.h"
#include "ui_icons.h"
#include "ui_notify.h"
#include "esp_timer.h"
#include <inttypes.h>

#define SUCCESS_COLOR 0x00A870
#define FAILURE_COLOR 0xCD4746
static lv_obj_t *s_icon, *s_state, *s_bar, *s_percent, *s_detail, *s_trail[10];
static lv_timer_t *s_poll, *s_motion;
static int64_t s_session;
static esp_err_t s_enable_error;
static int s_drawn_state = -1, s_drawn_percent = -1;
static esp_err_t s_drawn_error;
static bool s_drawn_firmware, s_drawn_total_known;
static int s_angle;

static void orbit_cb(lv_timer_t *t)
{
    (void)t;
    s_angle = (s_angle + 12) % 360;
    int x = lv_trigo_cos(s_angle) * 10 / 32767;
    int y = lv_trigo_sin(s_angle) * 10 / 32767;
    lv_obj_align(s_icon, LV_ALIGN_TOP_MID, x, 86 + y);
    for (int i = 0; i < 10; ++i) {
        int angle = (s_angle - i * 14 + 360) % 360;
        lv_obj_align(s_trail[i], LV_ALIGN_TOP_MID,
                     lv_trigo_cos(angle) * 62 / 32767,
                     133 + lv_trigo_sin(angle) * 62 / 32767);
    }
}

static void draw(ui_transfer_status_t st)
{
    int percent = st.total ? (int)((uint64_t)st.received * 100 / st.total) : 0;
    if (percent > 100) percent = 100;
    if (st.state == UI_TRANSFER_SUCCESS) percent = 100;
    if ((int)st.state == s_drawn_state && percent == s_drawn_percent &&
        st.err == s_drawn_error && st.firmware == s_drawn_firmware &&
        (st.total != 0) == s_drawn_total_known) return;
    s_drawn_state = st.state;
    s_drawn_percent = percent;
    s_drawn_error = st.err;
    s_drawn_firmware = st.firmware;
    s_drawn_total_known = st.total != 0;
    const char *icon = UI_ICON_SEARCH;
    lv_i18n_key_t text = LV_I18N_TRANSFER_SEARCH;
    uint32_t color = 0xFFFFFF;
    bool waiting = st.state == UI_TRANSFER_WAITING || st.state == UI_TRANSFER_CONNECTED;
    switch (st.state) {
    case UI_TRANSFER_CONNECTED: text = LV_I18N_TRANSFER_CONNECTED; break;
    case UI_TRANSFER_RECEIVING:
        icon = st.firmware ? UI_ICON_UPGRADE : UI_ICON_TRANSFER;
        text = st.firmware ? LV_I18N_TRANSFER_FIRMWARE : LV_I18N_TRANSFER_ASSET;
        break;
    case UI_TRANSFER_SUCCESS:
        icon = UI_ICON_SUCCESS;
        text = LV_I18N_TRANSFER_SUCCESS;
        color = SUCCESS_COLOR;
        break;
    case UI_TRANSFER_FAILED:
        icon = UI_ICON_FAILURE;
        text = LV_I18N_TRANSFER_FAILED;
        color = FAILURE_COLOR;
        break;
    default: break;
    }
    lv_label_set_text(s_icon, icon);
    lv_obj_set_style_text_color(s_icon, lv_color_hex(color), 0);
    lv_label_set_text(s_state, _(text));
    ui_i18n_tag(s_state, text, UI_FONT_ROLE_BODY);
    ui_apply_font(s_state, UI_FONT_ROLE_BODY);
    if (waiting) {
        lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_percent, LV_OBJ_FLAG_HIDDEN);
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
    bool searching = st.state == UI_TRANSFER_WAITING;
    for (int i = 0; i < 10; ++i) {
        if (searching) lv_obj_remove_flag(s_trail[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_trail[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (searching) lv_timer_resume(s_motion);
    else {
        lv_timer_pause(s_motion);
        lv_obj_align(s_icon, LV_ALIGN_TOP_MID, 0, 86);
    }
    if (st.state == UI_TRANSFER_FAILED)
        lv_label_set_text_fmt(s_detail, "err 0x%x", (unsigned)st.err);
    else if (st.state == UI_TRANSFER_SUCCESS && st.firmware)
        lv_label_set_text(s_detail, _(LV_I18N_TRANSFER_RESTART));
    else lv_label_set_text(s_detail, "");
    ui_apply_font(s_detail, UI_FONT_ROLE_CAPTION);
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    svc_ota_status_t ota = {0};
    svc_assets_status_t asset = {0};
    esp_err_t err = svc_ota_status_get(&ota);
    if (err == ESP_OK) err = svc_assets_status_get(&asset);
    draw(ui_transfer_select(s_session, s_enable_error != ESP_OK ? s_enable_error : err,
                            &ota, &asset));
}

static void cancel_cb(lv_event_t *e)
{
    (void)e;
    if (ui_menu_host_active()) ui_menu_host_pop();
}

static esp_err_t build(lv_obj_t *parent)
{
    s_session = esp_timer_get_time();
    s_enable_error = ESP_OK;
    s_drawn_state = -1;
    s_drawn_percent = -1;
    s_angle = 0;
    s_icon = lv_label_create(parent);
    lv_obj_set_style_text_font(s_icon, &ui_font_iconfont96, 0);
    lv_label_set_text(s_icon, UI_ICON_SEARCH);
    lv_obj_align(s_icon, LV_ALIGN_TOP_MID, 0, 86);
    for (int i = 0; i < 10; ++i) {
        s_trail[i] = lv_obj_create(parent);
        lv_obj_remove_style_all(s_trail[i]);
        lv_obj_set_size(s_trail[i], 4, 4);
        lv_obj_set_style_radius(s_trail[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_trail[i], lv_color_hex(0x77AFFF), 0);
        lv_obj_set_style_bg_opa(s_trail[i], (lv_opa_t)(255 - i * 22), 0);
        lv_obj_remove_flag(s_trail[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }
    s_state = ui_i18n_label(parent, LV_I18N_TRANSFER_SEARCH);
    lv_obj_set_width(s_state, 360);
    lv_obj_set_style_text_align(s_state, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_state, LV_ALIGN_TOP_MID, 0, 212);
    s_bar = lv_bar_create(parent);
    lv_obj_set_size(s_bar, 290, 14);
    lv_obj_align(s_bar, LV_ALIGN_TOP_MID, 0, 260);
    lv_bar_set_range(s_bar, 0, 100);
    s_percent = ui_label(parent, "");
    lv_obj_align(s_percent, LV_ALIGN_TOP_MID, 0, 286);
    s_detail = ui_label(parent, "");
    lv_obj_set_width(s_detail, 320);
    lv_obj_set_style_text_align(s_detail, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_detail, LV_ALIGN_TOP_MID, 0, 322);
    lv_obj_t *cancel = ui_button(parent, LV_I18N_TRANSFER_CANCEL, cancel_cb, NULL);
    lv_obj_align(cancel, LV_ALIGN_BOTTOM_MID, 0, -42);
    s_motion = lv_timer_create(orbit_cb, 40, NULL);
    s_poll = lv_timer_create(poll_cb, 200, NULL);
    if (!s_motion || !s_poll) return ESP_ERR_NO_MEM;
    s_enable_error = svc_ota_enable();
    poll_cb(NULL);
    return ESP_OK;
}

static void destroy(void)
{
    if (s_poll) lv_timer_delete(s_poll);
    if (s_motion) lv_timer_delete(s_motion);
    s_poll = s_motion = NULL;
    svc_ota_disable();
    s_icon = s_state = s_bar = s_percent = s_detail = NULL;
    for (int i = 0; i < 10; ++i) s_trail[i] = NULL;
}

static void notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        s_drawn_state = -1;
        poll_cb(NULL);
    }
}

const ui_menu_view_t ui_menu_transfer_view = {
    .build = build, .destroy = destroy, .notify = notify, .busy = true,
};
