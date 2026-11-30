/*
 * acc_proto L2 会话层，外设侧参考状态机（PROTOCOL.md "外设侧状态机"）。
 *
 * 给外设开发者整目录拷走使用；吧唧固件不编译它，只有主机测试覆盖。
 * 接口与 acc_host_session.h 对称：时间由调用方传入，send 收发的都是内帧。
 */
#pragma once

#include "acc_frame.h"
#include "acc_msg.h"
#include "acc_vendor.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ACC_DEVICE_HELLO_MS     100u
#define ACC_DEVICE_REJECTED_MS  1000u
#define ACC_DEVICE_MIN_GAP_MS   4u
#define ACC_DEVICE_HEARTBEAT_MS 100u
#define ACC_DEVICE_TIMEOUT_MS   600u

typedef enum { ACC_DEVICE_IDLE = 0, ACC_DEVICE_ACTIVE } acc_device_phase_t;

typedef struct {
    int (*send)(void *ctx, const uint8_t *frame, size_t n);
    void *ctx;
    acc_vendor_receive_t on_vendor;
    void (*on_prompt)(void *ctx, const acc_prompt_t *prompt);
    void (*on_text_ack)(void *ctx, uint8_t field, uint8_t status);
} acc_device_ops_t;

typedef struct {
    uint8_t text[ACC_TEXT_MAX];
    uint8_t field_txn[ACC_TEXT_FIELDS];
    uint8_t txn, field, text_len, retries;
    bool pending;
    uint32_t sent_text_ms;
    acc_vendor_limit_t vendor_tx, vendor_rx;
    const acc_device_ops_t *ops;
    acc_device_phase_t phase;
    bool rejected, hello_due, dirty;
    uint8_t tx_seq, session, hello_len;
    uint8_t hello[ACC_HELLO_FIXED + ACC_HELLO_NAME_MAX];
    uint32_t last_hello_ms, last_rx_ms, last_input_ms;
    acc_gamepad_t pad;
} acc_device_t;

/* HELLO 内容固定不变；name_len 超过 32 时按 0 处理。上电后第一次 tick 立即发 HELLO。 */
void acc_device_init(acc_device_t *dev, const acc_device_ops_t *ops, const acc_hello_t *hello);
/* 状态变化立即发送，但两帧间隔不小于 4 ms，余下的由 tick 补发。 */
void acc_device_set_input(acc_device_t *dev, uint32_t now_ms, const acc_gamepad_t *pad);
void acc_device_on_frame(acc_device_t *dev, uint32_t now_ms, const uint8_t *frame, size_t n);
/* 每 1..4 ms 调用一次。 */
void acc_device_tick(acc_device_t *dev, uint32_t now_ms);

/* 0 queued, 1 previous field awaiting ACK, -2 disconnected, -1 invalid/send failed. */
int acc_device_send_text(acc_device_t *dev, uint32_t now_ms, uint8_t field,
                         const void *text, uint8_t len);

/* 0 sent, 1 rate limited, -2 disconnected, -1 invalid or send failed. */
int acc_device_send_vendor(acc_device_t *session, uint32_t now, uint32_t type,
                          const void *payload, uint32_t len);

#ifdef __cplusplus
}
#endif
