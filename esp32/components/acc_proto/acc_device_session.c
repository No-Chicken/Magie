#include "acc_device_session.h"
#include "acc_wipe.h"

#include <string.h>

static int send(acc_device_t *d, uint8_t type, const void *payload, uint8_t len)
{
    uint8_t frame[ACC_FRAME_MAX];
    size_t n = acc_frame_encode(type, d->tx_seq++, payload, len, frame);
    int rc = n ? d->ops->send(d->ops->ctx, frame, n) : -1;
    if (type == ACC_MSG_INPUT_TEXT) acc_wipe(frame, n);
    return rc;
}

int acc_device_send_vendor(acc_device_t *s, uint32_t now, uint32_t type,
                         const void *payload, uint32_t len)
{
    if (!acc_vendor_type(type) || len > ACC_PAYLOAD_MAX || (len && !payload)) return -1;
    if (s->phase != ACC_DEVICE_ACTIVE) return -2;
    if (!acc_vendor_allow(&s->vendor_tx, now)) return 1;
    return send(s, (uint8_t)type, payload, (uint8_t)len) == 0 ? 0 : -1;
}


static void finish_text(acc_device_t *d, uint8_t status)
{
    if (!d->pending) return;
    d->pending = false;
    acc_wipe(d->text, d->text_len);
    d->text_len = 0;
    if (d->ops->on_text_ack) d->ops->on_text_ack(d->ops->ctx, d->field, status);
}

static int send_text_chunks(acc_device_t *d, uint32_t now_ms)
{
    uint8_t total = d->text_len, offset = 0, txn = d->txn, field = d->field;
    d->sent_text_ms = now_ms;
    do {
        uint8_t len = (uint8_t)(total - offset);
        if (len > ACC_TEXT_CHUNK_MAX) len = ACC_TEXT_CHUNK_MAX;
        const acc_text_chunk_t chunk = {d->txn, d->field, total, offset, len, d->text + offset};
        uint8_t p[ACC_PAYLOAD_MAX];
        uint8_t n = acc_text_chunk_pack(&chunk, p);
        int rc = send(d, ACC_MSG_INPUT_TEXT, p, n);
        acc_wipe(p, n);
        if (rc) return -1;
        offset += len;
    } while (offset < total && d->pending && txn == d->txn && field == d->field);
    return 0;
}

int acc_device_send_text(acc_device_t *d, uint32_t now_ms, uint8_t field,
                         const void *text, uint8_t len)
{
    if (field >= ACC_TEXT_FIELDS || len > ACC_TEXT_MAX ||
        !(d->hello[1] & ACC_CAP_TEXT) || !acc_text_valid(text, len)) return -1;
    if (d->phase != ACC_DEVICE_ACTIVE) return -2;
    if (d->pending) return 1;
    if (len) memcpy(d->text, text, len);
    d->text_len = len;
    d->field = field;
    d->txn = ++d->field_txn[field];
    d->pending = true;
    d->retries = 0;
    if (!send_text_chunks(d, now_ms)) return 0;
    finish_text(d, ACC_TEXT_BUSY);
    return -1;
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
    finish_text(d, ACC_TEXT_BUSY);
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
    if (!(dev->hello[1] & ACC_CAP_GAMEPAD) || !memcmp(pad, &dev->pad, sizeof(*pad))) return;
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
        dev->phase = ACC_DEVICE_IDLE;
        finish_text(dev, ACC_TEXT_BUSY);
        if (w.status != ACC_WELCOME_OK) {
            dev->rejected = true;
            return;
        }
        dev->phase = ACC_DEVICE_ACTIVE;
        dev->session = w.session;
        dev->last_input_ms = now_ms;
        if (dev->hello[1] & ACC_CAP_GAMEPAD) send_input(dev, now_ms);
        return;
    }
    if (dev->phase != ACC_DEVICE_ACTIVE) return;
    if (f.type == ACC_MSG_TEXT_ACK && f.len == 3 && dev->pending &&
        f.payload[0] == dev->txn && f.payload[1] == dev->field && f.payload[2] <= ACC_TEXT_BUSY) {
        dev->last_rx_ms = now_ms;
        finish_text(dev, f.payload[2]);
    }
    if (f.type == ACC_MSG_TEXT_PROMPT && (dev->hello[1] & ACC_CAP_TEXT)) {
        acc_prompt_t prompt;
        if (acc_prompt_unpack(f.payload, f.len, &prompt)) {
            dev->last_rx_ms = now_ms;
            if (dev->ops->on_prompt) dev->ops->on_prompt(dev->ops->ctx, &prompt);
        }
    }
    if (acc_vendor_type(f.type)) {
        dev->last_rx_ms = now_ms;
        if (acc_vendor_allow(&dev->vendor_rx, now_ms) && dev->ops->on_vendor)
            dev->ops->on_vendor(dev->ops->ctx, f.type, f.payload, f.len);
    }
    if (f.type == ACC_MSG_HOST_STATE) dev->last_rx_ms = now_ms;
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
    if (dev->pending && now_ms - dev->sent_text_ms >= 300u) {
        if (dev->retries == 3) finish_text(dev, ACC_TEXT_BUSY);
        else {
            dev->retries++;
            send_text_chunks(dev, now_ms);
        }
    }
    uint32_t since = now_ms - dev->last_input_ms;
    if (!(dev->hello[1] & ACC_CAP_GAMEPAD)) {
        if (since >= ACC_DEVICE_HEARTBEAT_MS) {
            dev->last_input_ms = now_ms;
            send(dev, ACC_MSG_NOP, NULL, 0);
        }
        return;
    }
    if ((dev->dirty && since >= ACC_DEVICE_MIN_GAP_MS) || since >= ACC_DEVICE_HEARTBEAT_MS)
        send_input(dev, now_ms);
}
