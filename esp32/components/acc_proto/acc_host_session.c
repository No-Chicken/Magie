#include "acc_host_session.h"
#include "acc_wipe.h"

#include <string.h>

static int send(acc_host_t *h, uint8_t type, const void *payload, uint8_t len)
{
    uint8_t frame[ACC_FRAME_MAX];
    size_t n = acc_frame_encode(type, h->tx_seq++, payload, len, frame);
    return n ? h->ops->send(h->ops->ctx, frame, n) : -1;
}

int acc_host_send_vendor(acc_host_t *s, uint32_t now, uint32_t type,
                         const void *payload, uint32_t len)
{
    if (!acc_vendor_type(type) || len > ACC_PAYLOAD_MAX || (len && !payload)) return -1;
    if (s->link_managed || s->phase != ACC_HOST_ACTIVE) return -2;
    if (!acc_vendor_allow(&s->vendor_tx, now)) return 1;
    return send(s, (uint8_t)type, payload, (uint8_t)len) == 0 ? 0 : -1;
}


static void deliver(acc_host_t *h, bool connected)
{
    if (h->ops->on_gamepad) h->ops->on_gamepad(h->ops->ctx, &h->pad, connected);
}

static void enter_wait(acc_host_t *h, uint32_t now_ms)
{
    h->phase = ACC_HOST_WAIT_HELLO;
    h->last_rehello_ms = now_ms - ACC_HOST_REHELLO_MS;
    h->crc_count = 0;
    h->crc_window_ms = now_ms;
}

/* 离开 ACTIVE 的每一条边都先投递"全部松开 + 未连接"，防止按键卡住。 */
static void leave_active(acc_host_t *h, acc_host_phase_t next, uint32_t now_ms)
{
    memset(&h->pad, 0, sizeof(h->pad));
    h->home = false;
    acc_wipe(h->text, sizeof(h->text));
    acc_wipe(&h->edit, sizeof(h->edit));
    if (h->hello.caps & ACC_CAP_GAMEPAD) deliver(h, false);
    if (next == ACC_HOST_WAIT_HELLO) enter_wait(h, now_ms);
    else h->phase = next;
}

static void welcome(acc_host_t *h, uint8_t status)
{
    const acc_welcome_t w = {.status = status, .proto_minor = 0, .session = h->session};
    uint8_t p[ACC_WELCOME_SIZE];
    acc_welcome_pack(&w, p);
    send(h, ACC_MSG_WELCOME, p, sizeof(p));
}

static void send_prompt(acc_host_t *h, const acc_prompt_t *prompt)
{
    uint8_t p[4 + ACC_PROMPT_LABEL_MAX];
    uint8_t n = acc_prompt_pack(prompt, p);
    send(h, ACC_MSG_TEXT_PROMPT, p, n);
}

static bool focus_peer(const acc_host_t *h)
{
    return h->phase == ACC_HOST_ACTIVE && (h->hello.caps & ACC_CAP_FOCUS);
}

bool acc_host_focus_ready(const acc_host_t *host)
{
    return focus_peer(host);
}

/* SET 分片；SECRET 焦点只发一个带 MASKED 的空片，total 为长度。 */
static void send_set(acc_host_t *h)
{
    const acc_focus_state_t *f = &h->focus;
    uint8_t p[ACC_PAYLOAD_MAX];
    if (f->meta.flags & ACC_FOCUS_SECRET) {
        /* total 携带长度，不带内容。 */
        const acc_focus_chunk_t c = {.seq = f->value_rev, .flags = ACC_SET_MASKED, .caret = -1,
                                     .total = f->len, .offset = 0, .len = 0};
        uint8_t n = acc_focus_chunk_pack(&c, p);
        if (n) send(h, ACC_MSG_TEXT_SET, p, n);
        return;
    }
    uint16_t offset = 0;
    do {
        uint16_t part = f->len - offset;
        if (part > ACC_FOCUS_CHUNK_MAX) part = ACC_FOCUS_CHUNK_MAX;
        const acc_focus_chunk_t c = {.seq = f->value_rev, .flags = 0, .caret = f->caret, .total = f->len,
                                     .offset = offset, .len = part, .data = f->text + offset};
        uint8_t n = acc_focus_chunk_pack(&c, p);
        if (!n || send(h, ACC_MSG_TEXT_SET, p, n)) return;
        offset += part;
    } while (offset < f->len);
}

static void send_focus(acc_host_t *h)
{
    uint8_t p[ACC_FOCUS_META_FIXED + ACC_FOCUS_HINT_MAX];
    uint8_t n = acc_focus_meta_pack(&h->focus.meta, p);
    if (n && !send(h, ACC_MSG_TEXT_FOCUS, p, n) && h->focus.meta.state) send_set(h);
}

int acc_host_focus(acc_host_t *h, const acc_focus_meta_t *meta, const uint8_t *text, uint16_t len, int16_t caret)
{
    if (!meta || meta->state != 1 || len > meta->max || meta->max > ACC_FOCUS_TEXT_MAX || (len && !text)) return -1;
    acc_wipe(&h->focus, sizeof(h->focus));
    h->focus.meta = *meta;
    h->focus.value_rev = meta->rev;
    if (len) memcpy(h->focus.text, text, len);
    h->focus.len = len;
    h->focus.caret = caret;
    h->focus.active = true;
    acc_wipe(&h->edit, sizeof(h->edit));
    if (focus_peer(h)) send_focus(h);
    return 0;
}

int acc_host_text_set(acc_host_t *h, uint16_t rev, const uint8_t *text, uint16_t len, int16_t caret)
{
    if (!h->focus.active) return -2;
    if (len > h->focus.meta.max || (len && !text)) return -1;
    acc_wipe(h->focus.text, sizeof(h->focus.text));
    if (len) memcpy(h->focus.text, text, len);
    h->focus.len = len;
    h->focus.caret = caret;
    h->focus.value_rev = rev;
    if (focus_peer(h)) send_set(h);
    return 0;
}

void acc_host_blur(acc_host_t *h, uint16_t rev)
{
    bool was = h->focus.active;
    acc_wipe(&h->focus, sizeof(h->focus));
    acc_wipe(&h->edit, sizeof(h->edit));
    if (was && focus_peer(h)) {
        h->focus.meta.rev = rev;
        send_focus(h);
        h->focus.meta.rev = 0;
    }
}

static void edit_ack(acc_host_t *h, uint16_t id, uint16_t rev, uint8_t status)
{
    const uint8_t p[ACC_EDIT_ACK_SIZE] = {(uint8_t)id, (uint8_t)(id >> 8), (uint8_t)rev, (uint8_t)(rev >> 8), status};
    send(h, ACC_MSG_EDIT_ACK, p, sizeof(p));
}

/* 外设按 offset 升序发送同一 id 的各片；最后一片完成后整体生效并回 EDIT_ACK。
 * 同一 id 再次完成只重发上次的结果。 */
static void on_edit(acc_host_t *h, const acc_frame_t *f)
{
    acc_focus_chunk_t c;
    acc_edit_rx_t *r = &h->edit;
    if (f->len < 2 || !acc_focus_chunk_unpack(f->payload + 2, f->len - 2, &c)) {
        h->stats.len_err++;
        return;
    }
    uint16_t focus_id = (uint16_t)(f->payload[0] | ((uint16_t)f->payload[1] << 8));
    if (!h->focus.active || focus_id != h->focus.meta.rev) {
        edit_ack(h, c.seq, h->focus.value_rev, ACC_TEXT_BUSY);
        return;
    }
    if (c.offset == 0) {
        acc_wipe(r->buf, sizeof(r->buf));
        r->id = c.seq;
        r->got = 0;
        r->total = c.total;
        r->flags = c.flags;
        r->caret = c.caret;
        r->started = true;
    } else if (!r->started || r->id != c.seq || r->total != c.total || r->got != c.offset) {
        r->started = false;
        acc_wipe(r->buf, sizeof(r->buf));
        edit_ack(h, c.seq, h->focus.value_rev, ACC_TEXT_INVALID);
        return;
    }
    memcpy(r->buf + r->got, c.data, c.len);
    r->got += c.len;
    if (r->got != r->total) return;
    r->started = false;
    if (r->completed && r->last_id == r->id) {
        edit_ack(h, r->id, r->last_rev, r->last_status);
        acc_wipe(r->buf, sizeof(r->buf));
        return;
    }
    uint16_t rev = h->focus.value_rev;
    uint8_t status;
    if (!h->ops->on_edit) status = ACC_TEXT_BUSY;
    else if (r->got > h->focus.meta.max ||
             !acc_focus_text_valid(r->buf, r->got, (h->focus.meta.flags & ACC_FOCUS_MULTILINE) != 0))
        status = ACC_TEXT_INVALID;
    else status = h->ops->on_edit(h->ops->ctx, focus_id, r->buf, r->got, r->caret,
                                  r->flags & (ACC_EDIT_COMMIT | ACC_EDIT_CANCEL), &rev);
    if (status == ACC_TEXT_OK) {
        acc_wipe(h->focus.text, sizeof(h->focus.text));
        memcpy(h->focus.text, r->buf, r->got);
        h->focus.len = r->got;
        h->focus.caret = r->caret;
        h->focus.value_rev = rev;
    }
    r->completed = true;
    r->last_id = r->id;
    r->last_rev = rev;
    r->last_status = status;
    acc_wipe(r->buf, sizeof(r->buf));
    edit_ack(h, r->id, rev, status);
}

static void discard_partial(acc_text_rx_t *r)
{
    acc_wipe(r->buf, r->got);
    r->got = 0;
}

int acc_host_set_prompt(acc_host_t *h, const acc_prompt_t *prompt)
{
    uint8_t p[4 + ACC_PROMPT_LABEL_MAX];
    uint8_t n = acc_prompt_pack(prompt, p);
    if (!n) return -1;
    uint8_t field = prompt->field, bit = (uint8_t)(1u << field);
    discard_partial(&h->text[field]);
    h->prompts[field] = *prompt;
    if (prompt->max) h->revoked &= (uint8_t)~bit;
    else h->revoked |= bit;
    if (h->phase == ACC_HOST_ACTIVE && (h->hello.caps & ACC_CAP_TEXT))
        send(h, ACC_MSG_TEXT_PROMPT, p, n);
    return 0;
}

void acc_host_clear_prompts(acc_host_t *h)
{
    acc_wipe(h->text, sizeof(h->text));
    for (uint8_t field = 0; field < ACC_TEXT_FIELDS; field++) {
        if (h->prompts[field].max && h->phase == ACC_HOST_ACTIVE && (h->hello.caps & ACC_CAP_TEXT)) {
            const acc_prompt_t withdrawal = {.field = field};
            send_prompt(h, &withdrawal);
        }
    }
    memset(h->prompts, 0, sizeof(h->prompts));
    h->revoked = 0;
}

static void on_hello(acc_host_t *h, uint32_t now_ms, const acc_frame_t *f)
{
    acc_hello_t hello;
    if (!acc_hello_unpack(f->payload, f->len, &hello)) {
        h->stats.len_err++;
        return;
    }
    if (!(hello.caps & (ACC_CAP_GAMEPAD | ACC_CAP_TEXT | ACC_CAP_FOCUS))) {
        if (h->phase == ACC_HOST_ACTIVE) leave_active(h, ACC_HOST_WAIT_HELLO, now_ms);
        welcome(h, ACC_WELCOME_CLASS);
        return;
    }
    bool was_active = h->phase == ACC_HOST_ACTIVE;
    /* ACTIVE 中再收到 HELLO 说明外设重启：先松开，再开新会话。 */
    memset(&h->pad, 0, sizeof(h->pad));
    h->home = false;
    acc_wipe(h->text, sizeof(h->text));
    acc_wipe(&h->edit, sizeof(h->edit));
    bool had_pad = was_active && (h->hello.caps & ACC_CAP_GAMEPAD);
    bool has_pad = (hello.caps & ACC_CAP_GAMEPAD) != 0;
    if (had_pad) deliver(h, has_pad);
    if (++h->session == 0) h->session = 1;
    h->hello = hello;
    h->phase = ACC_HOST_ACTIVE;
    h->seq_valid = false;
    h->last_rx_ms = h->last_state_ms = now_ms;
    h->crc_count = 0;
    h->crc_window_ms = now_ms;
    welcome(h, ACC_WELCOME_OK);
    if (has_pad && !had_pad) deliver(h, true);
    if (hello.caps & ACC_CAP_TEXT) {
        for (unsigned i = 0; i < ACC_TEXT_FIELDS; i++) {
            if (h->prompts[i].max) send_prompt(h, &h->prompts[i]);
        }
    }
    if ((hello.caps & ACC_CAP_FOCUS) && h->focus.active) send_focus(h);
}

static void on_gamepad(acc_host_t *h, const acc_frame_t *f)
{
    acc_gamepad_t pad;
    if (!acc_gamepad_unpack(f->payload, f->len, &pad)) {
        h->stats.len_err++;
        return;
    }
    bool home = (pad.buttons & ACC_BTN_HOME) != 0;
    pad.buttons &= ~(ACC_BTN_HOME | ACC_BTN_RESERVED);
    if (home && !h->home && h->ops->on_home) h->ops->on_home(h->ops->ctx);
    h->home = home;
    /* 每 100 ms 的空闲心跳不重复投递，子应用只在状态变化时被唤醒。 */
    if (!memcmp(&pad, &h->pad, sizeof(pad))) return;
    h->pad = pad;
    deliver(h, true);
}

void acc_host_init(acc_host_t *host, const acc_host_ops_t *ops)
{
    memset(host, 0, sizeof(*host));
    host->ops = ops;
}

void acc_host_init_link(acc_host_t *host, const acc_host_ops_t *ops)
{
    acc_host_init(host, ops);
    host->link_managed = true;
}

void acc_host_link(acc_host_t *host, uint32_t now_ms, bool up)
{
    if (!host->link_managed) return;
    if (up) {
        if (host->phase == ACC_HOST_ABSENT) enter_wait(host, now_ms);
    } else if (host->phase == ACC_HOST_ACTIVE) {
        leave_active(host, ACC_HOST_ABSENT, now_ms);
    } else {
        host->phase = ACC_HOST_ABSENT;
    }
}

void acc_host_rx_level(acc_host_t *host, uint32_t now_ms, bool high)
{
    if (host->link_managed || high == host->rx_high) return;
    host->rx_high = high;
    host->level_since = now_ms;
}

static bool crc_fuse(acc_host_t *h, uint32_t now_ms)
{
    if (now_ms - h->crc_window_ms >= ACC_HOST_CRC_WINDOW_MS) {
        h->crc_window_ms = now_ms;
        h->crc_count = 0;
    }
    return ++h->crc_count > ACC_HOST_CRC_LIMIT;
}

static void text_ack(acc_host_t *h, uint8_t txn, uint8_t field, uint8_t status)
{
    const uint8_t payload[] = {txn, field, status};
    send(h, ACC_MSG_TEXT_ACK, payload, sizeof(payload));
}

static void on_text(acc_host_t *h, const acc_frame_t *f)
{
    const uint8_t *p = f->payload;
    if (f->len < 4 || p[1] >= ACC_TEXT_FIELDS || p[2] > ACC_TEXT_MAX) {
        h->stats.len_err++;
        return;
    }
    uint8_t field = p[1];
    acc_text_rx_t *r = &h->text[field];
    acc_text_chunk_t c;
    if (!acc_text_chunk_unpack(p, f->len, &c) || c.offset != r->got ||
        (r->got && (r->txn != c.txn || r->total != c.total))) {
        discard_partial(r);
        text_ack(h, p[0], field, ACC_TEXT_INVALID);
        return;
    }
    r->txn = c.txn;
    r->total = c.total;
    memcpy(r->buf + r->got, c.data, c.len);
    r->got += c.len;
    if (r->got != r->total) return;

    uint8_t status;
    if (r->completed && r->last_txn == c.txn) {
        status = r->last_status;
    } else {
        if ((h->prompts[field].max && c.total > h->prompts[field].max) ||
            !acc_text_valid(r->buf, r->got)) status = ACC_TEXT_INVALID;
        else if (!h->ops->on_text || (h->revoked & (1u << field))) status = ACC_TEXT_BUSY;
        else status = h->ops->on_text(h->ops->ctx, field, r->buf, r->got);
        r->completed = true;
        r->last_txn = c.txn;
        r->last_status = status;
    }
    discard_partial(r);
    text_ack(h, c.txn, field, status);
}

void acc_host_on_frame(acc_host_t *host, uint32_t now_ms, const uint8_t *frame, size_t n)
{
    acc_host_t *h = host;
    if (h->phase == ACC_HOST_ABSENT) return;
    if (now_ms - h->rate_window_ms >= ACC_HOST_RATE_WINDOW_MS) {
        h->rate_window_ms = now_ms;
        h->rate_count = 0;
    }
    if (++h->rate_count > ACC_HOST_RATE_LIMIT) {
        h->stats.rate_drop++;
        return;
    }
    acc_frame_t f;
    int err = acc_frame_decode(frame, n, &f);
    if (err == ACC_FRAME_ERR_CRC) {
        h->stats.crc_err++;
        /* 1 s 内 CRC 错误过多视为链路损坏，回到等待握手。 */
        if (crc_fuse(h, now_ms) && h->phase == ACC_HOST_ACTIVE) leave_active(h, ACC_HOST_WAIT_HELLO, now_ms);
        return;
    }
    if (err == ACC_FRAME_ERR_VER) h->stats.ver_err++;
    else if (err) h->stats.len_err++;
    if (err) return;

    /* 只统计向前跳的序号；重复或倒退（差值 ≥ 128）不算丢帧。 */
    uint8_t gap = (uint8_t)(f.seq - h->rx_seq - 1);
    if (h->seq_valid && gap && gap < 128) h->stats.seq_gap += gap;
    h->rx_seq = f.seq;
    h->seq_valid = true;

    if (f.type == ACC_MSG_HELLO) {
        on_hello(h, now_ms, &f);
        return;
    }
    if (acc_vendor_type(f.type)) {
        if (h->link_managed) { h->stats.unknown_type++; return; }
        if (h->phase != ACC_HOST_ACTIVE) return;
        h->last_rx_ms = now_ms;
        if (!acc_vendor_allow(&h->vendor_rx, now_ms)) { h->stats.rate_drop++; return; }
        if (h->ops->on_vendor) h->ops->on_vendor(h->ops->ctx, f.type, f.payload, f.len);
        return;
    }
    if (f.type == ACC_MSG_NOP) {
        if (h->phase == ACC_HOST_ACTIVE) h->last_rx_ms = now_ms;
        return;
    }
    if (f.type != ACC_MSG_INPUT_GAMEPAD && f.type != ACC_MSG_INPUT_TEXT && f.type != ACC_MSG_TEXT_EDIT &&
        f.type != ACC_MSG_BYE) {
        h->stats.unknown_type++;
        if (h->phase == ACC_HOST_ACTIVE) h->last_rx_ms = now_ms;
        return;
    }
    if (f.type == ACC_MSG_BYE && f.len != ACC_BYE_SIZE) {
        h->stats.len_err++;
        return;
    }
    if (h->phase == ACC_HOST_WAIT_HELLO) {
        /* 没握手的外设一律请它重新 HELLO，限频且不投递任何输入。 */
        if (f.type != ACC_MSG_BYE && now_ms - h->last_rehello_ms >= ACC_HOST_REHELLO_MS) {
            const uint8_t reason = ACC_BYE_REHELLO;
            h->last_rehello_ms = now_ms;
            send(h, ACC_MSG_BYE, &reason, 1);
        }
        return;
    }
    h->last_rx_ms = now_ms;
    if (f.type == ACC_MSG_BYE) leave_active(h, ACC_HOST_WAIT_HELLO, now_ms);
    else if (f.type == ACC_MSG_INPUT_TEXT && (h->hello.caps & ACC_CAP_TEXT)) on_text(h, &f);
    else if (f.type == ACC_MSG_TEXT_EDIT && (h->hello.caps & ACC_CAP_FOCUS)) on_edit(h, &f);
    else if (f.type == ACC_MSG_INPUT_GAMEPAD && (h->hello.caps & ACC_CAP_GAMEPAD)) on_gamepad(h, &f);
}

void acc_host_tick(acc_host_t *host, uint32_t now_ms)
{
    acc_host_t *h = host;
    if (h->link_managed) return;
    switch (h->phase) {
    case ACC_HOST_ABSENT:
        if (h->rx_high && now_ms - h->level_since >= ACC_HOST_PRESENT_MS) enter_wait(h, now_ms);
        break;
    case ACC_HOST_WAIT_HELLO:
        if (!h->rx_high && now_ms - h->level_since >= ACC_HOST_ABSENT_MS) h->phase = ACC_HOST_ABSENT;
        break;
    case ACC_HOST_ACTIVE:
        if (now_ms - h->last_rx_ms >= ACC_HOST_TIMEOUT_MS) {
            leave_active(h, h->rx_high ? ACC_HOST_WAIT_HELLO : ACC_HOST_ABSENT, now_ms);
        } else if (now_ms - h->last_state_ms >= ACC_HOST_STATE_MS) {
            /* v1 没有输出，HOST_STATE 全 0，只当心跳。 */
            const acc_host_state_msg_t state = {0};
            uint8_t p[ACC_HOST_STATE_SIZE];
            acc_host_state_pack(&state, p);
            h->last_state_ms = now_ms;
            send(h, ACC_MSG_HOST_STATE, p, sizeof(p));
        }
        break;
    }
}
