#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/*
 * pogo 外设服务：驱动 acc_proto 吧唧侧会话，把手柄输入交给 svc_apps（Guest kind 8）。
 * 外设通道处理手柄输入和已授权应用的 DIY 消息，不依赖管理、OTA、设置或传输模块。没有外设口的板返回 NOT_SUPPORTED。
 */
esp_err_t svc_accessory_start(void);
/* Type-C 有线输入（EEOT ACC 消息）的会话状态。前台应用运行时由 USB 接收任务驱动。 */
esp_err_t svc_usb_input_init(void);

/* 出厂测试期间暂停配件协议。退出时恢复 TX 并重新检测配件。 */
esp_err_t svc_accessory_hwtest_set_active(bool active);
esp_err_t svc_accessory_hwtest_tx_low(bool low);

/* TinyRT worker only. Begin/end delimit one authorized app session.
 * next/finish delimit one ACC_DATA event; a short read can be retried. */
void svc_accessory_guest_session(bool enable);
bool svc_accessory_guest_next(int32_t *type, int32_t *len);
void svc_accessory_guest_finish(void);
int32_t svc_accessory_guest_send(uint32_t type, const void *src, uint32_t len);
int32_t svc_accessory_guest_read(void *dst, uint32_t capacity);

typedef struct {
    uint32_t phase;   /* 0 ABSENT，1 WAIT_HELLO，2 ACTIVE */
    uint32_t crc_err, len_err, ver_err, unknown_type, seq_gap, rate_drop;
    uint32_t overflow, cobs_err;
} svc_accessory_stats_t;
esp_err_t svc_accessory_stats_get(svc_accessory_stats_t *out);
#ifdef __cplusplus
}
#endif
