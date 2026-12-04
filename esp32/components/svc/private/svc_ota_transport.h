#pragma once
#include "sdkconfig.h"
#include "svc_ota.h"

/* 适配器只负责传输，固件校验与 Flash 生命周期由 svc_ota 所有。 */
#define SVC_OTA_BLOCK_MAX 32768U
#define OTA_WIRE_MAX (SVC_OTA_BLOCK_MAX + 12U)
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
/* 前台应用运行期间的输入模式：只应答 ACC，传输类请求照旧不应答，直到接收页打开。 */
esp_err_t svc_ota_usb_input(bool on);
#if CONFIG_MAGIE_EEDB
/* 调试桥只交付已分派的 EEOT 帧。first 为完整头，长度为零推进超时。 */
void svc_ota_usb_ingest(const uint8_t *data, size_t length, bool first);
#else
bool svc_ota_usb_ingest(const uint8_t *data, int length);
#endif
