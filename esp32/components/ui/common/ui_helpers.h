/*
 * ui_helpers — 常见情况的控件工厂（角色默认字体/颜色/布局）。
 *
 * 它们是便利封装，不是唯一合法的建控件方式：工厂给不了想要的
 * 字体/尺寸/颜色/布局时，直接用原生 LVGL 调用建，然后 ui_apply_font() 取角色
 * 字体、ui_i18n_tag() 让它加入 ui_retranslate()。也可以先调工厂再用
 * lv_obj_set_style_*() 覆盖——局部样式总是压过工厂内部设的值。
 *
 * ui_title()/ui_i18n_label()/ui_button() 会把创建的 label 用 (i18n key, 字体角色)
 * 打上标记，ui_retranslate() 靠这个标记一次刷新整屏的文本和字体（为什么字体也要
 * 跟着语言变，见 ui_fonts.h），所以多数页面的 on_notify 里一行就够，不必手列每个
 * label。ui_label() 用于非静态本地化文本（比如带运行时数值的），刻意不打标记——
 * ui_retranslate() 会覆盖掉它的动态内容。
 */
#pragma once

#include "lvgl.h"
#include "lv_i18n.h"
#include "ui_fonts.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 所有页面共用的深色屏幕背景。 */
void ui_style_screen(lv_obj_t *screen);

/** 居中标题 label（UI_FONT_ROLE_TITLE）。想要一次性的特殊外观就覆盖返回对象的
    样式。返回那个 label。 */
lv_obj_t *ui_title(lv_obj_t *parent, lv_i18n_key_t key);

/** 一个文本 label（UI_FONT_ROLE_BODY）。返回那个 label。 */
lv_obj_t *ui_label(lv_obj_t *parent, const char *text);

/** 一个静态的本地化文本 label（会被 ui_retranslate() 自动刷新）。 */
lv_obj_t *ui_i18n_label(lv_obj_t *parent, lv_i18n_key_t key);

/** 一个带居中 i18n 标题和点击回调的按钮。 */
lv_obj_t *ui_button(lv_obj_t *parent, lv_i18n_key_t key, lv_event_cb_t cb, void *user);

/**
 * 把 `role` 在当前语言下的 {字体, 行距}（见 ui_font_get()）应用到 `label`。
 * 上面几个工厂内部就是调它；单独暴露出来，是为了让手工建的控件也能取到角色字体
 * 而不用重复一遍 ui_font_get() 查表，包括工厂没有专门封装的角色。
 * 配合 ui_i18n_tag() 使用，语言切换时才会重新应用。
 */
void ui_apply_font(lv_obj_t *label, ui_font_role_t role);

/**
 * 给任意 label（不论怎么建的）打上 i18n key + 字体角色的标记，
 * 使 ui_retranslate() 会刷新它的文本和字体。
 */
void ui_i18n_tag(lv_obj_t *label, lv_i18n_key_t key, ui_font_role_t role);

/**
 * 干掉默认主题在某个 selector 上的状态切换动画。
 *
 * 主题给按钮（lv_theme_default.c:817-819）、滑条旋钮（:894-895）等都挂了
 * transition，每次状态变化都在 TRANSITION_TIME 内动画 bg color/opa 和 transform。
 * 在这块面板上意味着逐帧样式动画，且 PARTIAL 渲染模式下每帧都要把整条 band
 * 经 40MHz QSPI 推一遍。
 *
 * 不要图省事去调 lv_obj_set_style_transition(obj, NULL, selector)：LVGL 表达
 * 「没有 transition」是靠属性缺席，不是靠值为 NULL。设成 NULL 就真存了个 NULL，
 * 而 update_obj_state() 不做判空直接解引用（lv_obj.c:1121 然后 :1125 读
 * tr->props[j]），第一次按下就在地址 0 上 LoadProhibited。这个函数存的是一个属性
 * 数组只有终止符的合法描述符，那个循环于是立刻退出。
 *
 * @param obj       任意对象
 * @param selector  part | state，同 lv_obj_set_style_*()
 */
void ui_disable_transition(lv_obj_t *obj, lv_style_selector_t selector);

/**
 * 递归刷新 `root` 下所有打了标记的 label（由工厂或 ui_i18n_tag() 打的）：
 * 文本换成当前语言的词条，字体/行距换成该角色在当前语言下的变体（见 ui_fonts.h）。
 * 在页面 on_notify 里判断 `id == UI_NOTIFY_LANG_CHANGED` 后调用，root 传
 * lv_screen_active()。
 */
void ui_retranslate(lv_obj_t *root);

/* 圆屏左右外侧 48 px：向内方向为左 +1、右 -1，其余为 0。 */
int ui_back_edge(lv_obj_t *root, const lv_point_t *point);

#ifdef __cplusplus
}
#endif
