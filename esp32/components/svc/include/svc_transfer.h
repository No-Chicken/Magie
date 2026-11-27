#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
/* 介质编号沿用现有状态协议；不再保存用户偏好。 */
typedef enum {
    SVC_TRANSFER_BLE = 0,
    SVC_TRANSFER_USB = 2,
    SVC_TRANSFER_COUNT = 3
} svc_transfer_channel_t;
static inline bool svc_transfer_channel_valid(svc_transfer_channel_t channel)
{ return channel == SVC_TRANSFER_BLE || channel == SVC_TRANSFER_USB; }

/* 最近取得接收权的介质，仅用于状态显示。 */
svc_transfer_channel_t svc_transfer_channel(void);

bool svc_transfer_usb_owned(void);
#ifdef __cplusplus
}
#endif
