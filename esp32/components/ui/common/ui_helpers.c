#include "ui_helpers.h"
#include "ui_fonts.h"
#include <stdint.h>

/*
 * 打了标记的 label，其 user_data 把 (key + 1) 和字体角色打包进一个 intptr_t，这样
 * 0/NULL 仍然表示「没打标记」（key 0 是合法的 key，所以要 +1）。角色只需要
 * UI_FONT_ROLE_BITS 位；万一 UI_FONT_ROLE_COUNT 超出它能装的范围，把它调大。
 *
 * user_data 的约定：ui_i18n_tag() 只写 label 的 user_data。非 label 控件的
 * user_data 属于创建它的模块，ui_retranslate() 不碰（靠 lv_obj_check_type()
 * 判断），所以 common/ 里别的库可以放心用 user_data 存自己的上下文。
 */
#define UI_FONT_ROLE_BITS 4
#define UI_FONT_ROLE_MASK ((1u << UI_FONT_ROLE_BITS) - 1)

void ui_apply_font(lv_obj_t *label, ui_font_role_t role)
{
    const ui_font_variant_t *fv = ui_font_get(role);
    lv_obj_set_style_text_font(label, fv->font, 0);
    lv_obj_set_style_text_line_space(label, fv->line_space, 0);
}

void ui_i18n_tag(lv_obj_t *label, lv_i18n_key_t key, ui_font_role_t role)
{
    intptr_t tag = (((intptr_t)key + 1) << UI_FONT_ROLE_BITS) | ((intptr_t)role & UI_FONT_ROLE_MASK);
    lv_obj_set_user_data(label, (void *)tag);
}

void ui_disable_transition(lv_obj_t *obj, lv_style_selector_t selector)
{
    /* 属性数组只有终止符：update_obj_state() 的 for(j; tr->props[j] != 0; j++)
       第一次判断就退出，一个过渡都不会建。static 是必须的 —— LVGL 只存指针，
       描述符要活得比对象长。所有对象共用同一份，因为它是只读的。 */
    static const lv_style_prop_t no_props[] = { 0 };
    static const lv_style_transition_dsc_t no_trans = { .props = no_props };

    lv_obj_set_style_transition(obj, &no_trans, selector);
}

void ui_style_screen(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x101418), 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(0xFFFFFF), 0);
    ui_apply_font(screen, UI_FONT_ROLE_BODY);
}

lv_obj_t *ui_title(lv_obj_t *parent, lv_i18n_key_t key)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, lv_i18n_get(key));
    ui_apply_font(label, UI_FONT_ROLE_TITLE);
    ui_i18n_tag(label, key, UI_FONT_ROLE_TITLE);
    return label;
}

lv_obj_t *ui_label(lv_obj_t *parent, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    ui_apply_font(label, UI_FONT_ROLE_BODY);
    return label;
}

lv_obj_t *ui_i18n_label(lv_obj_t *parent, lv_i18n_key_t key)
{
    lv_obj_t *label = ui_label(parent, lv_i18n_get(key));
    ui_i18n_tag(label, key, UI_FONT_ROLE_BODY);
    return label;
}

lv_obj_t *ui_button(lv_obj_t *parent, lv_i18n_key_t key, lv_event_cb_t cb, void *user)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 160, 56);
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);
    }
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, lv_i18n_get(key));
    ui_apply_font(label, UI_FONT_ROLE_BODY);
    lv_obj_center(label);
    ui_i18n_tag(label, key, UI_FONT_ROLE_BODY);
    return btn;
}

void ui_retranslate(lv_obj_t *root)
{
    if (!root) {
        return;
    }
    uint32_t child_cnt = lv_obj_get_child_count(root);
    for (uint32_t i = 0; i < child_cnt; i++) {
        lv_obj_t *child = lv_obj_get_child(root, (int32_t)i);
        /* 只有 label 的 user_data 才是 i18n 标签。别的控件（比如 lv_lib_sheet
           的抽屉对象）也会用 user_data 存自己的上下文，误认成标签会把上下文
           指针当 (key, role) 解出来，再拿非 label 对象去调 lv_label_set_text()。 */
        intptr_t tag = lv_obj_check_type(child, &lv_label_class)
                       ? (intptr_t)lv_obj_get_user_data(child)
                       : 0;
        if (tag) {
            lv_i18n_key_t key = (lv_i18n_key_t)((tag >> UI_FONT_ROLE_BITS) - 1);
            ui_font_role_t role = (ui_font_role_t)(tag & UI_FONT_ROLE_MASK);
            lv_label_set_text(child, lv_i18n_get(key));
            ui_apply_font(child, role);
        }
        ui_retranslate(child);
    }
}

int ui_back_edge(lv_obj_t *root, const lv_point_t *point)
{
    if (!root || !point) return 0;
    lv_area_t area; lv_obj_get_coords(root, &area);
    int radius=LV_MIN(lv_obj_get_width(root),lv_obj_get_height(root))/2;
    int x=point->x-area.x1-lv_obj_get_width(root)/2;
    int y=point->y-area.y1-lv_obj_get_height(root)/2;
    int inner=LV_MAX(0,radius-48), radius2=x*x+y*y;
    if (LV_ABS(x)<LV_ABS(y) || radius2<inner*inner || radius2>radius*radius) return 0;
    return x<0 ? 1 : -1;
}
