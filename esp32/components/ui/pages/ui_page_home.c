#include "ui_page_home.h"
#include "ui_page_home_panel.h"

#include "lv_lib_animation.h"
#include "lv_lib_sheet.h"
#include "ui_helpers.h"
#include "ui_images.h"
#include "ui_notify.h"

#include "sdkconfig.h"

#define SCREEN_W          (466)

static lv_obj_t *s_sheet;
static lv_obj_t *s_panel;

#if CONFIG_EEBADGE_UI_DEMO_WALLPAPERS

#define WALLPAPER_COUNT   (3)
#define SLIDE_MS          (250)

/* 壁纸索引跨页面重建不保留（设计决定：不记住、重启回第一张）。它是 static
   而不是 svc 设置项，因为这是纯展示状态、不持久化。 */
static uint8_t s_wallpaper_idx;

/* A/B 两个 image 对象轮换做平移动画：A 是当前显示的，B 是滑进来的那张。
   动画结束后交换角色。 */
static lv_obj_t *s_img_a;
static lv_obj_t *s_img_b;
static bool      s_sliding;

static const lv_image_dsc_t *wallpaper_at(uint8_t idx)
{
    switch (idx) {
    case 0:  return &img_wallpaper_1;
    case 1:  return &img_wallpaper_2;
    default: return &img_wallpaper_3;
    }
}

#endif /* CONFIG_EEBADGE_UI_DEMO_WALLPAPERS */

#if CONFIG_EEBADGE_UI_DEMO_WALLPAPERS

static void slide_done_cb(lv_anim_t *a)
{
    (void)a;
    /* B 滑到了屏幕中央，它现在就是「当前」那张；交换指针，下次再用 B 当新的。 */
    lv_obj_t *tmp = s_img_a;
    s_img_a = s_img_b;
    s_img_b = tmp;
    s_sliding = false;
}

static void slide_to(uint8_t next_idx, bool from_right)
{
    if (s_sliding || !s_img_a || !s_img_b) {
        return;
    }
    s_sliding = true;
    s_wallpaper_idx = next_idx;

    lv_image_set_src(s_img_b, wallpaper_at(next_idx));
    lv_lib_anim_slide_swap(s_img_a, s_img_b,
                           from_right ? SCREEN_W : -SCREEN_W,
                           SLIDE_MS, slide_done_cb);
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;

    /* 抽屉正在竖向跟手时不处理横向：LVGL 的手势判定可能在竖拖途中也报出一个
       方向来。抽屉自己的轴锁定管不到这里，因为 LV_EVENT_GESTURE 是 LVGL 内部
       独立算出来的。 */
    if (lv_lib_sheet_is_dragging(s_sheet)) {
        return;
    }
    /* 面板打开时横向手势整体忽略：只留向上关闭。这样模糊背景不必在滑动中重算。 */
    if (lv_lib_sheet_is_open(s_sheet)) {
        return;
    }

    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }

    switch (lv_indev_get_gesture_dir(indev)) {
    case LV_DIR_LEFT:   /* 手指往左划 -> 看下一张 */
        slide_to((uint8_t)((s_wallpaper_idx + 1) % WALLPAPER_COUNT), true);
        break;
    case LV_DIR_RIGHT:  /* 手指往右划 -> 看上一张 */
        slide_to((uint8_t)((s_wallpaper_idx + WALLPAPER_COUNT - 1) % WALLPAPER_COUNT), false);
        break;
    default:
        break;
    }
}

/* 建出 A/B 两张壁纸。两者都不可点击——触摸要能落到 screen 上，抽屉的手势
   回调挂在那儿。 */
static void build_wallpapers(lv_obj_t *screen)
{
    s_sliding = false;

    s_img_a = lv_image_create(screen);
    lv_image_set_src(s_img_a, wallpaper_at(s_wallpaper_idx));
    lv_obj_set_align(s_img_a, LV_ALIGN_CENTER);
    lv_obj_set_x(s_img_a, 0);
    lv_obj_remove_flag(s_img_a, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    /* B 先停在屏幕右侧外面等着。 */
    s_img_b = lv_image_create(screen);
    lv_image_set_src(s_img_b, wallpaper_at(s_wallpaper_idx));
    lv_obj_set_align(s_img_b, LV_ALIGN_CENTER);
    lv_obj_set_x(s_img_b, SCREEN_W);
    lv_obj_remove_flag(s_img_b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_add_event_cb(screen, gesture_cb, LV_EVENT_GESTURE, NULL);
}

#else /* !CONFIG_EEBADGE_UI_DEMO_WALLPAPERS */

/* 无壁纸：什么都不建，露出 ui_style_screen() 已经铺好的底色。也不挂
   gesture_cb —— 没有第二张图可切，留着只会让左右划看起来"没反应"。 */
static void build_wallpapers(lv_obj_t *screen)
{
    (void)screen;
}

#endif /* CONFIG_EEBADGE_UI_DEMO_WALLPAPERS */

/* 长按 -> GIF 页。用 push 而不是 goto，这样 GIF 页长按退出时 pop 就能回到
   这里，「返回」的语义和进来的路径是对称的。

   抽屉开着或正在跟手时不响应：那时候用户的意图是操作抽屉，把手指多停一会儿
   就跳走会很意外。

   挂在抽屉视口上而不是 screen 上：视口铺满 parent 且始终可点击，会盖掉排在
   它之前的兄弟对象的点击（lv_lib_sheet.h 顶部的约束），所以挂在 screen 上的
   长按永远收不到。

   这是临时入口，只为把 GIF 模块跑起来验证。正式入口（设置项、图库之类）等 UI
   和业务定下来再换，届时删掉这个回调即可，GIF 页本身不用动。 */
static void long_press_cb(lv_event_t *e)
{
    (void)e;
    if (lv_lib_sheet_is_open(s_sheet) || lv_lib_sheet_is_dragging(s_sheet)) {
        return;
    }
    lv_lib_pm_push("gif");
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_wallpapers(screen);

    /* 抽屉是滚动视口，控件要放进它的 content 容器，不能直接挂在视口上——
       视口的直接子对象都是吸附点。 */
    s_sheet = lv_lib_sheet_create(screen, SCREEN_W);
    s_panel = ui_page_home_panel_create(lv_lib_sheet_get_content(s_sheet));

    lv_obj_add_event_cb(s_sheet, long_press_cb, LV_EVENT_LONG_PRESSED, NULL);
}

static void destroy(void)
{
    /* screen 及其子对象由页面管理器销毁，这里只负责把指针清空，
       否则电量 setter 之类的回调会写到野指针上。 */
    s_sheet = NULL;
    s_panel = NULL;
#if CONFIG_EEBADGE_UI_DEMO_WALLPAPERS
    s_img_a = NULL;
    s_img_b = NULL;
    s_sliding = false;
#endif
    ui_page_home_panel_reset();
}

static void on_notify(int id, const void *data)
{
    (void)data;
    if (id != UI_NOTIFY_LANG_CHANGED) {
        return;
    }
    
    /* 面板里全是图标和数字，没有 i18n 文本；调一下保持和其它页面一致，
       以后加了带 i18n key 的 label 也不用再想起来补。 */
    ui_retranslate(lv_screen_active());
}

const lv_lib_pm_page_t ui_page_home = {
    .name = "home",
    .build = build,
    .destroy = destroy,
    .on_notify = on_notify,
};
