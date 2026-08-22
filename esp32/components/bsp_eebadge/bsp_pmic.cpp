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

/* Chip charge-status code -> our board-agnostic enum. A table rather than a
   cast: the two enums agreeing today is a coincidence, not a contract. */
static bsp_pmic_charge_state_t translate_charge_state(xpowers_chg_status_t raw)
{
    switch (raw) {
    case XPOWERS_AXP2101_CHG_TRI_STATE:  return BSP_PMIC_CHARGE_TRICKLE;
    case XPOWERS_AXP2101_CHG_PRE_STATE:  return BSP_PMIC_CHARGE_PRE;
    case XPOWERS_AXP2101_CHG_CC_STATE:   return BSP_PMIC_CHARGE_CC;
    case XPOWERS_AXP2101_CHG_CV_STATE:   return BSP_PMIC_CHARGE_CV;
    case XPOWERS_AXP2101_CHG_DONE_STATE: return BSP_PMIC_CHARGE_DONE;
    case XPOWERS_AXP2101_CHG_STOP_STATE:
    default:                             return BSP_PMIC_CHARGE_NONE;
    }
}

/*
 * Charge current: the chip's steps are uneven (100/125/150/175/200, then 100 mA
 * apart up to 1000), so this is a table rather than arithmetic. Ordered so the
 * search can stop at the first step that exceeds the request.
 */
struct charge_curr_step {
    int     ma;
    uint8_t opt;
};
static const charge_curr_step s_charge_curr[] = {
    { 100,  XPOWERS_AXP2101_CHG_CUR_100MA  },
    { 125,  XPOWERS_AXP2101_CHG_CUR_125MA  },
    { 150,  XPOWERS_AXP2101_CHG_CUR_150MA  },
    { 175,  XPOWERS_AXP2101_CHG_CUR_175MA  },
    { 200,  XPOWERS_AXP2101_CHG_CUR_200MA  },
    { 300,  XPOWERS_AXP2101_CHG_CUR_300MA  },
    { 400,  XPOWERS_AXP2101_CHG_CUR_400MA  },
    { 500,  XPOWERS_AXP2101_CHG_CUR_500MA  },
    { 600,  XPOWERS_AXP2101_CHG_CUR_600MA  },
    { 700,  XPOWERS_AXP2101_CHG_CUR_700MA  },
    { 800,  XPOWERS_AXP2101_CHG_CUR_800MA  },
    { 900,  XPOWERS_AXP2101_CHG_CUR_900MA  },
    { 1000, XPOWERS_AXP2101_CHG_CUR_1000MA },
};
static const size_t CHARGE_CURR_N = sizeof(s_charge_curr) / sizeof(s_charge_curr[0]);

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
    out->charge_state      = translate_charge_state(s_pmu.getChargerStatus());
    return ESP_OK;
}

extern "C" const char *bsp_pmic_charge_state_str(bsp_pmic_charge_state_t state)
{
    switch (state) {
    case BSP_PMIC_CHARGE_NONE:    return "not charging";
    case BSP_PMIC_CHARGE_TRICKLE: return "trickle";
    case BSP_PMIC_CHARGE_PRE:     return "pre-charge";
    case BSP_PMIC_CHARGE_CC:      return "constant current";
    case BSP_PMIC_CHARGE_CV:      return "constant voltage";
    case BSP_PMIC_CHARGE_DONE:    return "full";
    default:                      return "unknown";
    }
}

extern "C" esp_err_t bsp_pmic_set_battery_protection(int warn_percent,
                                                     int shutdown_percent)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "pmic not initialized");

    /* Clamp rather than reject: these are safety limits, and refusing to arm any
       protection because the caller asked for 3% would be the worse outcome.
       The chip's own ranges are 5..20 and 0..15. */
    if (warn_percent < 5)  { warn_percent = 5;  }
    if (warn_percent > 20) { warn_percent = 20; }
    if (shutdown_percent < 0)  { shutdown_percent = 0;  }
    if (shutdown_percent > 15) { shutdown_percent = 15; }

    /* Neither setter reports success -- they are void in the library, and the
       registers are write-then-read-back if verification is ever needed. */
    s_pmu.setLowBatWarnThreshold((uint8_t)warn_percent);
    s_pmu.setLowBatShutdownThreshold((uint8_t)shutdown_percent);

    ESP_LOGI(TAG, "battery protection: warn at %d%%, shutdown at %d%%",
             s_pmu.getLowBatWarnThreshold(), s_pmu.getLowBatShutdownThreshold());
    return ESP_OK;
}

extern "C" esp_err_t bsp_pmic_set_key_timing(bsp_pmic_press_on_t on,
                                             bsp_pmic_press_off_t off)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "pmic not initialized");
    ESP_RETURN_ON_FALSE(on <= BSP_PMIC_PRESS_ON_2S && off <= BSP_PMIC_PRESS_OFF_10S,
                        ESP_ERR_INVALID_ARG, TAG, "key timing out of range");

    /* Both thresholds live in one register (IRQ_OFF_ON_LEVEL_CTRL), and each
       setter does its own read-modify-write, so the order does not matter. */
    ESP_RETURN_ON_FALSE(s_pmu.setPowerKeyPressOnTime((uint8_t)on),
                        ESP_FAIL, TAG, "set press-on time failed");
    ESP_RETURN_ON_FALSE(s_pmu.setPowerKeyPressOffTime((uint8_t)off),
                        ESP_FAIL, TAG, "set press-off time failed");

    static const char *on_str[]  = { "128ms", "512ms", "1s", "2s" };
    static const char *off_str[] = { "4s", "6s", "8s", "10s" };
    ESP_LOGI(TAG, "power key: hold %s to turn on, %s to force off",
             on_str[on], off_str[off]);
    return ESP_OK;
}

extern "C" esp_err_t bsp_pmic_get_key_timing(bsp_pmic_press_on_t *on,
                                             bsp_pmic_press_off_t *off)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "pmic not initialized");
    if (on) {
        *on = (bsp_pmic_press_on_t)s_pmu.getPowerKeyPressOnTime();
    }
    if (off) {
        *off = (bsp_pmic_press_off_t)s_pmu.getPowerKeyPressOffTime();
    }
    return ESP_OK;
}

extern "C" esp_err_t bsp_pmic_set_charge_current(int milliamps)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "pmic not initialized");
    ESP_RETURN_ON_FALSE(milliamps >= 0 && milliamps <= 1000,
                        ESP_ERR_INVALID_ARG, TAG, "charge current out of 0..1000 mA");

    if (milliamps < s_charge_curr[0].ma) {
        /* Below the smallest step. Treat as "stop charging" rather than silently
           rounding up to 100 mA, which is the opposite of what was asked. */
        ESP_RETURN_ON_FALSE(s_pmu.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_0MA),
                            ESP_FAIL, TAG, "disable charging failed");
        ESP_LOGW(TAG, "charging disabled (asked for %d mA)", milliamps);
        return ESP_OK;
    }

    /* Round DOWN: the request is a cell limit, and exceeding it is the failure
       mode that damages hardware. */
    size_t pick = 0;
    for (size_t i = 0; i < CHARGE_CURR_N; i++) {
        if (s_charge_curr[i].ma <= milliamps) {
            pick = i;
        } else {
            break;
        }
    }
    ESP_RETURN_ON_FALSE(s_pmu.setChargerConstantCurr(s_charge_curr[pick].opt),
                        ESP_FAIL, TAG, "set charge current failed");
    ESP_LOGI(TAG, "charge current %d mA (asked for %d)",
             s_charge_curr[pick].ma, milliamps);
    return ESP_OK;
}

extern "C" int bsp_pmic_get_charge_current(void)
{
    if (!s_ready) {
        return -1;
    }
    const uint8_t opt = s_pmu.getChargerConstantCurr();
    for (size_t i = 0; i < CHARGE_CURR_N; i++) {
        if (s_charge_curr[i].opt == opt) {
            return s_charge_curr[i].ma;
        }
    }
    return 0;   /* a code below the 100 mA step: charging is off */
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

extern "C" const char *bsp_pmic_charge_state_str(bsp_pmic_charge_state_t state)
{
    (void)state;
    return "no PMIC";
}

extern "C" esp_err_t bsp_pmic_set_battery_protection(int warn_percent, int shutdown_percent)
{
    (void)warn_percent; (void)shutdown_percent;
    return ESP_ERR_NOT_SUPPORTED;
}

extern "C" esp_err_t bsp_pmic_set_key_timing(bsp_pmic_press_on_t on, bsp_pmic_press_off_t off)
{
    (void)on; (void)off;
    return ESP_ERR_NOT_SUPPORTED;
}

extern "C" esp_err_t bsp_pmic_get_key_timing(bsp_pmic_press_on_t *on, bsp_pmic_press_off_t *off)
{
    (void)on; (void)off;
    return ESP_ERR_NOT_SUPPORTED;
}

extern "C" esp_err_t bsp_pmic_set_charge_current(int milliamps)
{
    (void)milliamps;
    return ESP_ERR_NOT_SUPPORTED;
}

extern "C" int bsp_pmic_get_charge_current(void) { return -1; }

#endif /* BOARD_HAS_PMIC_AXP2101 */
