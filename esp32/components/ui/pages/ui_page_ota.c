#include "ui_page_ota.h"

#include <inttypes.h>
#include <stdio.h>

#include "ui_helpers.h"
#include "ui_notify.h"
#include "svc_ota.h"

/*
 * 进度刷新周期。200 ms 而不是每帧：这一页要显示的只有一个百分比和一个字节数，
 * 人眼分辨不出比这更快的更新，而每次刷新都要重排 label（文字宽度变了）。
 *
 * 这个轮询不违反 R4.1 —— svc_ota_status_get() 只是个带互斥的结构体拷贝，不碰
 * 任何总线。为什么进度不走 app_ui_post 的数据队列，见 svc_ota.h 顶部。
 */
#define OTA_POLL_PERIOD_MS  (200)

#define PROGRESS_WIDTH      (300)

/* 已收字节数显示成 MB 的分母。用 1024*1024 而不是 1e6：和 idf.py 打印的镜像
   大小对得上，方便直接比对「传了多少 / 一共多大」。 */
#define BYTES_PER_MB        (1024.0f * 1024.0f)

static lv_obj_t   *s_state_label;
static lv_obj_t   *s_detail_label;
static lv_obj_t   *s_bar;
static lv_obj_t   *s_reboot_btn;
static lv_timer_t *s_poll_timer;

/* 上一次画上去的状态。只在变化时才动控件：这一页每 200 ms 醒一次，而绝大多数
   次醒来什么都没变（比如一直在等对端），无条件 set_text 会让 LVGL 每次都把
   label 标脏、重排、重绘。

   connected 也要参与比较：它会改 WAITING 那一行的措辞（「等待发送端」vs
   「发送端已连接」），而连上的那一刻 state 和 received 都没变，只看那两个
   会漏掉这次重画。 */
static svc_ota_state_t s_drawn_state = -1;
static uint32_t        s_drawn_received = UINT32_MAX;
static bool            s_drawn_connected;

static lv_i18n_key_t state_key(const svc_ota_status_t *st)
{
    switch (st->state) {
    case SVC_OTA_STATE_WAITING:
        /* 已连接但还没 START：这是两个不同的等待，分开说，否则用户不知道「连上了
           没有」——而那正是排查 PC 端问题时第一个要确认的事。 */
        return st->connected ? LV_I18N_OTA_CONNECTED : LV_I18N_OTA_WAITING;
    case SVC_OTA_STATE_RECEIVING: return LV_I18N_OTA_RECEIVING;
    case SVC_OTA_STATE_SUCCESS:   return LV_I18N_OTA_SUCCESS;
    case SVC_OTA_STATE_FAILED:    return LV_I18N_OTA_FAILED;
    case SVC_OTA_STATE_IDLE:
    default:                      return LV_I18N_OTA_IDLE;
    }
}

/* 第二行：随状态换内容的动态文本。刻意用 ui_label()（不打 i18n 标记）——
   ui_retranslate() 会拿词条覆盖掉这里的动态内容。语言切换时由 on_notify
   里的一次强制重画来更新。 */
static void detail_update(const svc_ota_status_t *st)
{
    char buf[64];

    switch (st->state) {
    case SVC_OTA_STATE_RECEIVING:
        if (st->total > 0) {
            snprintf(buf, sizeof(buf), "%.2f / %.2f MB",
                     (float)st->received / BYTES_PER_MB,
                     (float)st->total / BYTES_PER_MB);
        } else {
            /* 对端没声明总长度：只能报已收多少，不能编一个百分比出来。 */
            snprintf(buf, sizeof(buf), "%.2f MB", (float)st->received / BYTES_PER_MB);
        }
        break;
    case SVC_OTA_STATE_SUCCESS:
        snprintf(buf, sizeof(buf), "%.2f MB", (float)st->received / BYTES_PER_MB);
        break;
    case SVC_OTA_STATE_FAILED:
        /* 把 esp_err_t 的数值直接摆出来：这一页是调试入口，一个能对着
           esp_err_to_name() 查的数字比一句「失败了」有用得多。 */
        snprintf(buf, sizeof(buf), "err 0x%x", (unsigned)st->err);
        break;
    default:
        buf[0] = '\0';
        break;
    }
    lv_label_set_text(s_detail_label, buf);
}

static void redraw(const svc_ota_status_t *st)
{
    lv_label_set_text(s_state_label, _(state_key(st)));
    /* 状态文本是本地化的，字体要跟着语言走（见 ui_fonts.h）。手工 set_text 之后
       补一次 tag：ui_retranslate() 才会在切语言时把字体换对。 */
    ui_i18n_tag(s_state_label, state_key(st), UI_FONT_ROLE_BODY);

    detail_update(st);

    /* 进度条只在「知道总长度且在收」时有意义。其它情况隐藏而不是画成 0%：
       一个停在 0 的进度条看起来像卡住了。 */
    if (st->state == SVC_OTA_STATE_RECEIVING && st->total > 0) {
        lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
        /* 先算成 0-100 再塞进 bar：received 能到几 MB，乘 100 会溢出 uint32。 */
        uint32_t percent = (uint32_t)((uint64_t)st->received * 100 / st->total);
        lv_bar_set_value(s_bar, (int32_t)percent, LV_ANIM_OFF);
    } else if (st->state == SVC_OTA_STATE_SUCCESS) {
        lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
        lv_bar_set_value(s_bar, 100, LV_ANIM_OFF);
    } else {
        lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
    }

    /* 重启按钮只在真的有新固件等着时出现：其它状态下按它只是白重启一次
       （svc_ota_reboot() 也会拒绝，但让一个按不动的按钮摆在那里更糟）。 */
    if (st->state == SVC_OTA_STATE_SUCCESS) {
        lv_obj_remove_flag(s_reboot_btn, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_reboot_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

static void poll_cb(lv_timer_t *timer)
{
    (void)timer;

    svc_ota_status_t st;
    if (svc_ota_status_get(&st) != ESP_OK) {
        return;
    }

    /* connected 的变化会改 WAITING 的措辞，所以三个字段一起比。 */
    bool changed = (st.state != s_drawn_state) ||
                   (st.received != s_drawn_received) ||
                   (st.connected != s_drawn_connected);
    if (!changed) {
        return;
    }
    s_drawn_state     = st.state;
    s_drawn_received  = st.received;
    s_drawn_connected = st.connected;

    redraw(&st);
}

static void reboot_cb(lv_event_t *e)
{
    (void)e;
    /* 不返回。失败（状态不是 SUCCESS）时按钮本来就是隐藏的，走不到这里。 */
    svc_ota_reboot();
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    /* pop 而不是 goto("settings")：这一页是从设置页 push 进来的。 */
    if (lv_lib_pm_can_pop()) {
        lv_lib_pm_pop();
    } else {
        lv_lib_pm_goto("settings");
    }
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);

    lv_obj_t *title = ui_title(screen, LV_I18N_OTA_TITLE);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 40);

    s_state_label = ui_i18n_label(screen, LV_I18N_OTA_IDLE);
    lv_obj_align(s_state_label, LV_ALIGN_CENTER, 0, -60);

    s_detail_label = ui_label(screen, "");
    lv_obj_align(s_detail_label, LV_ALIGN_CENTER, 0, -20);

    s_bar = lv_bar_create(screen);
    lv_obj_set_size(s_bar, PROGRESS_WIDTH, 12);
    lv_bar_set_range(s_bar, 0, 100);
    lv_bar_set_value(s_bar, 0, LV_ANIM_OFF);
    lv_obj_align(s_bar, LV_ALIGN_CENTER, 0, 20);
    lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);

    s_reboot_btn = ui_button(screen, LV_I18N_OTA_REBOOT, reboot_cb, NULL);
    lv_obj_align(s_reboot_btn, LV_ALIGN_CENTER, 0, 70);
    lv_obj_add_flag(s_reboot_btn, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *back_btn = ui_button(screen, LV_I18N_BACK, back_cb, NULL);
    lv_obj_align(back_btn, LV_ALIGN_CENTER, 0, 140);

    /*
     * 进页面就开通道。放在 build() 末尾（控件都建好之后）是因为 ble_ota_start()
     * 会拉起 host 任务，那之后 sink 回调随时可能被调 —— 虽然它们只改 svc 里的
     * 状态、不碰 LVGL，但让「界面已经能显示」先成立，出错时才有地方显示错误。
     */
    esp_err_t err = svc_ota_enable();

    /* 强制第一次重画：轮询要 200 ms 后才醒，而进页面时该看到的是「等待发送端」，
       不是初始化时那个 OTA_IDLE。 */
    s_drawn_state    = -1;
    s_drawn_received = UINT32_MAX;
    svc_ota_status_t st;
    if (svc_ota_status_get(&st) == ESP_OK) {
        redraw(&st);
    }
    (void)err;      /* 失败已经反映在 status 里（FAILED + err），不用另外报 */

    s_poll_timer = lv_timer_create(poll_cb, OTA_POLL_PERIOD_MS, NULL);
}

static void destroy(void)
{
    if (s_poll_timer) {
        lv_timer_delete(s_poll_timer);
        s_poll_timer = NULL;
    }

    /*
     * 离开页面就把射频和 RAM 还回去。传输进行中离开会作废这次传输 —— 这是刻意的：
     * 后台悄悄继续传，用户既看不到进度也不知道什么时候能重启，而 BLE 一直开着又
     * 是实打实的功耗。已经 SUCCESS 的情况不受影响（启动分区早就切好了）。
     */
    svc_ota_disable();

    s_state_label  = NULL;
    s_detail_label = NULL;
    s_bar          = NULL;
    s_reboot_btn   = NULL;
    /* 下次进来强制重画。 */
    s_drawn_state    = -1;
    s_drawn_received = UINT32_MAX;
}

static void on_notify(int id, const void *data)
{
    (void)data;
    if (id != UI_NOTIFY_LANG_CHANGED) {
        return;
    }
    ui_retranslate(lv_screen_active());
    /* ui_retranslate() 管得了打过标记的 label，管不了 s_detail_label 的动态文本
       （它刻意没打标记）。强制下一次轮询重画，把那行也换成新语言下该有的样子。 */
    s_drawn_state    = -1;
    s_drawn_received = UINT32_MAX;
}

const lv_lib_pm_page_t ui_page_ota = {
    .name = "ota",
    .build = build,
    .destroy = destroy,
    .on_notify = on_notify,
};
