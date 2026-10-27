/*
 * acc_proto L1 链路层与 UART 定界（COBS），格式见 ../PROTOCOL.md。
 *
 * 纯 C，只依赖标准头：主机测试与外设固件可以整个目录拷走直接编译。
 * 所有缓冲都是定长数组，解析失败只返回错误码，不断言。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ACC_PROTO_VERSION 1u
#define ACC_FRAME_HEADER  4u
#define ACC_FRAME_MIN     6u
#define ACC_FRAME_MAX     64u
#define ACC_PAYLOAD_MAX   58u
/* COBS(64) 最长 65 字节，再加 0x00 分隔符。 */
#define ACC_WIRE_MAX      66u

/* acc_frame_decode 的错误码，按检查顺序排列。 */
enum {
    ACC_FRAME_ERR_SHORT = -1,
    ACC_FRAME_ERR_LEN = -2,
    ACC_FRAME_ERR_CRC = -3,
    ACC_FRAME_ERR_VER = -4,
};

/* CRC-16/CCITT-FALSE：poly 0x1021，init 0xFFFF，不反射，xorout 0。 */
uint16_t acc_crc16(const uint8_t *data, size_t n);
/* out 至少 n + n / 254 + 1 字节；返回编码长度，不含结尾 0x00。 */
size_t acc_cobs_encode(const uint8_t *in, size_t n, uint8_t *out);
/* out 至少 n 字节，可与 in 相同；出错返回 0。 */
size_t acc_cobs_decode(const uint8_t *in, size_t n, uint8_t *out);

/* 编码内帧（ver..crc16）；len > ACC_PAYLOAD_MAX 返回 0。 */
size_t acc_frame_encode(uint8_t type, uint8_t seq, const void *payload, uint8_t len,
                        uint8_t out[ACC_FRAME_MAX]);

typedef struct {
    uint8_t type, seq, len;
    const uint8_t *payload;   /* 指向传入的 buf，生命周期同 buf */
} acc_frame_t;
/* 0 成功，<0 为 ACC_FRAME_ERR_*。 */
int acc_frame_decode(const uint8_t *buf, size_t n, acc_frame_t *out);

/* UART 接收：逐字节喂入，凑齐一帧返回内帧长度，否则返回 0。 */
typedef struct {
    uint8_t buf[ACC_WIRE_MAX];
    size_t n;
    bool discarding;
    uint32_t overflows, cobs_errors;
} acc_uart_rx_t;
size_t acc_uart_rx_feed(acc_uart_rx_t *rx, uint8_t byte, uint8_t frame[ACC_FRAME_MAX]);

#ifdef __cplusplus
}
#endif
