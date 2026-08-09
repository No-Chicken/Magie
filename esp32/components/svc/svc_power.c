#include "svc_power.h"

#include "esp_log.h"
#include "esp_sleep.h"

static const char *TAG = "svc_power";

void svc_power_off(void)
{
    ESP_LOGI(TAG, "powering off (deep sleep)");
    /* TODO(pmic): 换成 AXP2101 真关机，驱动就位后替换这一行。 */
    // esp_deep_sleep_start();
}
