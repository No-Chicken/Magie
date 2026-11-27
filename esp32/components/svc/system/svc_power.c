#include "svc_power.h"

#include "esp_log.h"
#include "esp_sleep.h"

#include "bsp_pmic.h"

static const char *TAG = "svc_power";

/* 产品电源策略。充电限流须与电池规格匹配；寄存器在电池断开后可能复位，
   因此每次启动应用默认值。硬件保护不依赖采集任务持续运行。 */
#define SVC_POWER_CHARGE_CURRENT_MA  (300)
#define SVC_POWER_PRESS_ON           BSP_PMIC_PRESS_ON_512MS
#define SVC_POWER_PRESS_OFF          BSP_PMIC_PRESS_OFF_4S
#define SVC_POWER_WARN_PERCENT       (15)
#define SVC_POWER_SHUTDOWN_PERCENT   (5)

static bool s_initialized;

esp_err_t svc_power_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    esp_err_t err = bsp_pmic_init();
    if (err != ESP_OK) {
        return err;
    }

    /* 各项配置独立尝试，避免一项失败使其余保护策略未被应用。 */
    esp_err_t result = ESP_OK;
    err = bsp_pmic_set_charge_current(SVC_POWER_CHARGE_CURRENT_MA);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "charge current not set: %s", esp_err_to_name(err));
        result = err;
    }

    err = bsp_pmic_set_key_timing(SVC_POWER_PRESS_ON, SVC_POWER_PRESS_OFF);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "key timing not set: %s", esp_err_to_name(err));
        if (result == ESP_OK) result = err;
    }

    err = bsp_pmic_set_battery_protection(SVC_POWER_WARN_PERCENT, SVC_POWER_SHUTDOWN_PERCENT);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "battery protection not armed: %s", esp_err_to_name(err));
        if (result == ESP_OK) result = err;
    }

    ESP_LOGI(TAG, "charge current limit reads back as %d mA", bsp_pmic_get_charge_current());
    s_initialized = result == ESP_OK;
    return result;
}

int svc_power_battery_warn_percent_get(void)
{
    return SVC_POWER_WARN_PERCENT;
}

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

/* 将充电阶段映射为中文显示文案；BSP 的英文字符串用于日志。 */
static const char *stage_str(bsp_pmic_charge_state_t state)
{
    switch (state) {
    case BSP_PMIC_CHARGE_NONE:    return "未充电";
    case BSP_PMIC_CHARGE_TRICKLE: return "涓流充电";
    case BSP_PMIC_CHARGE_PRE:     return "预充电";
    case BSP_PMIC_CHARGE_CC:      return "恒流充电";
    case BSP_PMIC_CHARGE_CV:      return "恒压充电";
    case BSP_PMIC_CHARGE_DONE:    return "已充满";
    default:                      return "未知";
    }
}

esp_err_t svc_power_battery_get(svc_battery_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 幂等，所以不用要求调用方先初始化。没有 PMIC 的板型在这里就返回
       ESP_ERR_NOT_SUPPORTED，调用方据此决定是否显示电池图标。 */
    esp_err_t err = bsp_pmic_init();
    if (err != ESP_OK) {
        return err;
    }

    bsp_pmic_status_t st;
    err = bsp_pmic_get_status(&st);
    if (err != ESP_OK) {
        return err;
    }

    out->percent         = st.battery_percent;
    out->millivolts      = st.battery_mv;
    out->charging        = st.charging;
    out->usb_present     = st.vbus_present;
    out->battery_present = st.battery_connected;
    out->stage           = stage_str(st.charge_state);
    return ESP_OK;
}
