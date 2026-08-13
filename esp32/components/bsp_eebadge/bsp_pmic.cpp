/*
 * PMIC block of the BSP: AXP2101 battery charger / power management IC.
 *
 * XPowersLib is a C++ template library, so this one translation unit is C++ and
 * exports a plain C surface. Nothing above it needs to know.
 *
 * Polled, not interrupt-driven. The board does route the PMIC's IRQ line to
 * GPIO45, but the pinned XPowersLib reads the interrupt status registers in the
 * wrong order (see BOARD_PMIC_IRQ_GPIO in board.h), which makes every
 * isXxxIrq() unreliable. Polling touches none of that code path.
 *
 * Deliberately does not touch any of the DCDC/ALDO rail settings: those rails
 * feed the panel, the codec and the SoC itself, and the bootloader already
 * found them in a working state. Only the ADC measurement channels are enabled
 * here, since without them the voltage reads back as zero.
 */
#include "sdkconfig.h"

#include "esp_check.h"
#include "esp_log.h"

#include "bsp_eebadge.h"
#include "bsp_private.h"
#include "boards/board_select.h"

#if BOARD_HAS_PMIC_AXP2101
/* Included directly rather than via XPowersLib.h, which would also drag in the
   AXP192/AXP202/SY6970/HUSB238 headers we have no part for. */
#include "XPowersAXP2101.hpp"
#endif

static const char *TAG = "bsp_pmic";

#if BOARD_HAS_PMIC_AXP2101

static XPowersAXP2101 s_pmu;
static bool           s_ready = false;

extern "C" esp_err_t bsp_pmic_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(bsp_priv_i2c_init(), TAG, "i2c init failed");

    /* begin() reads IC_TYPE and only succeeds on a real AXP2101, so this
       doubles as the presence check. */
    ESP_RETURN_ON_FALSE(s_pmu.begin(bsp_priv_i2c_bus(), BOARD_I2C_ADDR_PMIC),
                        ESP_ERR_NOT_FOUND, TAG, "axp2101 not responding at 0x%02X",
                        BOARD_I2C_ADDR_PMIC);

    /* Battery detection and the battery-voltage ADC channel; without these
       isBatteryConnect() and getBattVoltage() report nothing useful. */
    s_pmu.enableBattDetection();
    s_pmu.enableBattVoltageMeasure();
    s_pmu.enableVbusVoltageMeasure();
    s_pmu.enableSystemVoltageMeasure();

    s_ready = true;
    ESP_LOGI(TAG, "AXP2101 ready (chip id 0x%02X)", s_pmu.getChipID());
    return ESP_OK;
}

extern "C" esp_err_t bsp_pmic_get_status(bsp_pmic_status_t *out)
{
    ESP_RETURN_ON_FALSE(out, ESP_ERR_INVALID_ARG, TAG, "null out");
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "pmic not initialized");

    out->battery_connected = s_pmu.isBatteryConnect();
    /* Both of these already return the no-battery sentinel themselves: -1 for
       the percentage, 0 mV for the voltage. */
    out->battery_percent   = s_pmu.getBatteryPercent();
    out->battery_mv        = s_pmu.getBattVoltage();
    out->vbus_present      = s_pmu.isVbusIn();
    out->charging          = s_pmu.isCharging();
    return ESP_OK;
}

extern "C" esp_err_t bsp_pmic_shutdown(void)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "pmic not initialized");

    ESP_LOGW(TAG, "powering off");
    /* Everything but VRTC goes away, so the RTC keeps time. Control does not
       come back from this in practice -- the SoC loses its supply mid-call --
       but returning ESP_OK keeps the signature honest if it somehow does. */
    s_pmu.shutdown();
    return ESP_OK;
}

#else /* !BOARD_HAS_PMIC_AXP2101 */

extern "C" esp_err_t bsp_pmic_init(void)
{
    ESP_LOGD(TAG, "no PMIC on this board profile");
    return ESP_ERR_NOT_SUPPORTED;
}

extern "C" esp_err_t bsp_pmic_get_status(bsp_pmic_status_t *out) { (void)out; return ESP_ERR_NOT_SUPPORTED; }
extern "C" esp_err_t bsp_pmic_shutdown(void)                     { return ESP_ERR_NOT_SUPPORTED; }

#endif /* BOARD_HAS_PMIC_AXP2101 */
