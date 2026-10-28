/*
 * 共用的 GPIO ISR 服务。PMIC IRQ 和 pogo 外设口在线检测都挂在上面；IDF 对重复安装会打
 * 一条错误日志，所以由这里统一只装一次。IRAM 标志意味着所有挂上来的 handler 都要 IRAM_ATTR。
 */
#include "bsp_private.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_installed;

esp_err_t bsp_priv_gpio_isr_init(void)
{
    portENTER_CRITICAL(&s_lock);
    bool installed = s_installed;
    portEXIT_CRITICAL(&s_lock);
    if (installed) return ESP_OK;
    esp_err_t err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if (err == ESP_OK) {
        portENTER_CRITICAL(&s_lock);
        s_installed = true;
        portEXIT_CRITICAL(&s_lock);
    }
    return err;
}
