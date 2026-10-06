#include "sdkconfig.h"
#include "bsp_diagnostics.h"
#if CONFIG_EEBADGE_HARDWARE_DIAGNOSTICS
#include "bsp_audio.h"
#include "bsp_haptic.h"
#include "bsp_imu.h"
#include "bsp_rtc.h"
#include "bsp_private.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
void bsp_diagnostics_run(void)
{
    const char *tag="board_test";
    ESP_LOGI(tag,"bench diagnostics begin; hardware results require human confirmation");
    const uint8_t addresses[]={0x15,0x34,0x18,0x51,0x6A,0x6B};
    for(unsigned i=0;i<sizeof(addresses);i++) {
        esp_err_t probe=i2c_master_probe(bsp_priv_i2c_bus(),addresses[i],100);
        ESP_LOGI(tag,"I2C probe 0x%02X=%s",addresses[i],esp_err_to_name(probe));
    }
    esp_err_t err=bsp_imu_init(BSP_IMU_RATE_NORMAL);
    if(err==ESP_OK) {
        for(unsigned i=0;i<8;i++) {
            bsp_imu_data_t sample;
            vTaskDelay(pdMS_TO_TICKS(100));
            err=bsp_imu_read(&sample);
            if(err!=ESP_OK)break;
            ESP_LOGI(tag,"IMU accel=%.3f,%.3f,%.3f gyro=%.2f,%.2f,%.2f temp=%.1f",
                     sample.accel_x,sample.accel_y,sample.accel_z,
                     sample.gyro_x,sample.gyro_y,sample.gyro_z,sample.temperature);
        }
    }
    ESP_LOGI(tag,"IMU result=%s",esp_err_to_name(err));
    err=bsp_rtc_init();
    ESP_LOGI(tag,"RTC init=%s",esp_err_to_name(err));
    err=bsp_audio_tone(1000,300);
    ESP_LOGI(tag,"speaker write=%s (confirm audible tone)",esp_err_to_name(err));
    int peak=bsp_audio_mic_monitor(3);
    ESP_LOGI(tag,"MIC peak=%d (compare quiet and voice)",peak);
    (void)bsp_audio_enable(false);
    (void)bsp_audio_deinit();
    err=bsp_haptic_pulse(50,150);
    ESP_LOGI(tag,"motor pulse=%s (confirm brief vibration)",esp_err_to_name(err));
    vTaskDelay(pdMS_TO_TICKS(200));
    (void)bsp_haptic_stop();
    ESP_LOGI(tag,"bench diagnostics end");
}
#else
void bsp_diagnostics_run(void) {}
#endif
