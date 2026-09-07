#include <stdio.h>
#include <stdlib.h>

#include "svc_power.h"
#include "bsp_pmic.h"

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

/* BSP 桩只替代设备访问；初始化、错误汇总和幂等逻辑使用生产 svc_power。 */
static esp_err_t init_error, charge_error, key_error, protection_error;
static unsigned init_calls, charge_calls, key_calls, protection_calls;
static bool device_ready;
static int charge_ma, warn_percent, shutdown_percent;
static bsp_pmic_press_on_t press_on;
static bsp_pmic_press_off_t press_off;

esp_err_t bsp_pmic_init(void)
{
    ++init_calls;
    device_ready = init_error == ESP_OK;
    return init_error;
}

esp_err_t bsp_pmic_set_charge_current(int milliamps)
{
    CHECK(device_ready);
    ++charge_calls;
    charge_ma = milliamps;
    return charge_error;
}

esp_err_t bsp_pmic_set_key_timing(bsp_pmic_press_on_t on, bsp_pmic_press_off_t off)
{
    CHECK(device_ready);
    ++key_calls;
    press_on = on;
    press_off = off;
    return key_error;
}

esp_err_t bsp_pmic_set_battery_protection(int warn, int shutdown)
{
    CHECK(device_ready);
    ++protection_calls;
    warn_percent = warn;
    shutdown_percent = shutdown;
    return protection_error;
}

int bsp_pmic_get_charge_current(void) { CHECK(device_ready); return charge_ma; }

esp_err_t bsp_pmic_get_status(bsp_pmic_status_t *out)
{
    CHECK(device_ready);
    *out = (bsp_pmic_status_t) {
        .battery_percent = 42, .battery_mv = 3800, .charging = false,
        .vbus_present = true, .battery_connected = true,
        .charge_state = BSP_PMIC_CHARGE_DONE,
    };
    return ESP_OK;
}

esp_err_t bsp_pmic_shutdown(void) { CHECK(false); return ESP_FAIL; }
void esp_deep_sleep_start(void) { CHECK(false); }

static void check_policy_attempt(void)
{
    CHECK(charge_calls == 1 && key_calls == 1 && protection_calls == 1);
    CHECK(charge_ma == 300);
    CHECK(press_on == BSP_PMIC_PRESS_ON_512MS && press_off == BSP_PMIC_PRESS_OFF_4S);
    CHECK(warn_percent == 15 && shutdown_percent == 5);
    CHECK(svc_power_battery_warn_percent_get() == warn_percent);
}

static void check_failure(esp_err_t charge, esp_err_t key, esp_err_t protection,
                          esp_err_t expected)
{
    charge_error = charge;
    key_error = key;
    protection_error = protection;
    charge_calls = key_calls = protection_calls = 0;
    CHECK(svc_power_init() == expected);
    check_policy_attempt();

    /* 配置失败不能关闭状态读取；软件低电阈值仍由同一服务策略提供。 */
    svc_battery_t battery;
    CHECK(svc_power_battery_get(&battery) == ESP_OK);
    CHECK(battery.percent == 42 && battery.millivolts == 3800);
    CHECK(battery.usb_present && battery.battery_present && !battery.charging);
}

int main(void)
{
    CHECK(svc_power_battery_warn_percent_get() == 15 && init_calls == 0);
    init_error = ESP_ERR_NOT_SUPPORTED;
    CHECK(svc_power_init() == ESP_ERR_NOT_SUPPORTED);
    CHECK(charge_calls == 0 && key_calls == 0 && protection_calls == 0);
    init_error = ESP_OK;

    check_failure(ESP_FAIL, ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_ARG, ESP_FAIL);
    check_failure(ESP_OK, ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE);
    check_failure(ESP_OK, ESP_OK, ESP_FAIL, ESP_FAIL);
    check_failure(ESP_OK, ESP_OK, ESP_OK, ESP_OK);

    /* 成功初始化后再次调用不得重写寄存器，避免覆盖后续有效配置。 */
    unsigned before = init_calls;
    charge_ma = 200;
    CHECK(svc_power_init() == ESP_OK);
    CHECK(init_calls == before && charge_ma == 200);
    CHECK(charge_calls == 1 && key_calls == 1 && protection_calls == 1);
    puts("PASS power policy defaults, failure continuation, retry, battery reads and idempotence");
    return 0;
}
