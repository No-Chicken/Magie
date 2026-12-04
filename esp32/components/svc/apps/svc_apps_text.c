#include "svc_apps_text.h"
#include "acc_msg.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <string.h>

typedef struct {
    uint8_t source, field, length;
    uint8_t bytes[ACC_TEXT_MAX];
} text_event_t;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static text_event_t queue[4], current;
static unsigned head, count;
static bool enabled, readable, link_pending;
static int32_t latest_link;

/* 焦点只保留最新完整值；编辑事件合并，最后的值和 COMMIT 一定送达。 */
enum { EDIT_SOURCE_MASK = 0x0F, EDIT_COMMIT = 0x100, EDIT_CANCEL = 0x200, EDIT_FOCUS_LOST = 0x400,
       EDIT_INTERVAL_US = 50000, FOCUS_SECRET = 1, FOCUS_MULTILINE = 2 };
static struct {
    bool active, pending;
    uint32_t flags, max, arg;
    uint16_t rev, id, len;
    int16_t caret;
    int64_t last_us;
    uint8_t value[SVC_TEXT_FOCUS_MAX];
} focus;

static void wipe_focus_locked(void)
{
    volatile uint8_t *p = (volatile uint8_t *)&focus;
    uint16_t rev = focus.rev;
    for (size_t i = 0; i < sizeof(focus); ++i) p[i] = 0;
    focus.rev = rev;
}

void svc_apps_text_session(bool enable)
{
    portENTER_CRITICAL(&lock);
    enabled = enable;
    head = count = 0;
    link_pending = readable = false;
    memset(queue, 0, sizeof(queue));
    memset(&current, 0, sizeof(current));
    wipe_focus_locked();
    portEXIT_CRITICAL(&lock);
}

static int16_t clamp_caret(int32_t caret, uint32_t len)
{
    return (int16_t)(caret < 0 || (uint32_t)caret > len ? -1 : caret);
}

int32_t svc_apps_text_focus_state(uint32_t flags, uint32_t max, const char *text, uint32_t len,
                                  int32_t caret, uint16_t *rev)
{
    if (!max || max > SVC_TEXT_FOCUS_MAX || len > max || (len && !text)) return -1;
    portENTER_CRITICAL(&lock);
    int32_t result = -2;
    if (enabled) {
        wipe_focus_locked();
        focus.active = true;
        focus.flags = flags;
        focus.max = max;
        focus.len = (uint16_t)len;
        focus.caret = clamp_caret(caret, len);
        if (len) memcpy(focus.value, text, len);
        focus.id = ++focus.rev;
        *rev = focus.id;
        result = 0;
    }
    portEXIT_CRITICAL(&lock);
    return result;
}

int32_t svc_apps_text_set_state(const char *text, uint32_t len, int32_t caret, uint16_t *rev)
{
    portENTER_CRITICAL(&lock);
    int32_t result = -2;
    if (focus.active) {
        result = -1;
        if (len <= focus.max && (text || !len)) {
            memset(focus.value, 0, sizeof(focus.value));
            if (len) memcpy(focus.value, text, len);
            focus.len = (uint16_t)len;
            focus.caret = clamp_caret(caret, len);
            *rev = ++focus.rev;
            result = 0;
        }
    }
    portEXIT_CRITICAL(&lock);
    return result;
}

int32_t svc_apps_text_blur_state(void)
{
    portENTER_CRITICAL(&lock);
    int32_t rev = focus.active ? ++focus.rev : -1;
    wipe_focus_locked();
    portEXIT_CRITICAL(&lock);
    return rev;
}

int32_t svc_apps_text_value(void *dst, uint32_t capacity)
{
    portENTER_CRITICAL(&lock);
    int32_t result = -2;
    if (focus.active) {
        result = -4;
        if (capacity >= focus.len && (dst || !focus.len)) {
            if (focus.len) memcpy(dst, focus.value, focus.len);
            result = focus.len;
        }
    }
    portEXIT_CRITICAL(&lock);
    return result;
}

uint32_t svc_apps_text_focus_flags(void)
{
    portENTER_CRITICAL(&lock);
    uint32_t flags = focus.active ? focus.flags : 0;
    portEXIT_CRITICAL(&lock);
    return flags;
}

uint8_t svc_apps_text_edit(uint8_t source, uint16_t focus_id, const uint8_t *text, uint16_t len, int16_t caret,
                           uint8_t flags, uint16_t *rev)
{
    if (source > SVC_TEXT_SOURCE_USB || (len && !text)) return ACC_TEXT_INVALID;
    uint8_t result = ACC_TEXT_BUSY;
    portENTER_CRITICAL(&lock);
    if (enabled && focus.active && focus.id == focus_id) {
        result = ACC_TEXT_INVALID;
        if (len <= focus.max) {
            memset(focus.value, 0, sizeof(focus.value));
            if (len) memcpy(focus.value, text, len);
            focus.len = len;
            focus.caret = clamp_caret(caret, len);
            *rev = ++focus.rev;
            focus.arg = (focus.arg & ~(uint32_t)EDIT_SOURCE_MASK) | source |
                        ((flags & ACC_EDIT_COMMIT) ? EDIT_COMMIT : 0) | ((flags & ACC_EDIT_CANCEL) ? EDIT_CANCEL : 0);
            focus.pending = true;
            result = ACC_TEXT_OK;
        }
    }
    portEXIT_CRITICAL(&lock);
    return result;
}

bool svc_apps_edit_next(int32_t *caret, int32_t *len, int32_t *arg)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&lock);
    bool urgent = focus.arg & (EDIT_COMMIT | EDIT_CANCEL | EDIT_FOCUS_LOST);
    bool ready = focus.pending && (urgent || now - focus.last_us >= EDIT_INTERVAL_US);
    if (ready) {
        *caret = focus.caret;
        *len = focus.len;
        *arg = (int32_t)focus.arg;
        focus.pending = false;
        focus.arg &= EDIT_SOURCE_MASK;
        focus.last_us = now;
    }
    portEXIT_CRITICAL(&lock);
    return ready;
}

uint8_t svc_apps_text_push(uint8_t source, uint8_t field, const uint8_t *text, uint8_t len)
{
    if (source > SVC_TEXT_SOURCE_USB || field >= ACC_TEXT_FIELDS || len > ACC_TEXT_MAX || (len && !text))
        return ACC_TEXT_INVALID;
    uint8_t result = ACC_TEXT_BUSY;
    portENTER_CRITICAL(&lock);
    if (enabled && count < 4) {
        text_event_t *e = &queue[(head + count) % 4];
        e->source = source;
        e->field = field;
        e->length = len;
        if (len) memcpy(e->bytes, text, len);
        ++count;
        result = ACC_TEXT_OK;
    }
    portEXIT_CRITICAL(&lock);
    return result;
}

bool svc_apps_text_next(int32_t *field, int32_t *len, int32_t *source)
{
    portENTER_CRITICAL(&lock);
    bool available = count != 0;
    if (available) {
        current = queue[head];
        memset(&queue[head], 0, sizeof(queue[head]));
        head = (head + 1) % 4;
        --count;
        readable = true;
        *field = current.field;
        *len = current.length;
        *source = current.source;
    }
    portEXIT_CRITICAL(&lock);
    return available;
}

void svc_apps_text_finish(void)
{
    portENTER_CRITICAL(&lock);
    readable = false;
    memset(&current, 0, sizeof(current));
    portEXIT_CRITICAL(&lock);
}

int32_t svc_apps_text_read(void *dst, uint32_t capacity)
{
    portENTER_CRITICAL(&lock);
    int32_t result = -2;
    if (readable) {
        result = -1;
        if (capacity >= current.length && (dst || !current.length)) {
            result = current.length;
            if (result) memcpy(dst, current.bytes, current.length);
            readable = false;
            memset(&current, 0, sizeof(current));
        }
    }
    portEXIT_CRITICAL(&lock);
    return result;
}

void svc_apps_link_changed(int32_t status)
{
    portENTER_CRITICAL(&lock);
    if (enabled) {
        /* 已激活的 BLE 编辑端断开：通知焦点丢失（本地焦点仍有效）。 */
        if (focus.active && latest_link == 3 && status < 3) {
            focus.arg = (focus.arg & ~(uint32_t)EDIT_SOURCE_MASK) | 1u | EDIT_FOCUS_LOST;
            focus.pending = true;
        }
        latest_link = status;
        link_pending = true;
    }
    portEXIT_CRITICAL(&lock);
}

bool svc_apps_link_next(int32_t *status)
{
    portENTER_CRITICAL(&lock);
    bool available = link_pending;
    *status = latest_link;
    link_pending = false;
    portEXIT_CRITICAL(&lock);
    return available;
}
