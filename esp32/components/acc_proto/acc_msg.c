#include "acc_msg.h"

#include <string.h>

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t get32(const uint8_t *p) { return get16(p) | (uint32_t)get16(p + 2) << 16; }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }
static int8_t axis(uint8_t raw) { return raw == 0x80 ? -127 : (int8_t)raw; }

void acc_gamepad_pack(const acc_gamepad_t *pad, uint8_t out[ACC_GAMEPAD_SIZE])
{
    put32(out, pad->buttons);
    out[4] = (uint8_t)pad->lx;
    out[5] = (uint8_t)pad->ly;
    out[6] = (uint8_t)pad->rx;
    out[7] = (uint8_t)pad->ry;
    out[8] = pad->lt;
    out[9] = pad->rt;
}

bool acc_gamepad_unpack(const uint8_t *p, uint8_t len, acc_gamepad_t *out)
{
    if (len != ACC_GAMEPAD_SIZE) return false;
    out->buttons = get32(p);
    out->lx = axis(p[4]);
    out->ly = axis(p[5]);
    out->rx = axis(p[6]);
    out->ry = axis(p[7]);
    out->lt = p[8];
    out->rt = p[9];
    return true;
}

uint8_t acc_hello_pack(const acc_hello_t *hello, uint8_t out[ACC_HELLO_FIXED + ACC_HELLO_NAME_MAX])
{
    if (hello->name_len > ACC_HELLO_NAME_MAX) return 0;
    out[0] = hello->proto_minor;
    out[1] = hello->caps;
    put16(out + 2, hello->vendor_id);
    put16(out + 4, hello->product_id);
    put16(out + 6, hello->fw_version);
    put32(out + 8, hello->buttons_present);
    out[12] = hello->axes_present;
    out[13] = hello->outputs;
    out[14] = hello->name_len;
    memcpy(out + ACC_HELLO_FIXED, hello->name, hello->name_len);
    return (uint8_t)(ACC_HELLO_FIXED + hello->name_len);
}

bool acc_hello_unpack(const uint8_t *p, uint8_t len, acc_hello_t *out)
{
    if (len < ACC_HELLO_FIXED || p[14] > ACC_HELLO_NAME_MAX || len != ACC_HELLO_FIXED + p[14]) return false;
    out->proto_minor = p[0];
    out->caps = p[1];
    out->vendor_id = get16(p + 2);
    out->product_id = get16(p + 4);
    out->fw_version = get16(p + 6);
    out->buttons_present = get32(p + 8);
    out->axes_present = p[12];
    out->outputs = p[13];
    out->name_len = p[14];
    /* 名字只用于日志和界面：非可打印 ASCII 一律替换，日志里不会出现控制字符。 */
    for (uint8_t i = 0; i < out->name_len; i++) {
        uint8_t c = p[ACC_HELLO_FIXED + i];
        out->name[i] = (char)(c >= 0x20 && c < 0x7F ? c : '?');
    }
    out->name[out->name_len] = 0;
    return true;
}

void acc_welcome_pack(const acc_welcome_t *welcome, uint8_t out[ACC_WELCOME_SIZE])
{
    out[0] = welcome->status;
    out[1] = welcome->proto_minor;
    out[2] = welcome->session;
    out[3] = welcome->flags;
}

bool acc_welcome_unpack(const uint8_t *p, uint8_t len, acc_welcome_t *out)
{
    if (len != ACC_WELCOME_SIZE) return false;
    out->status = p[0];
    out->proto_minor = p[1];
    out->session = p[2];
    out->flags = p[3];
    return true;
}

void acc_host_state_pack(const acc_host_state_msg_t *state, uint8_t out[ACC_HOST_STATE_SIZE])
{
    out[0] = state->rumble;
    out[1] = state->led;
    out[2] = 0;
    out[3] = 0;
}

bool acc_text_valid(const uint8_t *p, uint8_t n)
{
    if (!p && n) return false;
    uint32_t i = 0;
    while (i < n) {
        uint32_t c = p[i++], trailing = 0, minimum = 0;
        if (c < 0x80) { if (c < 0x20 || c == 0x7f) return false; continue; }
        if (c >= 0xc2 && c <= 0xdf) { c &= 31; trailing = 1; minimum = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { c &= 15; trailing = 2; minimum = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { c &= 7; trailing = 3; minimum = 0x10000; }
        else return false;
        if (trailing > n - i) return false;
        while (trailing--) {
            if ((p[i] & 0xc0) != 0x80) return false;
            c = (c << 6) | (p[i++] & 63);
        }
        if (c < minimum || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return false;
    }
    return true;
}

bool acc_text_chunk_unpack(const uint8_t *p, uint8_t len, acc_text_chunk_t *out)
{
    if (!p || !out || len < 4 || len > ACC_PAYLOAD_MAX ||
        p[1] >= ACC_TEXT_FIELDS || p[2] > ACC_TEXT_MAX || p[3] + (len - 4) > p[2]) return false;
    *out = (acc_text_chunk_t){p[0], p[1], p[2], p[3], (uint8_t)(len - 4), p + 4};
    return true;
}

uint8_t acc_text_chunk_pack(const acc_text_chunk_t *c, uint8_t out[ACC_PAYLOAD_MAX])
{
    if (!c || !out || c->field >= ACC_TEXT_FIELDS || c->total > ACC_TEXT_MAX ||
        c->len > ACC_TEXT_CHUNK_MAX || c->offset + c->len > c->total ||
        (c->len && !c->data)) return 0;
    out[0] = c->txn;
    out[1] = c->field;
    out[2] = c->total;
    out[3] = c->offset;
    if (c->len) memcpy(out + 4, c->data, c->len);
    return (uint8_t)(4 + c->len);
}

static bool prompt_valid(const acc_prompt_t *p)
{
    return p && p->field < ACC_TEXT_FIELDS && p->max <= ACC_TEXT_MAX &&
           !(p->flags & ~ACC_PROMPT_SECRET) && p->label_len <= ACC_PROMPT_LABEL_MAX &&
           acc_text_valid((const uint8_t *)p->label, p->label_len);
}

uint8_t acc_prompt_pack(const acc_prompt_t *p, uint8_t out[4 + ACC_PROMPT_LABEL_MAX])
{
    if (!out || !prompt_valid(p)) return 0;
    out[0] = p->field;
    out[1] = p->flags;
    out[2] = p->max;
    out[3] = p->label_len;
    memcpy(out + 4, p->label, p->label_len);
    return (uint8_t)(4 + p->label_len);
}

bool acc_prompt_unpack(const uint8_t *p, uint8_t len, acc_prompt_t *out)
{
    if (!p || !out || len < 4 || p[3] > ACC_PROMPT_LABEL_MAX || len != 4 + p[3]) return false;
    acc_prompt_t prompt = {.field=p[0], .flags=p[1], .max=p[2], .label_len=p[3]};
    memcpy(prompt.label, p + 4, prompt.label_len);
    if (!prompt_valid(&prompt)) return false;
    *out = prompt;
    return true;
}

/* 与 acc_text_valid 相同的 UTF-8 规则，长度可到 256，MULTILINE 时允许 LF。 */
bool acc_focus_text_valid(const uint8_t *p, uint32_t n, bool multiline)
{
    if ((!p && n) || n > ACC_FOCUS_TEXT_MAX) return false;
    uint32_t i = 0;
    while (i < n) {
        uint32_t c = p[i++], trailing = 0, minimum = 0;
        if (c < 0x80) {
            if (c == '\n' && multiline) continue;
            if (c < 0x20 || c == 0x7f) return false;
            continue;
        }
        if (c >= 0xc2 && c <= 0xdf) { c &= 31; trailing = 1; minimum = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { c &= 15; trailing = 2; minimum = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { c &= 7; trailing = 3; minimum = 0x10000; }
        else return false;
        if (trailing > n - i) return false;
        while (trailing--) {
            if ((p[i] & 0xc0) != 0x80) return false;
            c = (c << 6) | (p[i++] & 63);
        }
        if (c < minimum || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return false;
    }
    return true;
}

uint8_t acc_focus_chunk_pack(const acc_focus_chunk_t *c, uint8_t out[ACC_PAYLOAD_MAX])
{
    if (!c || !out || c->len > ACC_FOCUS_CHUNK_MAX || c->total > ACC_FOCUS_TEXT_MAX ||
        c->offset + c->len > c->total || (c->len && !c->data)) return 0;
    put16(out, c->seq);
    out[2] = c->flags;
    put16(out + 3, (uint16_t)c->caret);
    put16(out + 5, c->total);
    put16(out + 7, c->offset);
    if (c->len) memcpy(out + ACC_FOCUS_HEADER, c->data, c->len);
    return (uint8_t)(ACC_FOCUS_HEADER + c->len);
}

bool acc_focus_chunk_unpack(const uint8_t *p, uint8_t len, acc_focus_chunk_t *out)
{
    if (!p || !out || len < ACC_FOCUS_HEADER || len > ACC_PAYLOAD_MAX) return false;
    acc_focus_chunk_t c = {
        .seq = get16(p), .flags = p[2], .caret = (int16_t)get16(p + 3),
        .total = get16(p + 5), .offset = get16(p + 7),
        .len = (uint16_t)(len - ACC_FOCUS_HEADER), .data = p + ACC_FOCUS_HEADER,
    };
    if (c.total > ACC_FOCUS_TEXT_MAX || c.offset + c.len > c.total || c.caret < -1 || c.caret > (int16_t)c.total)
        return false;
    *out = c;
    return true;
}

uint8_t acc_focus_meta_pack(const acc_focus_meta_t *m, uint8_t out[ACC_FOCUS_META_FIXED + ACC_FOCUS_HINT_MAX])
{
    if (!m || !out || m->state > 1 || m->hint_len > ACC_FOCUS_HINT_MAX || m->max > ACC_FOCUS_TEXT_MAX ||
        !acc_text_valid((const uint8_t *)m->hint, m->hint_len)) return 0;
    put16(out, m->rev);
    out[2] = m->state;
    out[3] = m->flags;
    put16(out + 4, m->max);
    out[6] = m->hint_len;
    memcpy(out + ACC_FOCUS_META_FIXED, m->hint, m->hint_len);
    return (uint8_t)(ACC_FOCUS_META_FIXED + m->hint_len);
}

bool acc_focus_meta_unpack(const uint8_t *p, uint8_t len, acc_focus_meta_t *out)
{
    if (!p || !out || len < ACC_FOCUS_META_FIXED || p[6] > ACC_FOCUS_HINT_MAX ||
        len != ACC_FOCUS_META_FIXED + p[6] || p[2] > 1) return false;
    memset(out, 0, sizeof(*out));
    out->rev = get16(p);
    out->state = p[2];
    out->flags = p[3];
    out->max = get16(p + 4);
    out->hint_len = p[6];
    memcpy(out->hint, p + ACC_FOCUS_META_FIXED, p[6]);
    return out->max <= ACC_FOCUS_TEXT_MAX && acc_text_valid((const uint8_t *)out->hint, out->hint_len);
}
