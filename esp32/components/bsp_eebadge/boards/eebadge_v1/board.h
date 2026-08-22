/*
 * 板型配置：eebadge_v1（电子挂坠项目 V1.0，SCH_Schematic1_2026-08-08）。
 *
 * 这块板子的引脚、尺寸、装了哪些控制器，唯一的事实来源就在这里。只有
 * bsp_eebadge.c 会（经板型选择器）include 它，所以 BSP API 之上的任何地方都
 * 看不到引脚号。
 *
 * 硬件：ESP32-S3R8（8 MB 八线 PSRAM）+ W25Q128（16 MB flash）、
 * CO5300 466x466 AMOLED 走 QSPI、CST820 触摸、AXP2101 PMIC、
 * PCF8563 RTC、QMI8658A IMU、BL24C02 EEPROM、ES8311 codec + NS4150B 功放。
 *
 * 原理图上有 microSD 的网络，但标注了「IO不够」且没有分配 GPIO，所以这里不定义
 * SD 的引脚。
 */
#pragma once

#include "driver/gpio.h"
#include "driver/i2s_types.h"
#include "hal/spi_types.h"

/* ---- 装了哪些控制器（决定 BSP 里的条件编译） ---- */
#define BOARD_HAS_DISPLAY_CO5300   1
#define BOARD_HAS_TOUCH_CST820     1
#define BOARD_HAS_IMU_QMI8658A     1
#define BOARD_HAS_RTC_PCF8563      1
#define BOARD_HAS_CODEC_ES8311     1
#define BOARD_HAS_PMIC_AXP2101     1
#define BOARD_HAS_BUTTON           1
/*
 * 故意写 0：原理图把电源键接到了 GPIO3，但这条通路在实际硬件上不工作。测量数据见
 * 本文件靠下的 SW2 那一段。BSP 侧的支持已经写好也测过了，硬件修好之后把这里改成
 * 1 就行。
 */
#define BOARD_HAS_BUTTON_POWER     0

/* ---- 显示尺寸 ---- */
#define BOARD_LCD_H_RES            (466)
#define BOARD_LCD_V_RES            (466)
#define BOARD_LCD_BITS_PER_PIXEL   (16)   /* RGB565 */

/* ---- I2C（共用总线：触摸、PMIC、RTC、IMU、EEPROM、音频 codec） ---- */
#define BOARD_I2C_NUM              (0)
#define BOARD_I2C_SDA              (GPIO_NUM_18)
#define BOARD_I2C_SCL              (GPIO_NUM_17)
#define BOARD_I2C_CLK_SPEED_HZ     (400000)

/* 挂在上面那条总线上的每个器件的 7 位地址。硬件自检靠它区分「器件不在」和
 * 「总线挂了」。 */
#define BOARD_I2C_ADDR_TOUCH       (0x15)  /* CST820                          */
#define BOARD_I2C_ADDR_PMIC        (0x34)  /* AXP2101                         */
#define BOARD_I2C_ADDR_CODEC       (0x18)  /* ES8311（ES8311_ADD 拉低 = 0）   */
#define BOARD_I2C_ADDR_EEPROM      (0x50)  /* BL24C02F                        */
#define BOARD_I2C_ADDR_RTC         (0x51)  /* PCF8563TS                       */
#define BOARD_I2C_ADDR_IMU         (0x6B)  /* QMI8658A，SA0 拉高（扫到 0x6B） */

/*
 * 给自检用的预期器件表，格式是 { 名字, 地址, 是否必需 }。
 * 这里每个地址在实际硬件上都应答过裸探测，所以全部标为必需 —— 包括触摸控制器：
 * 不管数据手册允许什么，这颗 CST820 空闲时确实保持它的 I2C 模块活着。
 */
#define BOARD_I2C_DEVICES                                  \
    { "PMIC AXP2101",   BOARD_I2C_ADDR_PMIC,   true  },    \
    { "Codec ES8311",   BOARD_I2C_ADDR_CODEC,  true  },    \
    { "EEPROM BL24C02", BOARD_I2C_ADDR_EEPROM, true  },    \
    { "RTC PCF8563",    BOARD_I2C_ADDR_RTC,    true  },    \
    { "IMU QMI8658A",   BOARD_I2C_ADDR_IMU,    true  },    \
    { "Touch CST820",   BOARD_I2C_ADDR_TOUCH,  true  },

/* ---- LCD：CO5300 走 QSPI（SPI2_HOST） ---- */
#define BOARD_LCD_SPI_NUM          (SPI2_HOST)
#define BOARD_LCD_CS               (GPIO_NUM_15)
#define BOARD_LCD_PCLK             (GPIO_NUM_12)
#define BOARD_LCD_DATA0            (GPIO_NUM_14)
#define BOARD_LCD_DATA1            (GPIO_NUM_13)
#define BOARD_LCD_DATA2            (GPIO_NUM_10)
#define BOARD_LCD_DATA3            (GPIO_NUM_11)
#define BOARD_LCD_RST              (GPIO_NUM_16)
#define BOARD_LCD_TE               (GPIO_NUM_9)   /* 撕裂同步信号；见 BSP_LCD_TEAR_TE_SYNC */
#define BOARD_LCD_TRANS_QUEUE_DEPTH (8)

/* ---- 触摸：CST820（挂在上面那条 I2C 上） ---- */
#define BOARD_LCD_TOUCH_RST        (GPIO_NUM_38)
#define BOARD_LCD_TOUCH_INT        (GPIO_NUM_21)
/* 触摸板相对于显示的朝向。CST820 是按它自己的坐标系上报的；esp_lcd_touch 依次应用
   mirror_x、mirror_y、swap_xy 把它映射到面板坐标系。
   三个都关掉：直接采用 CST820 的原始坐标系。这个需要点已知位置来确认 —— 如果点击
   落点上下颠倒，就把 mirror_y 打开。 */
#define BOARD_LCD_TOUCH_SWAP_XY    (0)
#define BOARD_LCD_TOUCH_MIRROR_X   (0)
#define BOARD_LCD_TOUCH_MIRROR_Y   (0)

/* ---- 杂项 ---- */
#define BOARD_LED_GPIO             (GPIO_NUM_2)

/*
 * 用户键 SW1（原理图 p.1 标为「Key1」，画在 p.6）。接到 GPIO0，有 10K 上拉（R39）
 * 到 3V3 和一个 RC 消抖电容（C60），所以按住时读到低。GPIO0 是 strapping 引脚，但
 * 只在复位时被采样 —— 之后当成普通输入用没有问题。
 */
#define BOARD_BUTTON_GPIO          (GPIO_NUM_0)
#define BOARD_BUTTON_ACTIVE_LEVEL  (0)
/* 内部上拉也一起开，这样万一某块板子的 R39 漏贴了，这个键读到的仍然是「松开」而不是
 * 悬空。 */
#define BOARD_BUTTON_INTERNAL_PULL (1)

/*
 * 电源键 SW2（原理图 p.6）。BOARD_HAS_BUTTON_POWER 是 0 —— 固件在实际硬件上读不到
 * 这个键。连引脚和测量数据一起留在这里，因为问题在板子上，不在代码里。
 *
 * SW2 的主要职责是好的，而且完全不需要固件参与：按下它会经 R38（510R）把
 * PMIC_PWRON 拉低，长按会让 AXP2101 在硬件层面断电。所以下面这些都不影响关机。
 *
 * 板子还额外想让 SoC 也能看到这个键：同一个节点经 R40（1K）接到 Q1（2N7002，N 沟道
 * MOSFET）的栅极，Q1 的漏极接 GPIO3，并由 R37（10K）上拉到 3V3：
 *
 *     3V3 -- R37(10K) --+-- GPIO3
 *                       |
 *                       +-- Q1 漏极        Q1 源极 -- GND
 *     PMIC_PWRON -- R40(1K) -- Q1 栅极
 *
 * 设计意图是：松开 -> PWRON 空闲为高 -> Q1 导通 -> GPIO3 为低；
 * 按下 -> PWRON 被拉到地 -> Q1 关断 -> R37 把 GPIO3 拉高。这要求 PWRON 空闲时能稳在
 * 干净的 3V3。
 *
 * 2026-08-20 实测：PMIC_PWRON 空闲电压是 0.98 V，不是 3V3。2N7002 的栅极阈值是
 * 1.0-2.5 V，于是栅极正好卡在阈值之下，Q1 根本从不导通 —— GPIO3 被 R37 永久拉高。
 * 固件也验证了这一点：不管键按没按，GPIO3 读到的都是 1，10 ms 采样下看不到任何边沿，
 * 而同样条件下 GPIO0 上的 SW1 边沿干干净净。
 *
 * AXP2101 的 PWRON 是低有效输入，内部只有很弱的上拉，这就是它撑不住 3V3 去驱动 R40
 * 加栅极漏电流的原因。这个问题在 PMIC 侧无法解决：XPowersLib 暴露的是电源键的
 * *行为* 寄存器（关机时长、长按动作），没有任何能改变引脚空闲电平或上拉强度的东西，
 * 因为那是引脚本身的属性。
 *
 * 要救活这条通路只能改板子 —— 换更小的 R40，或者在 PWRON 上加一个外部上拉到 3V3。
 * 注意这个节点同时是 PMIC 的关机输入，所以在它上面做任何改动都会影响关机行为。
 */
#define BOARD_BUTTON_POWER_GPIO         (GPIO_NUM_3)
#define BOARD_BUTTON_POWER_ACTIVE_LEVEL (1)
/* 不开内部下拉：键松开时 Q1 本来就会把这个引脚拉到地，而按下时内部下拉又会和 R37
 * 对着干。BOARD_HAS_BUTTON_POWER 是 0，所以这条目前无关紧要。 */
#define BOARD_BUTTON_POWER_INTERNAL_PULL (0)

/*
 * AXP2101 的 IRQ。这条网络是真的（原理图 p.3：PMIC_IRQ -> GPIO45），但 BSP 没有在它
 * 上面装 handler：钉住的那个 XPowersLib 版本从 getIrqStatus() 返回的 INTSTS1 和
 * INTSTS3 是反的，于是建立在它之上的每个 isXxxIrq() 解出来都是垃圾。PMIC 状态改用
 * 轮询。等修复进入正式版本（上游 commit d6997586，截至 2026-08-13 还没发版）之后，
 * 升 cube32esp/xpowerslib，这个引脚就能当中断源用了。
 */
#define BOARD_PMIC_IRQ_GPIO        (GPIO_NUM_45)

/*
 * 这块板子上的 AXP2101 配的是开关（SW）充电，不是线性充电。记在这里，因为这是一条
 * 软件无论如何都读不回来的板级事实：XPowersLib 设充电电流纯粹就是写一个寄存器字段
 * （ICC_CHG_SET 的 bit 4:0），没有线性/开关的分支，所以两种模式下 100..1000 mA 整个
 * 阶梯都是可写的，假设错了不会明显报错，而是在发热上出问题。
 *
 * 它决定了什么：线性充电器要在 PMIC 封装内部耗散 (Vbus - Vbat) x Ichg，因此不管电芯
 * 本身能吃多少，都必须把限流压得很低。开关模式下这份损耗很小，于是上面那些高档位是
 * 真的可用，唯一还需要在意的上限就是电芯自己的规格。具体选了多少在 task_pmic.c，
 * 产品决策都在那里。
 */
#define BOARD_PMIC_CHARGER_IS_SWITCHING  1

/* IMU 的 INT1/INT2 和 RTC 的 INT 在原理图上都没有连线 —— 两个器件都靠轮询，而且
 * RTC 的闹钟不能唤醒系统。 */
#define BOARD_IMU_INT              (GPIO_NUM_NC)
#define BOARD_RTC_INT              (GPIO_NUM_NC)

/* ---- 音频：ES8311 走 I2S（codec 的控制口在上面那条 I2C 上） ----
 * 已对着原理图 p.3 的 ESP32 引脚表核过（2026-08-13）：这六个里有四个之前是错的 ——
 * BCLK/WS/DIN/DOUT 原来写的是 5/7/6/8。 */
#define BOARD_I2S_NUM              (I2S_NUM_0)
#define BOARD_I2S_MCLK             (GPIO_NUM_4)   /* I2S_MCK                  */
#define BOARD_I2S_BCLK             (GPIO_NUM_8)   /* I2S_BCK                  */
#define BOARD_I2S_WS               (GPIO_NUM_6)   /* I2S_WS                   */
#define BOARD_I2S_DIN              (GPIO_NUM_7)   /* I2S_DI，codec -> ESP32   */
#define BOARD_I2S_DOUT             (GPIO_NUM_5)   /* I2S_DO，ESP32 -> codec   */
#define BOARD_AUDIO_PA_CTRL        (GPIO_NUM_1)   /* PA_CTRL，NS4150B 使能    */

/* ES8311 的主时钟倍率。256*fs 是 codec 的默认值，也是它的系数表调好的那个。 */
#define BOARD_I2S_MCLK_MULTIPLE    (256)
