#pragma once
#include "ui_helpers.h"
#include "ui_icons.h"
LV_FONT_DECLARE(ui_font_pairing64);

/* 配对码在设置、OTA 和应用接收页共用。该标志随屏幕上的内容更新。 */
#define UI_TRANSFER_PRIVATE_VALUE LV_OBJ_FLAG_USER_4

static inline bool ui_transfer_private_visible(const lv_obj_t *obj)
{
    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return false;
    if (lv_obj_has_flag(obj, UI_TRANSFER_PRIVATE_VALUE)) return true;
    uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; ++i)
        if (ui_transfer_private_visible(lv_obj_get_child(obj, (int32_t)i))) return true;
    return false;
}

/* OTA、素材和应用接收共用圆屏布局；各页面继续拥有业务状态与生命周期。 */
typedef struct {
    lv_obj_t *icon,*state,*bar,*value,*detail,*action;
} ui_transfer_widgets_t;

static inline ui_transfer_widgets_t ui_transfer_layout_create(lv_obj_t *parent,
                                                              lv_event_cb_t action)
{
    ui_style_screen(parent);
    lv_obj_set_style_bg_opa(parent,LV_OPA_COVER,0);
    ui_transfer_widgets_t w={0};
    w.icon=ui_label(parent,"");
    lv_obj_set_style_text_font(w.icon,&ui_font_iconfont96,0);
    lv_obj_align(w.icon,LV_ALIGN_TOP_MID,0,86);
    w.state=ui_label(parent,"");
    lv_obj_set_width(w.state,330);
    lv_obj_set_style_text_align(w.state,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(w.state,LV_ALIGN_TOP_MID,0,212);
    w.bar=lv_bar_create(parent);lv_obj_set_size(w.bar,290,14);
    lv_obj_align(w.bar,LV_ALIGN_TOP_MID,0,260);lv_bar_set_range(w.bar,0,100);
    w.value=ui_label(parent,"");lv_obj_set_width(w.value,300);
    lv_obj_set_style_text_align(w.value,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(w.value,LV_ALIGN_TOP_MID,0,286);
    w.detail=ui_label(parent,"");ui_apply_font(w.detail,UI_FONT_ROLE_CAPTION);
    lv_obj_set_width(w.detail,320);lv_obj_set_style_text_align(w.detail,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(w.detail,LV_ALIGN_TOP_MID,0,322);
    w.action=ui_button(parent,LV_I18N_TRANSFER_CANCEL,action,NULL);
    lv_obj_set_style_bg_color(w.action,lv_color_hex(0x389BFF),0);
    lv_obj_align(w.action,LV_ALIGN_BOTTOM_MID,0,-64);
    return w;
}

/* 配对码在标题与手机连接提示之间，所有接收页使用同一字号和坐标。 */
static inline void ui_transfer_pairing_layout(lv_obj_t *title, lv_obj_t *value,
                                               lv_obj_t *detail, bool pairing)
{
    lv_obj_set_flag(value, UI_TRANSFER_PRIVATE_VALUE, pairing);
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,pairing ? 184 : 212);
    ui_apply_font(value,pairing ? UI_FONT_ROLE_MENU_TITLE : UI_FONT_ROLE_BODY);
    if (pairing) lv_obj_set_style_text_font(value,&ui_font_pairing64,0);
    lv_obj_align(value,LV_ALIGN_TOP_MID,0,pairing ? 225 : 286);
    lv_obj_align(detail,LV_ALIGN_TOP_MID,0,pairing ? 306 : 322);
}
