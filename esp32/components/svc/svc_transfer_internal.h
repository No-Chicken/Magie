#pragma once
#include "svc_transfer.h"
#include "ble_ota.h"

/* 所有 sink 共用一个操作锁；生命周期调用者先停 USB，再停 BLE。 */
esp_err_t svc_transfer_open(const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT]);
esp_err_t svc_transfer_close(void);
void svc_transfer_reset(void);
esp_err_t svc_transfer_resume_wifi(void);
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
uint16_t svc_transfer_management(svc_transfer_channel_t channel,uint8_t op,
    const uint8_t *data,uint16_t length,uint8_t *reply,uint16_t *reply_length);
