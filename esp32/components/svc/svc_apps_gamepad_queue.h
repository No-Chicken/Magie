#pragma once
#include <stdbool.h>
#include <stdint.h>
/* 外设手柄事件（Guest kind 8），由服务锁保护。每个事件都是完整状态：
 * buttons/flags 相同就覆盖队尾（摇杆合并），不同就追加（按键变化保序）；
 * 满了覆盖队尾，最多丢中间的短按，不会卡键。 */
typedef struct {
    uint32_t buttons;
    int32_t sticks, arg;   /* sticks=LX|LY<<8|RX<<16|RY<<24，arg=LT|RT<<8|flags<<16 */
    int64_t queued_us;
} svc_apps_pad_t;
typedef struct {
    svc_apps_pad_t events[8];
    uint32_t read, count;
    svc_apps_pad_t current;   /* 最新状态，不论是否订阅，供订阅即补发 */
    uint32_t held;            /* 切换应用时仍按住、尚未松开的键 */
} svc_apps_pad_queue_t;
#define SVC_APPS_PAD_CONNECTED (1 << 16)
static inline void svc_apps_pad_store(svc_apps_pad_queue_t *q, const svc_apps_pad_t *e, bool subscribed)
{
    q->current = *e;
    if (!subscribed) return;
    if (q->count) {
        svc_apps_pad_t *tail = &q->events[(q->read + q->count - 1) % 8];
        if (q->count == 8 || (tail->buttons == e->buttons && (tail->arg >> 16) == (e->arg >> 16))) {
            *tail = *e;
            return;
        }
    }
    q->events[(q->read + q->count++) % 8] = *e;
}
/* 规则与 KEY1 一致：held 中的位在松开前一律清零，松开后逐位解除屏蔽。 */
static inline uint32_t svc_apps_pad_mask(svc_apps_pad_queue_t *q, uint32_t buttons)
{
    q->held &= buttons;
    return buttons & ~q->held;
}
/* 新会话开始：清空旧事件并记下仍按住的键；外设已连接时返回 true 和要补发的当前状态。 */
static inline bool svc_apps_pad_begin(svc_apps_pad_queue_t *q, bool subscribed, svc_apps_pad_t *replay)
{
    q->read = q->count = 0;
    q->held = q->current.buttons;
    if (!subscribed || !(q->current.arg & SVC_APPS_PAD_CONNECTED)) return false;
    *replay = q->current;
    replay->buttons = svc_apps_pad_mask(q, replay->buttons);
    return true;
}
static inline bool svc_apps_pad_pop(svc_apps_pad_queue_t *q, svc_apps_pad_t *out)
{
    if (!q->count) return false;
    *out = q->events[q->read++ % 8];
    q->count--;
    out->buttons = svc_apps_pad_mask(q, out->buttons);
    return true;
}
