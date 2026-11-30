#pragma once
#include "svc_transfer.h"
#include "ble_ota.h"

/* 所有 sink 共用一个操作锁；生命周期调用者先停 USB，再停 BLE。 */
esp_err_t svc_transfer_open(const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT]);
esp_err_t svc_transfer_close(void);
/* 输入窗口拒绝全部 MGMT 请求；迟到的清理只回收输入自己的窗口。 */
esp_err_t svc_transfer_open_input(void);
esp_err_t svc_transfer_close_input(void);
void svc_transfer_reset(void);
void svc_transfer_expire(void);
void svc_transfer_disconnected(svc_transfer_channel_t channel);
esp_err_t svc_transfer_close_idle(void);
esp_err_t svc_transfer_begin(svc_transfer_channel_t channel, uint8_t target,
                             uint32_t total, uint32_t *session);
esp_err_t svc_transfer_write(svc_transfer_channel_t channel, uint32_t session,
                             uint32_t offset, const void *data, size_t length);
esp_err_t svc_transfer_finish(svc_transfer_channel_t channel, uint32_t session);
esp_err_t svc_transfer_abort(svc_transfer_channel_t channel, uint32_t session);
esp_err_t svc_transfer_erase(svc_transfer_channel_t channel, uint8_t target);
/* Installed once at service startup. Only request() may block. Setting reserve on
 * a successful request holds the calling channel until START, disconnect or expiry. */
typedef struct {
    uint32_t (*epoch)(void);
    void (*invalidate)(void);
    bool (*mutates)(uint8_t op);
    uint16_t (*request)(uint32_t epoch,uint8_t op,const uint8_t *data,uint16_t length,
                        uint8_t *reply,uint16_t *reply_length,bool *reserve);
} svc_transfer_management_ops_t;
void svc_transfer_register_management(const svc_transfer_management_ops_t *permanent);
uint16_t svc_transfer_management(svc_transfer_channel_t channel,uint8_t op,
    const uint8_t *data,uint16_t length,uint8_t *reply,uint16_t *reply_length);
