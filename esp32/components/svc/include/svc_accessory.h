#pragma once
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/*
 * pogo 外设服务：驱动 acc_proto 吧唧侧会话，把手柄输入交给 svc_apps（Guest kind 8）。
 * 外设通道只能输入，不依赖管理、OTA、设置或传输模块。没有外设口的板返回 NOT_SUPPORTED。
 */
esp_err_t svc_accessory_start(void);

typedef struct {
    uint32_t phase;   /* 0 ABSENT，1 WAIT_HELLO，2 ACTIVE */
    uint32_t crc_err, len_err, ver_err, unknown_type, seq_gap, rate_drop;
    uint32_t overflow, cobs_err;
} svc_accessory_stats_t;
esp_err_t svc_accessory_stats_get(svc_accessory_stats_t *out);
#ifdef __cplusplus
}
#endif
