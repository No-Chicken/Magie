#include "svc_power.h"

#include "esp_log.h"
#include "esp_sleep.h"

#include "bsp_eebadge.h"

static const char *TAG = "svc_power";

void svc_power_off(void)
{
    ESP_LOGI(TAG, "powering off");

    /* 真关机：PMIC 断掉除 VRTC 以外的所有电源轨。正常情况下这行不会返回。 */
    esp_err_t err = bsp_pmic_init();
    if (err == ESP_OK) {
        err = bsp_pmic_shutdown();
    }

    /* 走到这里说明 PMIC 关不掉（没这颗芯片、I2C 挂了，或者关机命令没生效）。
       退回深度睡眠：功耗不如真关机，但至少屏和 CPU 停了，按复位键能回来。 */
    ESP_LOGE(TAG, "PMIC shutdown failed (%s), falling back to deep sleep",
             esp_err_to_name(err));
    esp_deep_sleep_start();
}
