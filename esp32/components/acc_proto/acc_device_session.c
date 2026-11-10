#include "acc_device_session.h"

#include <string.h>

static int send(acc_device_t *d, uint8_t type, const void *payload, uint8_t len)
{
    uint8_t frame[ACC_FRAME_MAX];
    size_t n = acc_frame_encode(type, d->tx_seq++, payload, len, frame);
    return n ? d->ops->send(d->ops->ctx, frame, n) : -1;
}

int acc_device_send_vendor(acc_device_t *s, uint32_t now, uint32_t type,
                         const void *payload, uint32_t len)
{
    if (!acc_vendor_type(type) || len > ACC_PAYLOAD_MAX || (len && !payload)) return -1;
    if (s->phase != ACC_DEVICE_ACTIVE) return -2;
    if (!acc_vendor_allow(&s->vendor_tx, now)) return 1;
    return send(s, (uint8_t)type, payload, (uint8_t)len) == 0 ? 0 : -1;
}


static void send_hello(acc_device_t *d, uint32_t now_ms)
{
    d->last_hello_ms = now_ms;
    d->hello_due = false;
    send(d, ACC_MSG_HELLO, d->hello, d->hello_len);
}

static void send_input(acc_device_t *d, uint32_t now_ms)
{
    uint8_t p[ACC_GAMEPAD_SIZE];
    acc_gamepad_pack(&d->pad, p);
    d->last_input_ms = now_ms;
    d->dirty = false;
    send(d, ACC_MSG_INPUT_GAMEPAD, p, sizeof(p));
}

static void go_idle(acc_device_t *d)
{
    d->phase = ACC_DEVICE_IDLE;
    d->rejected = false;
    d->hello_due = true;
}

void acc_device_init(acc_device_t *dev, const acc_device_ops_t *ops, const acc_hello_t *hello)
{
    memset(dev, 0, sizeof(*dev));
    dev->ops = ops;
    acc_hello_t h = *hello;
    if (h.name_len > ACC_HELLO_NAME_MAX) h.name_len = 0;
    dev->hello_len = acc_hello_pack(&h, dev->hello);
    dev->hello_due = true;
}

void acc_device_set_input(acc_device_t *dev, uint32_t now_ms, const acc_gamepad_t *pad)
{
    if (!memcmp(pad, &dev->pad, sizeof(*pad))) return;
    dev->pad = *pad;
    dev->dirty = true;
    if (dev->phase == ACC_DEVICE_ACTIVE && now_ms - dev->last_input_ms >= ACC_DEVICE_MIN_GAP_MS)
        send_input(dev, now_ms);
}

void acc_device_on_frame(acc_device_t *dev, uint32_t now_ms, const uint8_t *frame, size_t n)
{
    acc_frame_t f;
    if (acc_frame_decode(frame, n, &f)) return;
    if (f.type == ACC_MSG_BYE) {
        /* 任何 BYE（含 REHELLO）都回到 IDLE 并马上重新握手。 */
        go_idle(dev);
        send_hello(dev, now_ms);
        return;
    }
    if (f.type == ACC_MSG_WELCOME) {
        acc_welcome_t w;
        if (!acc_welcome_unpack(f.payload, f.len, &w)) return;
        dev->last_rx_ms = now_ms;
        if (w.status != ACC_WELCOME_OK) {
            dev->phase = ACC_DEVICE_IDLE;
            dev->rejected = true;
            return;
        }
        dev->phase = ACC_DEVICE_ACTIVE;
        dev->session = w.session;
        send_input(dev, now_ms);
        return;
    }
    if (acc_vendor_type(f.type) && dev->phase == ACC_DEVICE_ACTIVE) {
        dev->last_rx_ms = now_ms;
        if (acc_vendor_allow(&dev->vendor_rx, now_ms) && dev->ops->on_vendor)
            dev->ops->on_vendor(dev->ops->ctx, f.type, f.payload, f.len);
    }
    if (f.type == ACC_MSG_HOST_STATE && dev->phase == ACC_DEVICE_ACTIVE) dev->last_rx_ms = now_ms;
}

void acc_device_tick(acc_device_t *dev, uint32_t now_ms)
{
    if (dev->phase == ACC_DEVICE_IDLE) {
        uint32_t period = dev->rejected ? ACC_DEVICE_REJECTED_MS : ACC_DEVICE_HELLO_MS;
        if (dev->hello_due || now_ms - dev->last_hello_ms >= period) send_hello(dev, now_ms);
        return;
    }
    if (now_ms - dev->last_rx_ms >= ACC_DEVICE_TIMEOUT_MS) {
        /* 吧唧沉默：停止所有输出，回到 IDLE 定时 HELLO。 */
        go_idle(dev);
        send_hello(dev, now_ms);
        return;
    }
    uint32_t since = now_ms - dev->last_input_ms;
    if ((dev->dirty && since >= ACC_DEVICE_MIN_GAP_MS) || since >= ACC_DEVICE_HEARTBEAT_MS)
        send_input(dev, now_ms);
}
