#pragma once
#include <stdbool.h>
/* 稳定 NVS 编号：1 为已停用通道保留，禁止重新解释历史值。 */
typedef enum {
    SVC_TRANSFER_BLE = 0,
    SVC_TRANSFER_USB = 2,
    SVC_TRANSFER_COUNT = 3
} svc_transfer_channel_t;
static inline bool svc_transfer_channel_valid(svc_transfer_channel_t channel)
{ return channel == SVC_TRANSFER_BLE || channel == SVC_TRANSFER_USB; }
