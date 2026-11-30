#include "svc_apps_text.h"
#include "acc_msg.h"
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

void svc_apps_text_session(bool enable)
{
    portENTER_CRITICAL(&lock);
    enabled = enable;
    head = count = 0;
    link_pending = readable = false;
    memset(queue, 0, sizeof(queue));
    memset(&current, 0, sizeof(current));
    portEXIT_CRITICAL(&lock);
}

uint8_t svc_apps_text_push(uint8_t source, uint8_t field, const uint8_t *text, uint8_t len)
{
    if (source > 1 || field >= ACC_TEXT_FIELDS || len > ACC_TEXT_MAX || (len && !text))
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
