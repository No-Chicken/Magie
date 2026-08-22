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

/* BSP 的充电阶段枚举 -> 中文短名。这层转换放在 svc 而不是 BSP，因为 BSP 的
   bsp_pmic_charge_state_str() 是给日志用的英文，而这里是要显示给用户的。
   将来要做多语言的话，这里换成返回 i18n key。 */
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
