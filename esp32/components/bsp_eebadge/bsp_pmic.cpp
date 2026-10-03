/*
 * BSP 的 PMIC 部分：AXP2101 充电管理 / 电源管理芯片。
 *
 * XPowersLib 是个 C++ 模板库，所以这一个编译单元是 C++，对外只导出纯 C 接口。它之上的
 * 任何地方都不需要知道这件事。
 *
 * GPIO45 上的 PMIC_IRQ 已接入（见下面的中断一节）。XPowersLib 的 isXxxIrq() 系列在 0.3.3
 * 下是可用的 —— 它们直接访问 statusRegister[] 数组，不依赖那个有字节序 bug 的
 * getIrqStatus() 返回值。
 *
 * 刻意不去动任何 DCDC/ALDO 电源轨设置：那些轨给面板、codec 和 SoC 自己供电，而 bootloader
 * 拿到它们时它们就已经是能工作的状态。这里只使能 ADC 测量通道，因为不开它们电压读回来是 0。
 */
#include "sdkconfig.h"

#include <inttypes.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"

#include "bsp_pmic.h"
#include "bsp_private.h"
#include "boards/board_select.h"

#if BOARD_HAS_PMIC_AXP2101
/* 直接 include 它，而不是走 XPowersLib.h —— 后者还会把我们根本没有的
   AXP192/AXP202/SY6970/HUSB238 的头一起拖进来。 */
#include "XPowersAXP2101.hpp"
#endif

static const char *TAG = "bsp_pmic";

#if BOARD_HAS_PMIC_AXP2101

static XPowersAXP2101 s_pmu;
static bool           s_ready = false;

/* 芯片的充电状态码 -> 我们那个与板子无关的枚举。用查表而不是强转：两个枚举今天恰好对得上
   是巧合，不是约定。 */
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
 * 充电电流：芯片的档位是不均匀的（100/125/150/175/200，之后到 1000 每 100 mA 一档），所以
 * 这里用表而不是算式。按升序排，好让查找在第一个超过请求值的档位处停下。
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

    /* begin() 会读 IC_TYPE，只有在真的是 AXP2101 上才成功，所以它同时充当了在位检查。 */
    ESP_RETURN_ON_FALSE(s_pmu.begin(bsp_priv_i2c_bus(), BOARD_I2C_ADDR_PMIC),
                        ESP_ERR_NOT_FOUND, TAG, "axp2101 not responding at 0x%02X",
                        BOARD_I2C_ADDR_PMIC);

    /* 电池检测和电池电压 ADC 通道；不开这些，isBatteryConnect() 和 getBattVoltage() 报
       不出任何有用的东西。 */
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

    /* REG00[5] 是 VBUS good；REG01[3] 是 VINDPM（输入电压调节），不是拔线。
       XPowersLib 0.3.3 的 isVbusIn() 会把 VINDPM 当作 USB 不在，充电负载
       触发调节时就反复制造插拔事件。连续读取两个状态寄存器，统一解释一次快照，
       并保留底层错误，避免 bool getter 把 I2C 失败伪装成拔线。 */
    uint8_t status[2];
    ESP_RETURN_ON_FALSE(s_pmu.readRegister(XPOWERS_AXP2101_STATUS1, status,
                                          sizeof(status)) == 0,
                        ESP_FAIL, TAG, "PMIC status register read failed");
    const bool vbus_good = (status[0] & 0x20) != 0;
    const bool vindpm = (status[1] & 0x08) != 0;

    /* 只在供电有效位或调节位变化时输出，供板上对照电源变化与 UI 插拔事件。 */
    static int last_power_bits = -1;
    const int power_bits = (vbus_good ? 1 : 0) | (vindpm ? 2 : 0);
    if (power_bits != last_power_bits) {
        last_power_bits = power_bits;
        ESP_LOGI(TAG, "power raw00=0x%02X raw01=0x%02X | vbus_good=%d vindpm=%d",
                 status[0], status[1], vbus_good, vindpm);
    }

    out->battery_connected = (status[0] & 0x08) != 0;
    /* 这两个本身就会返回「没电池」的哨兵值：百分比给 -1，电压给 0 mV。 */
    out->battery_percent   = s_pmu.getBatteryPercent();
    out->battery_mv        = s_pmu.getBattVoltage();
    out->vbus_present      = vbus_good;
    out->charging          = ((status[1] >> 5) & 0x03) == 0x01;
    out->charge_state      = translate_charge_state((xpowers_chg_status_t)(status[1] & 0x07));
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

    /* 夹住而不是拒绝：这是安全门限，因为调用方要了 3% 就干脆一个保护都不装，那是更糟的
       结果。芯片自己的范围是 5..20 和 0..15。 */
    if (warn_percent < 5)  { warn_percent = 5;  }
    if (warn_percent > 20) { warn_percent = 20; }
    if (shutdown_percent < 0)  { shutdown_percent = 0;  }
    if (shutdown_percent > 15) { shutdown_percent = 15; }

    /* 这两个 setter 都不报告成功 —— 它们在库里是 void，而如果哪天真需要校验，寄存器是可以
       写完再读回来的。 */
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

    /* 两个门限住在同一个寄存器里（IRQ_OFF_ON_LEVEL_CTRL），而每个 setter 都各自做一次
       读-改-写，所以先后顺序无所谓。 */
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
        /* 比最小档还小。按「停止充电」处理，而不是悄悄向上取整到 100 mA —— 那和要求的正好
           相反。 */
        ESP_RETURN_ON_FALSE(s_pmu.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_0MA),
                            ESP_FAIL, TAG, "disable charging failed");
        ESP_LOGW(TAG, "charging disabled (asked for %d mA)", milliamps);
        return ESP_OK;
    }

    /* 向下取整：请求值代表的是电芯的上限，而超过它才是会损坏硬件的那种失败。 */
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
    return 0;   /* 低于 100 mA 那一档的码：充电是关着的 */
}

/* ---------------------------------------------------------------------------
 * 中断。
 *
 * 分工：ISR 只调一下调用方给的回调（那边负责叫醒任务），真正的读状态和清标志留给任务，
 * 因为两件事都要走 I2C，而 I2C 在中断上下文里做不了。
 *
 * 清标志不是可选的收尾动作，而是让下一次中断能来的前提：AXP2101 的 IRQ 是开漏低有效、
 * 标志锁存的，不清就一直保持低电平，于是下降沿再也不会出现。
 * ------------------------------------------------------------------------- */

#if BOARD_HAS_PMIC_IRQ

static bsp_pmic_irq_cb_t s_irq_cb  = NULL;
static void             *s_irq_arg = NULL;

/* 我们这套与芯片无关的位 -> XPowersLib 的枚举。分开写而不是直接用库的枚举，是为了让
   bsp_pmic.h 不必 include 任何第三方头文件。 */
static uint32_t translate_irq_mask(uint32_t mask)
{
    uint32_t out = 0;
    if (mask & BSP_PMIC_IRQ_VBUS_INSERT)  out |= XPOWERS_AXP2101_VBUS_INSERT_IRQ;
    if (mask & BSP_PMIC_IRQ_VBUS_REMOVE)  out |= XPOWERS_AXP2101_VBUS_REMOVE_IRQ;
    if (mask & BSP_PMIC_IRQ_CHARGE_DONE)  out |= XPOWERS_AXP2101_BAT_CHG_DONE_IRQ;
    if (mask & BSP_PMIC_IRQ_CHARGE_START) out |= XPOWERS_AXP2101_BAT_CHG_START_IRQ;
    /* 电量告警用 WARNING_LEVEL1，它对应 bsp_pmic_set_battery_protection() 里那个
       warn_percent 门限。LEVEL2 不导出：两级告警对 UI 是同一件事。 */
    if (mask & BSP_PMIC_IRQ_BATT_WARN)    out |= XPOWERS_AXP2101_WARNING_LEVEL1_IRQ;
    return out;
}

static void IRAM_ATTR pmic_irq_isr(void *arg)
{
    (void)arg;
    if (s_irq_cb) {
        s_irq_cb(s_irq_arg);
    }
}

extern "C" esp_err_t bsp_pmic_irq_enable(uint32_t mask, bsp_pmic_irq_cb_t cb, void *arg)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "pmic not initialized");
    ESP_RETURN_ON_FALSE(cb, ESP_ERR_INVALID_ARG, TAG, "null callback");
    ESP_RETURN_ON_FALSE(mask, ESP_ERR_INVALID_ARG, TAG, "empty irq mask");

    s_irq_cb  = cb;
    s_irq_arg = arg;

    /* 内部上拉 + 下降沿：这个脚是开漏低有效的，空闲时没人驱动它。 */
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << BOARD_PMIC_IRQ_GPIO;
    io.mode         = GPIO_MODE_INPUT;
    io.pull_up_en   = GPIO_PULLUP_ENABLE;
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io.intr_type    = GPIO_INTR_NEGEDGE;
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "irq gpio config failed");

    /* 别的地方可能已经装过 ISR 服务了，那不是错误。 */
    esp_err_t err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_RETURN_ON_ERROR(err, TAG, "isr service install failed");
    }
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(BOARD_PMIC_IRQ_GPIO, pmic_irq_isr, NULL),
                        TAG, "irq handler add failed");

    /* 先关掉全部中断源再清一次标志，然后才使能想要的那几个。开机前发生过的事（比如
       带着充电器上电）会留下锁存的标志，那样 IRQ 脚一开始就是低的，而下降沿永远不会
       到来 —— 中断从第一秒起就是死的。 */
    s_pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
    s_pmu.clearIrqStatus();
    s_pmu.enableIRQ(translate_irq_mask(mask));

    ESP_LOGI(TAG, "IRQ enabled on GPIO%d (mask 0x%02" PRIX32 ")",
             (int)BOARD_PMIC_IRQ_GPIO, mask);
    return ESP_OK;
}

extern "C" esp_err_t bsp_pmic_irq_read_and_clear(uint32_t *out_flags)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "pmic not initialized");

    /* getIrqStatus() 刷新 statusRegister[]。锁定版本的聚合返回值字节顺序
       与 IRQ 掩码不一致，因此使用 isXxxIrq() 读取缓存中的各状态位。 */
    (void)s_pmu.getIrqStatus();

    uint32_t flags = 0;
    if (s_pmu.isVbusInsertIrq())        flags |= BSP_PMIC_IRQ_VBUS_INSERT;
    if (s_pmu.isVbusRemoveIrq())        flags |= BSP_PMIC_IRQ_VBUS_REMOVE;
    if (s_pmu.isBatChargeDoneIrq())     flags |= BSP_PMIC_IRQ_CHARGE_DONE;
    if (s_pmu.isBatChargeStartIrq())    flags |= BSP_PMIC_IRQ_CHARGE_START;
    if (s_pmu.isDropWarningLevel1Irq()) flags |= BSP_PMIC_IRQ_BATT_WARN;

    /* 不管有没有认出标志都要清：没导出的那些中断源（温度保护、过流……）同样会把 IRQ 脚
       拉低，留着它们就等于把中断永久堵死。 */
    s_pmu.clearIrqStatus();

    if (out_flags) {
        *out_flags = flags;
    }
    return ESP_OK;
}

#else  /* IRQ 脚在这个板型上没接线 */

extern "C" esp_err_t bsp_pmic_irq_enable(uint32_t mask, bsp_pmic_irq_cb_t cb, void *arg)
{
    (void)mask; (void)cb; (void)arg;
    ESP_LOGD(TAG, "PMIC IRQ pin not wired on this board profile");
    return ESP_ERR_NOT_SUPPORTED;
}

extern "C" esp_err_t bsp_pmic_irq_read_and_clear(uint32_t *out_flags)
{
    (void)out_flags;
    return ESP_ERR_NOT_SUPPORTED;
}

#endif /* BOARD_HAS_PMIC_IRQ */

extern "C" esp_err_t bsp_pmic_shutdown(void)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "pmic not initialized");

    ESP_LOGW(TAG, "powering off");
    /* 除 VRTC 之外全都断掉，所以 RTC 继续走时。实际上控制权不会从这里回来 —— SoC 在调用
       中途就失去供电了 —— 但返回 ESP_OK 能让签名在万一真回来时仍然是诚实的。 */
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
