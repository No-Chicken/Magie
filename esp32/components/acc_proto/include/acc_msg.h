/*
 * acc_proto L3 报文层：类型号、按键位与定长 payload 的打包、解包。
 *
 * 解包函数严格校验 len，不符就返回 false，调用方整帧丢弃。
 */
#pragma once

#include "acc_frame.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    ACC_MSG_NOP = 0x00,
    ACC_MSG_HELLO = 0x01,
    ACC_MSG_WELCOME = 0x02,
    ACC_MSG_BYE = 0x03,
    ACC_MSG_INPUT_GAMEPAD = 0x10,
    ACC_MSG_INPUT_TEXT = 0x11,
    ACC_MSG_TEXT_EDIT = 0x12,
    ACC_MSG_HOST_STATE = 0x20,
    ACC_MSG_TEXT_ACK = 0x21,
    ACC_MSG_TEXT_PROMPT = 0x22,
    ACC_MSG_TEXT_FOCUS = 0x23,
    ACC_MSG_TEXT_SET = 0x24,
    ACC_MSG_EDIT_ACK = 0x25,
    ACC_MSG_VENDOR_FIRST = 0x70,
    ACC_MSG_VENDOR_LAST = 0x7F,
};

enum { ACC_CAP_GAMEPAD = 1u, ACC_CAP_TEXT = 2u, ACC_CAP_FOCUS = 4u };
enum { ACC_TEXT_OK = 0, ACC_TEXT_INVALID = 1, ACC_TEXT_BUSY = 2 };
#define ACC_TEXT_FIELDS      4u
#define ACC_TEXT_MAX         128u
#define ACC_TEXT_CHUNK_MAX   (ACC_PAYLOAD_MAX - 4u)
#define ACC_PROMPT_LABEL_MAX 32u
#define ACC_PROMPT_SECRET    1u

typedef struct {
    uint8_t txn, field, total, offset, len;
    const uint8_t *data;
} acc_text_chunk_t;

typedef struct {
    uint8_t field, flags, max, label_len;
    char label[ACC_PROMPT_LABEL_MAX];
} acc_prompt_t;

bool acc_text_valid(const uint8_t *text, uint8_t len);
bool acc_text_chunk_unpack(const uint8_t *p, uint8_t len, acc_text_chunk_t *out);
uint8_t acc_text_chunk_pack(const acc_text_chunk_t *c, uint8_t out[ACC_PAYLOAD_MAX]);
uint8_t acc_prompt_pack(const acc_prompt_t *p, uint8_t out[4 + ACC_PROMPT_LABEL_MAX]);
bool acc_prompt_unpack(const uint8_t *p, uint8_t len, acc_prompt_t *out);

/* 焦点式文本（PROTOCOL.md「焦点式文本」）。整数小端，长度与偏移按 UTF-8 字节计。
 * TEXT_EDIT 先传 focus_id u16；其后与 TEXT_SET 共用分片格式：seq u16, flags u8, caret i16, total u16, offset u16, data。 */
#define ACC_FOCUS_TEXT_MAX   256u
#define ACC_FOCUS_HINT_MAX   32u
#define ACC_FOCUS_HEADER     9u
#define ACC_FOCUS_CHUNK_MAX  (ACC_PAYLOAD_MAX - ACC_FOCUS_HEADER)
#define ACC_FOCUS_META_FIXED 7u
#define ACC_EDIT_ACK_SIZE    5u
#define ACC_EDIT_COMMIT      1u   /* TEXT_EDIT flags */
#define ACC_EDIT_CANCEL      2u
#define ACC_SET_MASKED       1u   /* TEXT_SET flags：SECRET 焦点只给长度，不带内容 */
#define ACC_FOCUS_SECRET     1u   /* TEXT_FOCUS flags，与 TinyRT text_focus 相同 */
#define ACC_FOCUS_MULTILINE  2u
#define ACC_FOCUS_KIND_MASK  0xF0u

typedef struct {
    uint16_t seq, total, offset, len;
    uint8_t flags;
    int16_t caret;              /* -1 未知或末尾 */
    const uint8_t *data;
} acc_focus_chunk_t;

typedef struct {
    uint16_t rev, max;
    uint8_t state, flags, hint_len;   /* state 0 退出（BLUR），1 获得焦点 */
    char hint[ACC_FOCUS_HINT_MAX];
} acc_focus_meta_t;

bool acc_focus_text_valid(const uint8_t *text, uint32_t len, bool multiline);
uint8_t acc_focus_chunk_pack(const acc_focus_chunk_t *c, uint8_t out[ACC_PAYLOAD_MAX]);
bool acc_focus_chunk_unpack(const uint8_t *p, uint8_t len, acc_focus_chunk_t *out);
uint8_t acc_focus_meta_pack(const acc_focus_meta_t *m, uint8_t out[ACC_FOCUS_META_FIXED + ACC_FOCUS_HINT_MAX]);
bool acc_focus_meta_unpack(const uint8_t *p, uint8_t len, acc_focus_meta_t *out);

enum {
    ACC_WELCOME_OK = 0,
    ACC_WELCOME_VERSION = 1,
    ACC_WELCOME_CLASS = 2,
    ACC_WELCOME_BUSY = 3,
};

enum {
    ACC_BYE_NORMAL = 0,
    ACC_BYE_ERROR = 1,
    ACC_BYE_REHELLO = 2,
};

/* 按位置定义（W3C Standard Gamepad 顺序）：A 下、B 右、X 左、Y 上。 */
enum {
    ACC_BTN_A = 1u << 0, ACC_BTN_B = 1u << 1, ACC_BTN_X = 1u << 2, ACC_BTN_Y = 1u << 3,
    ACC_BTN_LB = 1u << 4, ACC_BTN_RB = 1u << 5, ACC_BTN_LT = 1u << 6, ACC_BTN_RT = 1u << 7,
    ACC_BTN_SELECT = 1u << 8, ACC_BTN_START = 1u << 9, ACC_BTN_L3 = 1u << 10, ACC_BTN_R3 = 1u << 11,
    ACC_BTN_UP = 1u << 12, ACC_BTN_DOWN = 1u << 13, ACC_BTN_LEFT = 1u << 14, ACC_BTN_RIGHT = 1u << 15,
};
#define ACC_BTN_HOME     (1u << 16)
#define ACC_BTN_RESERVED 0x00FE0000u
#define ACC_BTN_FN_MASK  0xFF000000u

#define ACC_GAMEPAD_SIZE    10u
#define ACC_HELLO_FIXED     15u
#define ACC_HELLO_NAME_MAX  32u
#define ACC_WELCOME_SIZE    4u
#define ACC_BYE_SIZE        1u
#define ACC_HOST_STATE_SIZE 4u

typedef struct {
    uint32_t buttons;
    int8_t lx, ly, rx, ry;   /* -127..127，+X 右、+Y 下 */
    uint8_t lt, rt;
} acc_gamepad_t;

typedef struct {
    uint8_t proto_minor, caps;
    uint16_t vendor_id, product_id, fw_version;
    uint32_t buttons_present;
    uint8_t axes_present, outputs, name_len;
    char name[ACC_HELLO_NAME_MAX + 1];   /* 已清洗为可打印 ASCII，以 0 结尾 */
} acc_hello_t;

typedef struct {
    uint8_t status, proto_minor, session, flags;
} acc_welcome_t;

typedef struct {
    uint8_t rumble, led;
} acc_host_state_msg_t;

void acc_gamepad_pack(const acc_gamepad_t *pad, uint8_t out[ACC_GAMEPAD_SIZE]);
/* 摇杆 -128 按 -127 处理。 */
bool acc_gamepad_unpack(const uint8_t *p, uint8_t len, acc_gamepad_t *out);
/* 返回 payload 长度；name_len 超过 32 时返回 0。 */
uint8_t acc_hello_pack(const acc_hello_t *hello, uint8_t out[ACC_HELLO_FIXED + ACC_HELLO_NAME_MAX]);
bool acc_hello_unpack(const uint8_t *p, uint8_t len, acc_hello_t *out);
void acc_welcome_pack(const acc_welcome_t *welcome, uint8_t out[ACC_WELCOME_SIZE]);
bool acc_welcome_unpack(const uint8_t *p, uint8_t len, acc_welcome_t *out);
void acc_host_state_pack(const acc_host_state_msg_t *state, uint8_t out[ACC_HOST_STATE_SIZE]);

#ifdef __cplusplus
}
#endif
