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
    out[1] = hello->device_class;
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
    out->device_class = p[1];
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
