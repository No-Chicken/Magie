/*
 * acc_proto L2 会话层，吧唧侧状态机（PROTOCOL.md "吧唧侧状态机"）。
 *
 * 时间由调用方传入，便于主机测试。L0 由调用方负责：send 收到的是内帧，
 * on_frame 传入的也是 COBS 解码后的内帧。调用方在每次调用后读 phase，
 * 据此切换 RX 引脚功能（ABSENT 用 GPIO 中断，其余状态开 UART）。
 * 非线程安全：一个 acc_host_t 只由一个任务驱动。
 */
#pragma once

#include "acc_frame.h"
#include "acc_msg.h"
#include "acc_vendor.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ACC_HOST_PRESENT_MS      10u
#define ACC_HOST_ABSENT_MS       50u
#define ACC_HOST_TIMEOUT_MS      350u
#define ACC_HOST_STATE_MS        200u
#define ACC_HOST_REHELLO_MS      100u
#define ACC_HOST_CRC_WINDOW_MS   1000u
#define ACC_HOST_CRC_LIMIT       20u
#define ACC_HOST_RATE_WINDOW_MS  100u
#define ACC_HOST_RATE_LIMIT      50u

typedef enum {
    ACC_HOST_ABSENT = 0,
    ACC_HOST_WAIT_HELLO,
    ACC_HOST_ACTIVE,
} acc_host_phase_t;

typedef struct {
    int (*send)(void *ctx, const uint8_t *frame, size_t n);
    /* 完整状态，bit16..23 已清零；connected=false 时 state 全 0。 */
    void (*on_gamepad)(void *ctx, const acc_gamepad_t *state, bool connected);
    /* HOME 从 0 变 1 时调用。 */
    void (*on_home)(void *ctx);
    void *ctx;
    acc_vendor_receive_t on_vendor;
    uint8_t (*on_text)(void *ctx, uint8_t field, const uint8_t *text, uint8_t len);
} acc_host_ops_t;

typedef struct {
    uint32_t crc_err, len_err, ver_err, unknown_type, seq_gap, rate_drop;
} acc_host_stats_t;

typedef struct {
    uint8_t buf[ACC_TEXT_MAX];
    uint8_t got, total, txn, last_txn, last_status;
    bool completed;
} acc_text_rx_t;

typedef struct {
    acc_text_rx_t text[ACC_TEXT_FIELDS];
    acc_prompt_t prompts[ACC_TEXT_FIELDS];
    uint8_t revoked;
    bool link_managed;
    acc_vendor_limit_t vendor_tx, vendor_rx;
    const acc_host_ops_t *ops;
    acc_host_phase_t phase;
    bool rx_high, home, seq_valid;
    uint8_t session, tx_seq, rx_seq;
    uint32_t level_since, last_rx_ms, last_state_ms, last_rehello_ms;
    uint32_t crc_window_ms, crc_count, rate_window_ms, rate_count;
    acc_hello_t hello;
    acc_gamepad_t pad;
    acc_host_stats_t stats;
} acc_host_t;

void acc_host_init(acc_host_t *host, const acc_host_ops_t *ops);
/* Transport supplies authenticated presence and owns disconnect detection. */
void acc_host_init_link(acc_host_t *host, const acc_host_ops_t *ops);
void acc_host_link(acc_host_t *host, uint32_t now_ms, bool up);
int acc_host_set_prompt(acc_host_t *host, const acc_prompt_t *p);
/* Withdraw advertised fields and discard partial text across app lifetimes. */
void acc_host_clear_prompts(acc_host_t *host);
/* RX 电平：ABSENT 时由边沿中断驱动，其余状态由调用方周期采样。 */
void acc_host_rx_level(acc_host_t *host, uint32_t now_ms, bool high);
void acc_host_on_frame(acc_host_t *host, uint32_t now_ms, const uint8_t *frame, size_t n);
/* 每 10 ms 左右调用一次。 */
void acc_host_tick(acc_host_t *host, uint32_t now_ms);

/* 0 sent, 1 rate limited, -2 disconnected, -1 invalid or send failed. */
int acc_host_send_vendor(acc_host_t *session, uint32_t now, uint32_t type,
                          const void *payload, uint32_t len);

#ifdef __cplusplus
}
#endif
