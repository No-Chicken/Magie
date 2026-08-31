/*
 * ui_page_gif —— 全屏播放 storage 分区里那段动画的页面。
 *
 * 页面上没有任何交互控件，只有长按退出。这是从性能预算倒推的设计：320² 一帧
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
#include "gif_player.h"

#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "ui_gif";

/* 当前布局：storage 分区 offset 0 一个槽。将来手机通过蓝牙传进来的 bank 写在
   同一个地方，所以这里不需要跟着改。 */
#define GIF_BANK_OFFSET     (0u)

/* 落后超过一帧预算就重新对基准，不再试图追。不加这个的话，一旦设备跟不上，
   target 会永远落在过去，每帧的 period 都被压到 1 ms，退化成全速播放 ——
   那正是「一闪就播完」的成因，而且比单纯掉速更难看。 */
#define GIF_RESYNC_SLACK_US (40000)

static gif_player_t s_player;
static bool         s_player_open;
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
    uint32_t want_ms = gif_player_loop_ms(&s_player);

    ESP_LOGI(TAG, "loop %u: %ux%u %u frames, want %u ms got %u ms "
                  "(speed %d.%02d), late %u, decode avg %u us",
             (unsigned)s_last_loops,
             gif_player_width(&s_player), gif_player_height(&s_player),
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
    if (gif_player_decode_next(&s_player, &delay_ms) != ESP_OK) {
        /* 解码失败通常意味着 bank 有问题（传输截断、格式不符）。继续按原节奏
           重试同一帧会刷满日志，所以停掉定时器，画面停在上一帧，长按仍然能
           退出。 */
        ESP_LOGE(TAG, "decode failed, stopping playback");
        lv_timer_pause(t);
        return;
    }

    lv_obj_invalidate(s_canvas);

    s_loop_frames++;
    s_loop_decode_us += gif_player_last_decode_us(&s_player);

    uint32_t loops = gif_player_loops(&s_player);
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

/* 退出。用 pop 而不是 goto("home")：进来的时候是 push，pop 才是对称的那一半，
   而且这样以后从别的页面进来也能回到正确的地方。
   dir 由调用方给：长按没有方向，交给 pop 自己的语义（向右）；左右滑必须跟着
   手指走，否则画面朝手指的反方向跑。 */
static void leave(lv_lib_pm_dir_t dir)
{
    if (lv_lib_pm_can_pop()) {
        lv_lib_pm_pop_dir(dir);
    } else {
        lv_lib_pm_goto_dir("home", dir);
    }
}

static void long_press_cb(lv_event_t *e)
{
    (void)e;
    leave(LV_LIB_PM_DIR_AUTO);
}

/* 左右滑也能退出，和充电页同一套手势语言。全屏播放时屏上没有任何提示，用户的
   第一反应通常是滑一下而不是长按，所以两条路都留着（占位文字仍然写「长按退出」，
   因为那时候屏上有地方写字）。 */
static void gesture_cb(lv_event_t *e)
{
    (void)e;
    lv_dir_t gesture = lv_indev_get_gesture_dir(lv_indev_active());
    if (gesture != LV_DIR_LEFT && gesture != LV_DIR_RIGHT) {
        return;
    }
    leave(gesture == LV_DIR_LEFT ? LV_LIB_PM_DIR_LEFT : LV_LIB_PM_DIR_RIGHT);
}

/* 分区里没有 bank 时的样子。这是出厂设备的正常状态（手机还没传过东西），
   所以要画个能看懂的占位，而不是黑屏或者崩。长按照样能退出。 */
static void build_placeholder(lv_obj_t *screen)
{
    lv_obj_t *msg = ui_i18n_label(screen, LV_I18N_GIF_NONE);
    lv_obj_center(msg);

    lv_obj_t *hint = ui_i18n_label(screen, LV_I18N_GIF_EXIT_HINT);
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, 40);
}

static void build(lv_obj_t *screen)
{
    /* 底色用白：转换工具默认把 GIF 的透明区域合成到白底（tools/
       gif_to_bank_compressed.py 的 --bg），素材四周的留白要和它一致，
       否则原生尺寸居中之后会看到一圈色差。 */
    lv_obj_set_style_bg_color(screen, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    /* 长按挂在 screen 上，所以 screen 必须可点击。这个页面上没有抽屉视口
       （lv_lib_sheet 那个会盖掉 screen 的点击），所以直接挂就行。 */
    lv_obj_add_flag(screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen, long_press_cb, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_add_event_cb(screen, gesture_cb, LV_EVENT_GESTURE, NULL);

    esp_err_t err = gif_player_open(&s_player, GIF_BANK_OFFSET);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no playable bank (%s), showing placeholder",
                 esp_err_to_name(err));
        build_placeholder(screen);
        return;
    }
    s_player_open = true;

    /* canvas 直接绑播放器的帧缓冲，不走 lv_image_set_src()：后者会进解码器的
       open/close 路径，而我们手里已经是解好的 RGB565 了。
       素材按原生尺寸居中，不上采样 —— 实测 466² 拉伸后解码 37.4 + 渲染 20.2
       = 57.6 ms，超出 40 ms 预算 44%，而那 2.1 倍像素换不到任何细节。 */
    s_canvas = lv_canvas_create(screen);
    lv_canvas_set_buffer(s_canvas, gif_player_frame_buf(&s_player),
                         gif_player_width(&s_player),
                         gif_player_height(&s_player),
                         LV_COLOR_FORMAT_RGB565);
    lv_obj_center(s_canvas);
    /* canvas 不可点击，否则长按落在它上面就传不到 screen。 */
    lv_obj_remove_flag(s_canvas, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_target_us      = esp_timer_get_time();
    s_loop_start_us  = s_target_us;
    s_loop_frames    = 0;
    s_loop_late      = 0;
    s_loop_decode_us = 0;
    s_last_loops     = 0;

    /* 首个周期给 1 ms：第一帧要尽快出来，之后每次回调自己算下一个周期。 */
    s_timer = lv_timer_create(frame_timer_cb, 1, NULL);
}

static void destroy(void)
{
    /* 定时器必须先删：它引用 s_canvas 和 s_player，而 screen 一销毁 s_canvas
       就是野指针了。 */
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
    }
    s_canvas = NULL;

    if (s_player_open) {
        /* 帧缓冲有 200~424 KiB，不释放的话进出几次就把 PSRAM 吃干了。 */
        gif_player_close(&s_player);
        s_player_open = false;
    }
}

static void on_notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        /* 只有占位文字需要跟着语言变；有动画在播的时候屏上没有 label，
           这一调用是安全的空操作。 */
        ui_retranslate(lv_screen_active());
    }
}

const lv_lib_pm_page_t ui_page_gif = {
    .name = "gif",
    .build = build,
    .destroy = destroy,
    .on_notify = on_notify,
};
