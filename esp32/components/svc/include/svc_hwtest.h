/*
 * 隐藏硬件测试页的后台接口：喇叭、麦克风、IMU、马达、pogo 串口。
 * 全部在 LVGL 线程调用且不阻塞；结果由人工判断，不保存。
 * 喇叭与麦克风共用 codec，与 TinyRT 音频互斥，忙时返回 ESP_ERR_INVALID_STATE。
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/* 后台播 1 kHz 正弦约 1 s。 */
esp_err_t svc_hwtest_speaker_beep(void);
/* 后台持续录音，每 100 ms 更新一次峰值电平。 */
esp_err_t svc_hwtest_mic_start(void);
void svc_hwtest_mic_stop(void);
bool svc_hwtest_mic_running(void);
/* 最近 100 ms 的峰值占满量程百分比 0..100；尚无数据返回 -1。 */
int svc_hwtest_mic_level(void);
/* 最新加速度，单位 mg；IMU 超过 500 ms 没有新采样返回 ESP_ERR_TIMEOUT。 */
esp_err_t svc_hwtest_imu_get(int32_t accel_mg[3]);
/* 80% 强度振动 500 ms。 */
esp_err_t svc_hwtest_haptic_pulse(void);
/* 进入测试页时接管 pogo UART，离开时由 stop_all 恢复。 */
esp_err_t svc_hwtest_pogo_begin(void);
/* true：pogo TX 持续拉低（点亮治具 LED）；false：恢复。 */
esp_err_t svc_hwtest_pogo_tx_low(bool low);
/* 治具按钮把 RX 拉到 3V3 时为 true。 */
bool svc_hwtest_pogo_rx_high(void);
/* 离开测试页时调用：请求停止音频（本次 I2S 读写返回后退出），恢复 TX，停马达。 */
void svc_hwtest_stop_all(void);
#ifdef __cplusplus
}
#endif
