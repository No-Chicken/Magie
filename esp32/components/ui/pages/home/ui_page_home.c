#include "ui_page_home.h"
#include "ui_page_home_panel.h"
#include "svc_power.h"
#include "menu/ui_menu_host.h"
#include "menu/ui_menu_root.h"
#include "menu/views/ui_menu_views.h"

#include "lv_lib_animation.h"
#include "lv_lib_sheet.h"
#include "ui_helpers.h"
#include "ui_notify.h"
#include "ui_wallpaper.h"
#include "ui_icons.h"
#include "ui_asset_picker.h"

#include "esp_log.h"
#include "svc_assets.h"
#include "svc_settings.h"

static const char *TAG = "ui_page_home";

#define SCREEN_W          (466)

static lv_obj_t *s_sheet;
static lv_obj_t *s_screen;
static bool s_open_transfer_pending;
static void home_action(svc_settings_gesture_t gesture);
bool ui_page_home_transfer_pending(void) { return s_open_transfer_pending; }
static lv_obj_t *s_lock_layer, *s_lock_badge, *s_lock_icon;
static bool s_locked;

#define LOCK_BADGE_SIZE      (56)
#define LOCK_BADGE_COLOR     (0x606060)
#define LOCK_BADGE_OPA       (192)
#define LOCK_ICON_Y          (26)
#define LOCK_BADGE_Y         (LOCK_ICON_Y - (LOCK_BADGE_SIZE - lv_font_get_line_height(&ui_font_iconfont36)) / 2)
#define UNLOCK_HINT_MS       (800)

bool ui_page_home_is_locked(void) { return s_locked; }

static void lock_motion(void *obj, int32_t value)
{
    /* 圆底与图标一起移动。解锁用 600..600 的定值，只展示，不抖动。 */
    int32_t x = value < 400 ? lv_trigo_sin(value * 720 / 400) * 5 / 32767 : 0;
    lv_obj_align(obj, LV_ALIGN_TOP_MID, x, LOCK_BADGE_Y);
}

static void lock_hint_done(lv_anim_t *a)
{
    /* 旧 screen 的动画不能清掉新一轮 Home 的提示。 */
    if (a->var == s_lock_badge && !s_locked) {
        lv_obj_t *layer = s_lock_layer;
        s_lock_layer = s_lock_badge = s_lock_icon = NULL;
        lv_obj_delete(layer);
    } else {
        lv_obj_add_flag(a->var, LV_OBJ_FLAG_HIDDEN);
        if (a->var == s_lock_badge && s_locked)
            lv_timer_set_period(lv_display_get_refr_timer(NULL), 100);
    }
}

static void show_lock_hint(bool unlocked)
{
    lv_timer_set_period(lv_display_get_refr_timer(NULL), LV_DEF_REFR_PERIOD);
    lv_anim_delete(s_lock_badge, lock_motion);
    lv_label_set_text(s_lock_icon, unlocked ? UI_ICON_UNLOCK : UI_ICON_LOCK);
    lv_obj_remove_flag(s_lock_badge, LV_OBJ_FLAG_HIDDEN);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_lock_badge);
    lv_anim_set_exec_cb(&a, lock_motion);
    lv_anim_set_values(&a, unlocked ? 600 : 0, 600);
    lv_anim_set_duration(&a, unlocked ? UNLOCK_HINT_MS : 600);
    lv_anim_set_completed_cb(&a, lock_hint_done);
    lv_anim_start(&a);
}

static void lock_hint(void)
{
    if (s_locked && s_lock_badge && !lv_anim_get(s_lock_badge, lock_motion))
        show_lock_hint(false);
}

static void locked_touch(lv_event_t *e)
{
    (void)e;
    lock_hint();
}

static void lock_toggle(void)
{
    /* 退出调频先于任何交互恢复；采集外设的恢复不会阻塞 LVGL。 */
    if (s_locked && svc_power_low_power_set(false) != ESP_OK) {
        ESP_LOGW(TAG, "unlock deferred: performance could not be restored");
        return;
    }
    s_locked = !s_locked;
    lv_timer_set_period(lv_display_get_refr_timer(NULL), s_locked ? 100 : LV_DEF_REFR_PERIOD);
    if (!s_lock_layer) {
        s_lock_layer = lv_obj_create(lv_obj_get_parent(s_sheet));
        lv_obj_remove_style_all(s_lock_layer);
        lv_obj_set_size(s_lock_layer, lv_pct(100), lv_pct(100));
        lv_obj_remove_flag(s_lock_layer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(s_lock_layer, locked_touch, LV_EVENT_PRESSED, NULL);
        s_lock_badge = lv_obj_create(s_lock_layer);
        lv_obj_remove_style_all(s_lock_badge);
        lv_obj_set_size(s_lock_badge, LOCK_BADGE_SIZE, LOCK_BADGE_SIZE);
        lv_obj_set_style_radius(s_lock_badge, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_lock_badge, lv_color_hex(LOCK_BADGE_COLOR), 0);
        lv_obj_set_style_bg_opa(s_lock_badge, LOCK_BADGE_OPA, 0);
        lv_obj_remove_flag(s_lock_badge, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        s_lock_icon = lv_label_create(s_lock_badge);
        lv_obj_set_style_text_font(s_lock_icon, &ui_font_iconfont36, 0);
        lv_obj_set_style_text_color(s_lock_icon, lv_color_white(), 0);
        lv_obj_align(s_lock_icon, LV_ALIGN_TOP_MID, 0,
                     (LOCK_BADGE_SIZE - lv_font_get_line_height(&ui_font_iconfont36)) / 2);
        lv_obj_remove_flag(s_lock_icon, LV_OBJ_FLAG_CLICKABLE);
    }
    /* 解锁立即恢复触摸，提示独立留到动画结束。 */
    if (s_locked) lv_obj_add_flag(s_lock_layer, LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_remove_flag(s_lock_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_foreground(s_lock_layer);
    /* 锁定、解锁都等现有按压释放，不能让同一次触摸串到另一层。 */
    lv_indev_t *indev = NULL;
    while ((indev = lv_indev_get_next(indev)))
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER &&
            lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) lv_indev_wait_release(indev);
    show_lock_hint(!s_locked);
    lv_display_trigger_activity(NULL);
    if (s_locked && svc_power_low_power_set(true) != ESP_OK)
        ESP_LOGW(TAG, "screen locked, power mode unavailable");
}

#define SLIDE_MS          (250)

/* 壁纸张数来自运行时素材目录。无可用壁纸时不创建轮播和切换手势，显示纯色底。 */
static uint16_t s_wp_count;

/* 壁纸索引跨页面重建不保留（设计决定：不记住、重启回第一张）。它是 static
   而不是 svc 设置项，因为这是纯展示状态、不持久化。 */
static uint16_t s_wallpaper_idx;

/* A/B 两个 image 对象轮换做平移动画：A 是当前显示的，B 是滑进来的那张。
   动画结束后交换角色。 */
static lv_obj_t *s_img_a;
static lv_obj_t *s_img_b;
static bool      s_sliding;

/* 本页自己删的那次，广播回来时要跳过一遍。

   svc_assets_delete() 会广播 APP_EVT_ASSETS_CHANGED —— 它必须广播，因为删除的
   调用方不一定是本页。但本页删完是同步重建的（那条路知道 victim 编号，能停在正确
   位置），于是紧接着的广播会让它再重建一次：白付两三张图约 150 ms 的解码，屏幕
   上是一次说不清原因的停顿。

   一次性标志而不是「比较张数」之类的推断：那类判断在「删一张同时又收到一张」时会
   得出错的结论。 */
static bool      s_skip_next_assets_notify;

static uint16_t wrap_next(uint16_t idx)
{
    return (uint16_t)((idx + 1u) % s_wp_count);
}

static uint16_t wrap_prev(uint16_t idx)
{
    return (uint16_t)((idx + s_wp_count - 1u) % s_wp_count);
}

/* 在壁纸切换动画结束后预取两侧邻居，避免同步解码占用该动画的帧预算。
   少于三张时可能重复预取，缓存命中由 prefetch 处理。 */
static void prefetch_neighbors(void)
{
    if (s_wp_count < 2) {
        return;
    }
    ui_wallpaper_prefetch(wrap_next(s_wallpaper_idx));
    ui_wallpaper_prefetch(wrap_prev(s_wallpaper_idx));
}

static void slide_done_cb(lv_anim_t *a)
{
    (void)a;
    /* B 滑到了屏幕中央，它现在就是「当前」那张；交换指针，下次再用 B 当新的。 */
    lv_obj_t *tmp = s_img_a;
    s_img_a = s_img_b;
    s_img_b = tmp;
    s_sliding = false;

    /* 顺着刚才的方向再暖一张。这是「相邻滑动永不等解码」的全部机制：连续往一个
       方向划时，下一张总是在上一次动画结束时就已经解好了。 */
    prefetch_neighbors();
}

static void slide_to(uint16_t next_idx, bool from_right)
{
    if (s_sliding || !s_img_a || !s_img_b) {
        return;
    }

    /* 缓存里没有（跳着看，或者上一张解码失败）就在这里同步解，代价是这次滑动
       前卡一下 —— 比不动好。解不出来（坏 bank）直接放弃这次切换：留在当前那张
       比换成一个空的 lv_image 好，后者是一块纯色区域，看起来像屏幕坏了。 */
    const lv_image_dsc_t *next = ui_wallpaper_at(next_idx);
    if (!next) {
        return;
    }

    s_sliding = true;
    s_wallpaper_idx = next_idx;

    lv_image_set_src(s_img_b, next);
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
    if (lv_lib_sheet_is_moving(s_sheet)) {
        return;
    }
    /* 面板打开时横向手势整体忽略：只留向上关闭。这样模糊背景不必在滑动中重算。 */
    if (!lv_lib_sheet_is_home(s_sheet)) {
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
        slide_to(wrap_next(s_wallpaper_idx), true);
        break;
    case LV_DIR_RIGHT:  /* 手指往右划 -> 看上一张 */
        slide_to(wrap_prev(s_wallpaper_idx), false);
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

    /* load 只数目录不解码（很便宜），所以进出首页重复调它没有代价。第一张的解码
       发生在下面的 ui_wallpaper_at()，且如果它还在缓存里（从 GIF 页返回的情形）
       连那次也省掉。 */
    s_wp_count = ui_wallpaper_load();
    if (s_wp_count == 0) {
        return;
    }

    const lv_image_dsc_t *first = ui_wallpaper_at(s_wallpaper_idx);
    if (!first) {
        /* 第一张解不出来（坏 bank）。往后找一张能用的，全都不行才放弃 —— 16 张
           里坏一张的时候，剩下的仍然该能看，比整个页面退化成纯色底好。 */
        for (uint16_t i = 1; i < s_wp_count && !first; i++) {
            first = ui_wallpaper_at(i);
            if (first) {
                s_wallpaper_idx = i;
            }
        }
        if (!first) {
            ESP_LOGW(TAG, "%u stills, none decodable", s_wp_count);
            s_wp_count = 0;
            return;
        }
    }

    s_img_a = lv_image_create(screen);
    lv_image_set_src(s_img_a, first);
    lv_obj_set_align(s_img_a, LV_ALIGN_CENTER);
    lv_obj_set_x(s_img_a, 0);
    lv_obj_remove_flag(s_img_a, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    /* B 先停在屏幕右侧外面等着。 */
    s_img_b = lv_image_create(screen);
    lv_image_set_src(s_img_b, first);
    lv_obj_set_align(s_img_b, LV_ALIGN_CENTER);
    lv_obj_set_x(s_img_b, SCREEN_W);
    lv_obj_remove_flag(s_img_b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_add_event_cb(screen, gesture_cb, LV_EVENT_GESTURE, NULL);

    /* 邻居在这里就暖好，第一次滑动才不用等解码。建页时已经在付第一张的解码，
       多两张让首页首次显示晚约 100 ms —— 而那段时间屏幕上是启动页的收尾动画。 */
    prefetch_neighbors();
}

/*
 * 素材目录变了之后，把两个 image 和手势回调整个重建一遍，并尽量停在 want_idx。
 *
 * 为什么必须重建而不是只 set_src：张数可能变成 0（删光了），那时该露纯色底而不是
 * 留两个空 image；而且两个 image 此刻绑着 ui_wallpaper_invalidate() 刚释放掉的
 * PSRAM，LVGL 下一次重绘就会读到野指针。
 *
 * want_idx 越界时退到最后一张。删掉一张之后停在原编号（也就是被删那张后面那张，
 * 因为编号前移了）而不是回到第 0 张：连删几张时每次跳回开头会让这个操作很难用。
 *
 * 必须在 LVGL 任务里调。
 */
static void rebuild_wallpapers(uint16_t want_idx)
{
    lv_obj_t *screen = s_screen;
    if (!screen) return;

    if (s_img_a) {
        lv_obj_delete(s_img_a);
        lv_obj_delete(s_img_b);
        s_img_a = NULL;
        s_img_b = NULL;
        /* 手势回调挂在 screen 上，screen 没被销毁所以它还在。不摘掉的话
           build_wallpapers 会再挂一份，表现是一次手势切两张。 */
        lv_obj_remove_event_cb(screen, gesture_cb);
    }

    ui_wallpaper_invalidate();
    build_wallpapers(screen);   /* 它自己会重挂 gesture_cb，并停在第 0 张 */

    if (s_wp_count) {
        uint16_t want = want_idx < s_wp_count ? want_idx
                                             : (uint16_t)(s_wp_count - 1);
        const lv_image_dsc_t *dsc = ui_wallpaper_at(want);
        if (dsc) {
            s_wallpaper_idx = want;
            lv_image_set_src(s_img_a, dsc);
            lv_image_set_src(s_img_b, dsc);
            prefetch_neighbors();
        }
    }

    /* 新建的两个 image 排在 screen 子对象的末尾，会盖住抽屉（build 里抽屉是后建
       的，所以本来在它们上面）。挪回背景层，顺序和 build 一致。 */
    if (s_img_a) {
        lv_obj_move_background(s_img_b);
        lv_obj_move_background(s_img_a);
    }
}

/* ---------------- 删除入口（产品需求 3：只要接口可调用） ---------------- */

uint16_t ui_page_home_wallpaper_index(void)
{
    return s_wallpaper_idx;
}

esp_err_t ui_page_home_delete_current_wallpaper(void)
{
    /* s_img_a 是「在首页上且有壁纸在显示」的判据：0 张时 build_wallpapers 直接
       返回，两个 image 都没建。 */
    if (!s_img_a) {
        return ESP_ERR_NOT_FOUND;
    }
    /* 动画进行中不删：s_wallpaper_idx 已经指向目标那张，而屏幕上还是旧的 ——
       此刻「当前这张」是哪张说不清楚。等 250 ms 的事。 */
    if (s_sliding) {
        return ESP_ERR_INVALID_STATE;
    }

    uint16_t victim = s_wallpaper_idx;

    /* 删除前设置一次性通知标志，避免本地同步重建后再被目录事件重复刷新。
       生产事件由 event loop 分发；标志与页面状态均在显示锁下访问。 */
    s_skip_next_assets_notify = true;
    esp_err_t err = svc_assets_delete_nth_of_kind(ASSET_KIND_IMAGE, victim);
    if (err != ESP_OK) {
        /* 没删成也就没广播，标志得自己收回来，否则下一次真的「素材变了」会被吃掉。 */
        s_skip_next_assets_notify = false;
        ESP_LOGW(TAG, "delete #%u failed: %s", victim, esp_err_to_name(err));
        return err;
    }

    rebuild_wallpapers(victim);
    ESP_LOGI(TAG, "wallpaper #%u deleted, %u left", victim, s_wp_count);
    return ESP_OK;
}

/* 长按抽屉视口执行用户映射（默认进入 GIF）。
   抽屉打开或拖动中不触发；视口覆盖 screen，长按回调须挂在视口上。 */
static void long_press_cb(lv_event_t *e)
{
    if (!s_sheet || !s_screen || lv_display_get_screen_loading(NULL) ||
        lv_obj_get_screen(lv_event_get_target_obj(e)) != s_screen) return;
    if (ui_page_home_is_locked() || ui_asset_picker_active() ||
        !lv_lib_sheet_is_home(s_sheet) || lv_lib_sheet_is_moving(s_sheet) || s_sliding) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (indev) lv_indev_wait_release(indev);
    home_action(SVC_GESTURE_HOME_HOLD);
}

static void menu_home(void)
{
    lv_lib_sheet_set_position(s_sheet, LV_LIB_SHEET_POS_HOME, true);
}

void ui_page_home_open_app_hall(void)
{
    if(!s_sheet)return;
    lv_lib_sheet_set_position(s_sheet,LV_LIB_SHEET_POS_BOTTOM,false);
    ui_menu_host_set_active(true);
    (void)ui_menu_host_push(&ui_menu_games_view);
}

static void menu_swipe(bool enabled)
{
    /* 只约束触摸滚动；成功按钮/倒计时仍可程序化收回 Home。 */
    if (s_sheet) lv_obj_set_scroll_dir(s_sheet, enabled ? LV_DIR_VER : LV_DIR_NONE);
}

static void sheet_state(lv_obj_t *sheet, lv_lib_sheet_state_t state)
{
    if (sheet != s_sheet) return;
    if (s_open_transfer_pending)
        ESP_LOGI(TAG, "transfer navigation: sheet state=%d y=%ld", (int)state,
                 (long)lv_obj_get_scroll_y(sheet));
    ui_menu_host_set_active(state == LV_LIB_SHEET_SETTLED_BOTTOM);
    if (state == LV_LIB_SHEET_SETTLED_HOME) {
        s_open_transfer_pending = false;
        ui_menu_host_reset();
    } else if (state == LV_LIB_SHEET_SETTLED_TOP) {
        s_open_transfer_pending = false;
        ui_page_home_panel_sync_settings();
    } else if (state == LV_LIB_SHEET_SETTLED_BOTTOM && s_open_transfer_pending) {
        s_open_transfer_pending = false;
        if (ui_menu_host_push(&ui_menu_transfer_view) != ESP_OK)
            ESP_LOGE(TAG, "transfer view could not be opened");
    }
}

static void open_transfer(void)
{
    if (!s_sheet || s_open_transfer_pending || lv_lib_sheet_is_moving(s_sheet)) return;
    s_open_transfer_pending = true;
    ESP_LOGI(TAG, "transfer navigation requested: y=%ld",
             (long)lv_obj_get_scroll_y(s_sheet));
    /* 快捷栏和菜单复用同一 View；只在 BOTTOM 停稳后启动接收业务。 */
    lv_lib_sheet_set_position(s_sheet, LV_LIB_SHEET_POS_BOTTOM, true);
}

#if CONFIG_TINYRT_TEST_CONSOLE
/* 在 LVGL 任务执行，复用真实快捷入口和取消按钮的回调。 */
void ui_page_home_test_menu(void)
{
    if (!s_sheet) return;
    if (s_locked) lock_toggle();
    ui_menu_host_reset();
    ui_menu_root_reset();
    lv_lib_sheet_set_position(s_sheet, LV_LIB_SHEET_POS_BOTTOM, false);
    ui_menu_host_set_active(true);
}
void ui_page_home_test_transfer(int action)
{
    if (!s_sheet) return;
    if (action == 0) lv_lib_sheet_set_position(s_sheet, LV_LIB_SHEET_POS_TOP, true);
    else if (action == 1) open_transfer();
    else if (action == 2) ui_menu_transfer_test_cancel();
}
#endif

static void build(lv_obj_t *screen)
{
    s_screen = screen;
    s_open_transfer_pending = false;
    ui_style_screen(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_wallpapers(screen);

    /* 抽屉是滚动视口，控件要放进它的 content 容器，不能直接挂在视口上——
       视口的直接子对象都是吸附点。 */
    s_sheet = lv_lib_sheet_create(screen, lv_display_get_vertical_resolution(NULL));
    if (!s_sheet) {
        ESP_LOGE(TAG, "sheet allocation failed");
        return;
    }
    /* 返回的背板对象这里不留：面板的状态更新走 ui_page_home_panel_set_* 那几个
       函数，它们自己持有需要的指针（见 ui_page_home_panel.c 顶部）。 */
    ui_page_home_panel_create(lv_lib_sheet_get_top_content(s_sheet), open_transfer);
    if (ui_menu_host_create(lv_lib_sheet_get_bottom_content(s_sheet), menu_home) != ESP_OK)
        ESP_LOGE(TAG, "menu allocation failed");
    ui_menu_host_set_swipe_cb(menu_swipe);
    lv_lib_sheet_set_state_cb(s_sheet, sheet_state);

    lv_obj_add_event_cb(s_sheet, long_press_cb, LV_EVENT_LONG_PRESSED, NULL);
}

bool ui_page_home_lock(void)
{
    if (!s_sheet || s_sliding || lv_lib_sheet_is_moving(s_sheet)) return false;
    if (s_locked) return true;
    ui_asset_picker_close();
    ui_menu_host_reset();
    lv_lib_sheet_set_position(s_sheet, LV_LIB_SHEET_POS_HOME, false);
    lock_toggle();
    return s_locked;
}

static void destroy(void)
{
    if (s_locked) (void)svc_power_low_power_set(false);
    lv_timer_set_period(lv_display_get_refr_timer(NULL), LV_DEF_REFR_PERIOD);
    ui_asset_picker_destroy();
    s_lock_layer = s_lock_badge = s_lock_icon = NULL;
    s_locked = false;
    s_open_transfer_pending = false;
    lv_lib_sheet_set_state_cb(s_sheet, NULL);
    ui_menu_host_destroy();
    /* screen 及其子对象由页面管理器销毁，这里只负责把指针清空，
       否则电量 setter 之类的回调会写到野指针上。 */
    s_sheet = NULL;
    s_screen = NULL;
    s_img_a = NULL;
    s_img_b = NULL;
    s_sliding = false;
    s_skip_next_assets_notify = false;
    /* 解好的壁纸**不**在这里释放：它们是常驻的，下次建首页 ui_wallpaper_load()
       直接复用（否则每次从 GIF 页返回都要重解约 150 ms）。1.27 MB 常占，换的是
       首页进出零解码。真要换图的路径是显式的 unload + load。 */
    ui_page_home_panel_reset();
}

static void picker_closed(uint16_t index, bool changed)
{
    (void)changed;
    if (s_sheet) rebuild_wallpapers(index);
}

static void home_action(svc_settings_gesture_t gesture)
{
    switch (svc_settings_action_get(gesture)) {
    case SVC_ACTION_DELETE_IMAGE:
        ui_asset_picker_open(ASSET_KIND_IMAGE, s_wallpaper_idx, picker_closed);
        break;
    case SVC_ACTION_LOCK_SCREEN: lock_toggle(); break;
    case SVC_ACTION_SHOW_GIF: lv_lib_pm_push("gif"); break;
    default: break;
    }
}

static void on_notify(int id, const void *data)
{
    if (id == UI_NOTIFY_KEY_SHORT || id == UI_NOTIFY_KEY_DOUBLE || id == UI_NOTIFY_KEY_LONG) {
        if (ui_page_home_is_locked()) {
            if (id == UI_NOTIFY_KEY_LONG) lock_toggle();
            else lock_hint();
            return;
        }
        if (ui_asset_picker_active()) {
            if (id == UI_NOTIFY_KEY_SHORT) ui_asset_picker_close();
            return;
        }
        if (!s_sheet || lv_lib_sheet_is_moving(s_sheet) || s_sliding) return;
        if (id == UI_NOTIFY_KEY_SHORT) {
            if (!ui_menu_host_back() && !lv_lib_sheet_is_home(s_sheet))
                lv_lib_sheet_set_position(s_sheet, LV_LIB_SHEET_POS_HOME, true);
        } else if (lv_lib_sheet_is_home(s_sheet) && !s_open_transfer_pending) {
            home_action(id == UI_NOTIFY_KEY_LONG ? SVC_GESTURE_KEY_LONG : SVC_GESTURE_KEY_DOUBLE);
        }
        return;
    }
    ui_menu_host_notify(id, data);

    if (id == UI_NOTIFY_ASSETS_CHANGED) {
        if (ui_asset_picker_active()) {
            ui_asset_picker_assets_changed();
            return;
        }
        /* 蓝牙传进来一张新壁纸（或删掉了一张）。和删除路径要做的事完全一样，
           复用同一个重建函数。停在原编号：新素材追加在末尾，用户眼前那张编号
           没变；而它自己会处理「0 张 -> 刚传进第一张」（那时 s_img_a 是 NULL，
           重建后就有了）。

           动画进行中不重建：两个 image 正被 lv_anim 平移，删掉它们等于让动画写
           野指针。跳过这一次，等下次进首页 build 时会读到新目录。 */
        if (s_skip_next_assets_notify) {
            s_skip_next_assets_notify = false;   /* 本页刚删的那次，已经重建过了 */
            return;
        }
        if (!s_sliding) {
            rebuild_wallpapers(s_wallpaper_idx);
        }
        return;
    }

    if (id != UI_NOTIFY_LANG_CHANGED) {
        return;
    }

    /* 面板里全是图标和数字，没有 i18n 文本；调一下保持和其它页面一致，
       以后加了带 i18n key 的 label 也不用再想起来补。 */
    if (s_screen) ui_retranslate(s_screen);
}

const lv_lib_pm_page_t ui_page_home = {
    .name = "home",
    .build = build,
    .destroy = destroy,
    .on_notify = on_notify,
};
