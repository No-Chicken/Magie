#include "app.h"
#include "tasks/task_menu_runtime.h"
#include "tasks/task_pmic.h"
#include "tasks/task_imu.h"
#include "app_button.h"
#include "esp_log.h"

void app_set_persistence_available(bool available)
{
    (void)available;
}

void app_start(void)
{
    esp_err_t err = task_menu_runtime_start();
    if (err != ESP_OK) {
        ESP_LOGE("app", "menu runtime: %s", esp_err_to_name(err));
    }
    task_pmic_start();
    task_imu_start();
    (void)app_button_start();
}
