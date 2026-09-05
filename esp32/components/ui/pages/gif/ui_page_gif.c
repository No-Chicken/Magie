/*
 * ui_page_gif —— 全屏播放 storage 分区里那段动画的页面。
 *
 * 全屏时没有逐帧更新的控件，左右滑动换动画、长按退出：320² 一帧
 * 解码 ~17 ms + 渲染 ~11 ms = 28 ms，40 ms 的帧预算只剩 12 ms 给触摸和其它
 * timer，放不下第二个会重绘的东西。
 *
 * 解码和渲染都在 LVGL 任务里串行跑，没有第二个任务、没有双缓冲：
 *
 *   - 不撕裂是结构保证的，不是运气：解码整帧跑完才 invalidate，LVGL 渲染那一
 *     帧的时候缓冲是静止的。
 *   - 不开搬运任务是实测结论：bench 的 G2 档量过，搬运任务 + PSRAM 双缓冲让
 *     466² 从 37.5 掉到 28.1 fps（240² 从 134 掉到 104.7），而搬运任务的
 *     wait 只有 3 µs —— 它闲得很，掉的是 flash 和 PSRAM 共用 MSPI 总线的
 *     争抢。所以那条路要等真的需要重叠解码和渲染时再验。
 *
 * 播放层（components/gif_player）刻意不含时序逻辑，所有定时策略都在这个文件里。
 */
#include "ui_page_gif.h"

#include "ui_helpers.h"
#include "ui_notify.h"
#include "ui_asset_picker.h"
#include "svc_assets.h"
#include "asset_store.h"
#include "gif_player.h"

#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "ui_gif";

/* 落后超过一帧预算就重新对基准，不再试图追。不加这个的话，一旦设备跟不上，
   target 会永远落在过去，每帧的 period 都被压到 1 ms，退化成全速播放 ——
   那正是「一闪就播完」的成因，而且比单纯掉速更难看。 */
#define GIF_RESYNC_SLACK_US (40000)

static gif_player_t *s_player;
static lv_obj_t     *s_screen, *s_content;
static uint16_t      s_anim_index;
static lv_obj_t    *s_canvas;
static lv_timer_t  *s_timer;

/* 定时基准是「上一帧的目标时刻 + 这一帧的 delay」，不是「现在 + delay」：
   后者会把每帧的处理时间累积成漂移，播十秒就慢出好几帧。 */
static int64_t  s_target_us;

/* 每轮统计。有数字才知道「跟不上」是多少，不然只能说「看着好像有点卡」。 */
static int64_t  s_loop_start_us;
static uint32_t s_loop_frames;
static uint32_t s_loop_late;
static uint64_t s_loop_decode_us;
static uint32_t s_last_loops;

static void report_loop(void)
{
    if (!s_loop_frames) {
        return;
    }
    uint32_t got_ms = (uint32_t)((esp_timer_get_time() - s_loop_start_us) / 1000);
    uint32_t want_ms = gif_player_loop_ms(s_player);

    ESP_LOGI(TAG, "loop %u: %ux%u %u frames, want %u ms got %u ms "
                  "(speed %d.%02d), late %u, decode avg %u us",
             (unsigned)s_last_loops,
             gif_player_width(s_player), gif_player_height(s_player),
             (unsigned)s_loop_frames, (unsigned)want_ms, (unsigned)got_ms,
             /* 定点打印：日志走的是不带浮点的 vprintf 路径，%f 在有些配置下
                打不出来，而这个比值是判断跟没跟上的关键数字，不能碰运气。 */
             got_ms ? (int)(want_ms * 100 / got_ms / 100) : 0,
             got_ms ? (int)(want_ms * 100 / got_ms % 100) : 0,
             (unsigned)s_loop_late,
             (unsigned)(s_loop_decode_us / s_loop_frames));

    s_loop_start_us  = esp_timer_get_time();
    s_loop_frames    = 0;
    s_loop_late      = 0;
    s_loop_decode_us = 0;
}

static void frame_timer_cb(lv_timer_t *t)
{
    uint16_t delay_ms = 0;
    if (gif_player_decode_next(s_player, &delay_ms) != ESP_OK) {
        /* 解码失败通常意味着 bank 有问题（传输截断、格式不符）。继续按原节奏
           重试同一帧会刷满日志，所以停掉定时器，画面停在上一帧，长按仍然能
           退出。 */
        ESP_LOGE(TAG, "decode failed, stopping playback");
        lv_timer_pause(t);
        return;
    }

    lv_obj_invalidate(s_canvas);

    s_loop_frames++;
    s_loop_decode_us += gif_player_last_decode_us(s_player);

    uint32_t loops = gif_player_loops(s_player);
    if (loops != s_last_loops) {
        s_last_loops = loops;
        report_loop();
    }

    s_target_us += (int64_t)delay_ms * 1000;
    int64_t now = esp_timer_get_time();
    int64_t wait_us = s_target_us - now;

    if (wait_us <= 0) {
        s_loop_late++;
        if (-wait_us > GIF_RESYNC_SLACK_US) {
            s_target_us = now;
        }
        /* lv_timer 的周期是毫秒且 0 表示「每次 handler 都跑」，这里要的正是
           「尽快」，所以 1 ms 就是最快的合法表达。 */
        lv_timer_set_period(t, 1);
    } else {
        uint32_t ms = (uint32_t)(wait_us / 1000);
        lv_timer_set_period(t, ms ? ms : 1);
    }
}

static void stop_timer(void)
{
    if (s_timer) { lv_timer_delete(s_timer); s_timer = NULL; }
}

static void player_deleted(lv_event_t *e)
{
    /* 全局 destroy 先清指针，缓冲随 canvas 真正删除才释放，保留退场画面。 */
    gif_player_t *player = lv_event_get_user_data(e);
    gif_player_close(player);
    lv_free(player);
}

static void long_press_cb(lv_event_t *e)
{
    (void)e;
    if (!s_screen || lv_display_get_screen_loading(NULL) || ui_asset_picker_active()) return;
    lv_indev_t *indev = lv_indev_active();
    if (indev) lv_indev_wait_release(indev);
    if (lv_lib_pm_can_pop()) lv_lib_pm_pop();
    else lv_lib_pm_goto("home");
}

static void build_placeholder(lv_obj_t *screen)
{
    lv_obj_t *msg = ui_i18n_label(screen, LV_I18N_GIF_NONE);
    lv_obj_set_style_text_color(msg, lv_color_hex(0x303030), 0);
    lv_obj_center(msg);
    lv_obj_t *hint = ui_i18n_label(screen, LV_I18N_GIF_EXIT_HINT);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x303030), 0);
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, 40);
}

void ui_page_gif_reload(void)
{
    if (!s_screen || ui_asset_picker_active()) return;
    stop_timer();
    s_player = NULL;
    s_canvas = NULL;
    if (s_content) lv_obj_delete(s_content);
    s_content = lv_obj_create(s_screen);
    lv_obj_remove_style_all(s_content);
    lv_obj_set_size(s_content, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(s_content, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    asset_store_t directory;
    if (svc_assets_directory_get(&directory) != ESP_OK) {
        build_placeholder(s_content);
        return;
    }
    uint16_t count = asset_store_count_of_kind(&directory, ASSET_KIND_ANIM);
    if (s_anim_index >= count) s_anim_index = count ? count - 1 : 0;
    const asset_slot_t *slot = asset_store_nth_of_kind(&directory, ASSET_KIND_ANIM, s_anim_index);
    if (!slot) { build_placeholder(s_content); return; }
    gif_player_t *player = lv_malloc(sizeof(*player));
    if (!player) { build_placeholder(s_content); return; }
    esp_err_t err = gif_player_open(player, slot->offset);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: no playable bank (%s)", slot->name, esp_err_to_name(err));
        lv_free(player);
        build_placeholder(s_content);
        return;
    }
    uint16_t first_delay = 1;
    if (gif_player_decode_next(player, &first_delay) != ESP_OK) {
        gif_player_close(player);
        lv_free(player);
        build_placeholder(s_content);
        return;
    }
    s_player = player;
    s_canvas = lv_canvas_create(s_content);
    lv_canvas_set_buffer(s_canvas, gif_player_frame_buf(s_player),
                         gif_player_width(s_player), gif_player_height(s_player),
                         LV_COLOR_FORMAT_RGB565);
    lv_obj_center(s_canvas);
    lv_obj_remove_flag(s_canvas, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_canvas, player_deleted, LV_EVENT_DELETE, player);
    s_loop_start_us = esp_timer_get_time();
    s_target_us = s_loop_start_us + (int64_t)first_delay * 1000;
    s_loop_frames = 1;
    s_loop_late = 0;
    s_loop_decode_us = gif_player_last_decode_us(s_player);
    s_last_loops = 0;
    s_timer = lv_timer_create(frame_timer_cb, first_delay ? first_delay : 1, NULL);
}

static void picker_closed(uint16_t index, bool changed)
{
    (void)changed;
    s_anim_index = index;
    ui_page_gif_reload();
}

void ui_page_gif_open_delete(void)
{
    if (!s_screen || ui_asset_picker_active()) return;
    if (s_timer) lv_timer_pause(s_timer);
    ui_asset_picker_open(ASSET_KIND_ANIM, s_anim_index, picker_closed);
    if (!ui_asset_picker_active() && s_timer) {
        s_target_us = esp_timer_get_time();
        lv_timer_resume(s_timer);
    }
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    if (!s_screen || lv_display_get_screen_loading(NULL) || ui_asset_picker_active()) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    asset_store_t directory;
    if (svc_assets_directory_get(&directory) != ESP_OK) return;
    uint16_t count = asset_store_count_of_kind(&directory, ASSET_KIND_ANIM);
    if (count < 2) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT) s_anim_index = (s_anim_index + 1) % count;
    else if (dir == LV_DIR_RIGHT) s_anim_index = (s_anim_index + count - 1) % count;
    else return;
    lv_indev_wait_release(indev);
    ui_page_gif_reload();
}

static void build(lv_obj_t *screen)
{
    s_screen = screen;
    lv_obj_set_style_bg_color(screen, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen, long_press_cb, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_add_event_cb(screen, gesture_cb, LV_EVENT_GESTURE, NULL);
    ui_page_gif_reload();
}

static void destroy(void)
{
    ui_asset_picker_destroy();
    stop_timer();
    s_canvas = s_content = s_screen = NULL;
    s_player = NULL;
}

static void on_notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED) ui_retranslate(s_screen);
    else if (id == UI_NOTIFY_KEY_DOUBLE) ui_page_gif_open_delete();
    else if (id == UI_NOTIFY_ASSETS_CHANGED) {
        if (ui_asset_picker_active()) ui_asset_picker_assets_changed();
        else ui_page_gif_reload();
    }
}

const lv_lib_pm_page_t ui_page_gif = {
    .name = "gif",
    .build = build,
    .destroy = destroy,
    .on_notify = on_notify,
};
