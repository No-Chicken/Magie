#include "ui_page_home.h"
#include "ui_page_home_panel.h"

#include "lv_lib_animation.h"
#include "lv_lib_sheet.h"
#include "ui_helpers.h"
#include "ui_notify.h"
#include "ui_wallpaper.h"

#include "sdkconfig.h"

#define SCREEN_W          (466)

static lv_obj_t *s_sheet;

#define SLIDE_MS          (250)

/* 壁纸张数是运行时才知道的（取决于 storage 里有几张图），不再是编译期的 3。
   0 张时整个轮播不建、手势不挂，露出纯色底 —— 出厂空盘和「图全坏了」都走这条路。 */
static uint16_t s_wp_count;

/* 壁纸索引跨页面重建不保留（设计决定：不记住、重启回第一张）。它是 static
   而不是 svc 设置项，因为这是纯展示状态、不持久化。 */
static uint16_t s_wallpaper_idx;

/* A/B 两个 image 对象轮换做平移动画：A 是当前显示的，B 是滑进来的那张。
   动画结束后交换角色。 */
static lv_obj_t *s_img_a;
static lv_obj_t *s_img_b;
static bool      s_sliding;

static void slide_done_cb(lv_anim_t *a)
{
    (void)a;
    /* B 滑到了屏幕中央，它现在就是「当前」那张；交换指针，下次再用 B 当新的。 */
    lv_obj_t *tmp = s_img_a;
    s_img_a = s_img_b;
    s_img_b = tmp;
    s_sliding = false;
}

static void slide_to(uint16_t next_idx, bool from_right)
{
    if (s_sliding || !s_img_a || !s_img_b) {
        return;
    }
    s_sliding = true;
    s_wallpaper_idx = next_idx;

    lv_image_set_src(s_img_b, ui_wallpaper_at(next_idx));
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

    /* 只有一张时左右划什么都不做：切到自己没有任何视觉变化，却要跑一次 250 ms
       的动画并在这期间吃掉手势，看起来就是「划了一下卡住」。 */
    if (s_wp_count < 2) {
        return;
    }

    switch (lv_indev_get_gesture_dir(indev)) {
    case LV_DIR_LEFT:   /* 手指往左划 -> 看下一张 */
        slide_to((uint16_t)((s_wallpaper_idx + 1) % s_wp_count), true);
        break;
    case LV_DIR_RIGHT:  /* 手指往右划 -> 看上一张 */
        slide_to((uint16_t)((s_wallpaper_idx + s_wp_count - 1) % s_wp_count), false);
        break;
    default:
        break;
    }
}

/* 建出 A/B 两张壁纸。两者都不可点击——触摸要能落到 screen 上，抽屉的手势
   回调挂在那儿。

   一张都没有时直接返回，什么都不建，露出 ui_style_screen() 铺好的底色；也不挂
   gesture_cb —— 没有第二张可切，留着只会让左右划看起来「没反应」。这是出厂空盘
   的正常样子，不是故障。 */
static void build_wallpapers(lv_obj_t *screen)
{
    s_sliding = false;
    s_wallpaper_idx = 0;

    /* 解码在这里做而不是在 ui_init()：进出首页会重建，但壁纸是常驻的，
       ui_wallpaper_load() 自己会先释放旧的，所以重复调用是安全且幂等的。
       实测三张 466² 一共约 150 ms（open + decode + 搬一次 424 KiB），只在
       首次建首页时付一次。 */
    s_wp_count = ui_wallpaper_load();
    if (s_wp_count == 0) {
        return;
    }

    s_img_a = lv_image_create(screen);
    lv_image_set_src(s_img_a, ui_wallpaper_at(s_wallpaper_idx));
    lv_obj_set_align(s_img_a, LV_ALIGN_CENTER);
    lv_obj_set_x(s_img_a, 0);
    lv_obj_remove_flag(s_img_a, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    /* B 先停在屏幕右侧外面等着。 */
    s_img_b = lv_image_create(screen);
    lv_image_set_src(s_img_b, ui_wallpaper_at(s_wallpaper_idx));
    lv_obj_set_align(s_img_b, LV_ALIGN_CENTER);
    lv_obj_set_x(s_img_b, SCREEN_W);
    lv_obj_remove_flag(s_img_b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_add_event_cb(screen, gesture_cb, LV_EVENT_GESTURE, NULL);
}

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
    /* 返回的背板对象这里不留：面板的状态更新走 ui_page_home_panel_set_* 那几个
       函数，它们自己持有需要的指针（见 ui_page_home_panel.c 顶部）。 */
    ui_page_home_panel_create(lv_lib_sheet_get_content(s_sheet));

    lv_obj_add_event_cb(s_sheet, long_press_cb, LV_EVENT_LONG_PRESSED, NULL);
}

static void destroy(void)
{
    /* screen 及其子对象由页面管理器销毁，这里只负责把指针清空，
       否则电量 setter 之类的回调会写到野指针上。 */
    s_sheet = NULL;
    s_img_a = NULL;
    s_img_b = NULL;
    s_sliding = false;
    /* 解好的壁纸**不**在这里释放：它们是常驻的，下次建首页 ui_wallpaper_load()
       直接复用（否则每次从 GIF 页返回都要重解约 150 ms）。1.27 MB 常占，换的是
       首页进出零解码。真要换图的路径是显式的 unload + load。 */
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
