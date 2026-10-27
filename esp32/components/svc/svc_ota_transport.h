#pragma once
#include "svc_ota.h"

/* 适配器只负责传输，固件校验与 Flash 生命周期由 svc_ota 所有。 */
#define SVC_OTA_BLOCK_MAX 32768U
esp_err_t svc_ota_session_begin(svc_transfer_channel_t channel, uint32_t total, uint32_t *session);
esp_err_t svc_ota_session_write(svc_transfer_channel_t channel, uint32_t session,
                               uint32_t offset, const void *data, size_t length);
esp_err_t svc_ota_session_finish(svc_transfer_channel_t channel, uint32_t session);
esp_err_t svc_ota_session_abort(svc_transfer_channel_t channel, uint32_t session);
/* 协议终止错误保留错误与进度；手动取消仍用 abort 回到等待状态。 */
esp_err_t svc_ota_session_fail(svc_transfer_channel_t channel, uint32_t session, esp_err_t error);
void svc_ota_transport_connected(svc_transfer_channel_t channel, bool connected);

esp_err_t svc_ota_usb_start(void);
esp_err_t svc_ota_usb_stop(void);
/* 开发控制台通过同一任务轮询 USB 接收器，防止竞争读取。 */
bool svc_ota_usb_poll(void);
/* 调试桥构建里由 EEDB 任务统一读 USB，再把同一批字节交给这里；返回接收窗口是否打开。 */
bool svc_ota_usb_ingest(const uint8_t *data, int length);
int svc_ota_usb_console_read(void *data, uint32_t length, uint32_t wait);
