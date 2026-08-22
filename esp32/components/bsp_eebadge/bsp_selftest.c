/*
 * EEBadge 的硬件自检。
 *
 * 逐块探测，产出一份扁平的通过/失败报告。放在 BSP 内部，因为它需要私有的 I2C 总线句柄和
 * 板型配置；调用方只会看到设备名和结论。
 *
 * 刻意不检查的东西：
 *  - 不要求触摸控制器应答一次裸 I2C 探测。CST820 会给它的 I2C 模块关时钟，只在有触摸事件
 *    之后才响应，所以那里的沉默报成 UNKNOWN，不是 FAIL。
 *  - 这块板子上面板在 QSPI 上没有回读通路，所以「display」最多只能验证到「驱动初始化过了」。
 *    像素到底有没有亮是人眼的判断，那正是诊断界面存在的意义。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "esp_flash.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "nvs_flash.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bsp_eebadge.h"
#include "bsp_private.h"
#include "boards/board_select.h"

static const char *TAG = "bsp_selftest";

/* 单次探测的 I2C 超时。给得宽松：有些器件复位之后要过一会儿才应答。 */
#define SELFTEST_I2C_TIMEOUT_MS   (50)

/* CST816 系列（因此也包括 CST820）上触摸数据的第一个寄存器。 */
#define TOUCH_DATA_START_REG      (0x02)

typedef struct {
    const char *name;
    uint16_t    addr;
    bool        required;
} selftest_i2c_dev_t;

static const selftest_i2c_dev_t s_i2c_devices[] = { BOARD_I2C_DEVICES };

const char *bsp_selftest_status_str(bsp_selftest_status_t status)
{
    switch (status) {
    case BSP_SELFTEST_PASS:    return "PASS";
    case BSP_SELFTEST_FAIL:    return "FAIL";
    case BSP_SELFTEST_SKIP:    return "SKIP";
    case BSP_SELFTEST_UNKNOWN: return "UNKNOWN";
    default:                   return "?";
    }
}

/* 还有位置就追加一条结果。返回新的条数。 */
static size_t push(bsp_selftest_result_t *out, size_t max, size_t n,
                   const char *name, bsp_selftest_status_t status, const char *detail)
{
    if (n >= max) {
        return n;
    }
    out[n].name   = name;
    out[n].status = status;
    out[n].detail = detail ? detail : "";
    return n + 1;
}

/* ---- 各项检查 ---- */

static size_t check_display(bsp_selftest_result_t *out, size_t max, size_t n)
{
#if CONFIG_EEBADGE_HAS_DISPLAY
    /* QSPI 上没有回读通路：这里能断言的只有「初始化过了」。 */
    bool up = bsp_priv_display_ready();
    n = push(out, max, n, "Display CO5300", up ? BSP_SELFTEST_PASS : BSP_SELFTEST_FAIL,
             up ? "panel init OK, check image by eye" : "panel init failed");
#else
    n = push(out, max, n, "Display", BSP_SELFTEST_SKIP, "not fitted");
#endif
    return n;
}

/*
 * 从 @p addr 的器件、寄存器 @p reg 开始读 @p len 个字节。
 *
 * 每次调用都自己开、自己关一个设备句柄：下面这些探测在开机时只跑一次，所以这点开销无关
 * 紧要，而这样能让它们不依赖于将来哪个驱动拥有这些芯片。
 */
static esp_err_t i2c_read_reg(uint16_t addr, uint8_t reg, uint8_t *buf, size_t len)
{
    i2c_master_bus_handle_t bus = bsp_priv_i2c_bus();
    if (bus == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = addr,
        .scl_speed_hz    = BOARD_I2C_CLK_SPEED_HZ,
    };
    i2c_master_dev_handle_t dev = NULL;
    esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &dev);
    if (err != ESP_OK) {
        return err;
    }
    err = i2c_master_transmit_receive(dev, &reg, 1, buf, len, SELFTEST_I2C_TIMEOUT_MS);
    i2c_master_bus_rm_device(dev);
    return err;
}

static size_t check_i2c(bsp_selftest_result_t *out, size_t max, size_t n)
{
    i2c_master_bus_handle_t bus = bsp_priv_i2c_bus();
    if (bus == NULL) {
        return push(out, max, n, "I2C bus", BSP_SELFTEST_FAIL, "bus not initialized");
    }

    /* 总线级结论：至少要有一个必需器件应答，否则问题更可能在总线上（上拉、引脚接错），
       而不是每颗芯片都坏了。 */
    int required_total = 0, required_ok = 0;

    for (size_t i = 0; i < sizeof(s_i2c_devices) / sizeof(s_i2c_devices[0]); i++) {
        const selftest_i2c_dev_t *dev = &s_i2c_devices[i];
        esp_err_t err = i2c_master_probe(bus, dev->addr, SELFTEST_I2C_TIMEOUT_MS);
        bool ack = (err == ESP_OK);

        if (dev->required) {
            required_total++;
            if (ack) {
                required_ok++;
            }
        }

        bsp_selftest_status_t st;
        const char *detail;
        if (ack) {
            st = BSP_SELFTEST_PASS;
            detail = "ACK on I2C";
        } else if (dev->required) {
            st = BSP_SELFTEST_FAIL;
            detail = "no ACK";
        } else {
            st = BSP_SELFTEST_UNKNOWN;
            detail = "silent until touched (normal)";
        }
        n = push(out, max, n, dev->name, st, detail);
    }

    /* 日志里总线结论本该排在各器件之前，但报告要保持扁平：这里直接追加，需要的话由调用方
       自己按名字排序。 */
    bool bus_ok = (required_ok > 0);
    n = push(out, max, n, "I2C bus", bus_ok ? BSP_SELFTEST_PASS : BSP_SELFTEST_FAIL,
             bus_ok ? "responding" : "no device answered");
    (void)required_total;
    return n;
}

/*
 * ---- 功能性检查 ----
 *
 * 一次 I2C 探测只能证明芯片对它的地址应答。下面这些去读芯片自己的寄存器，而这才是把
 * 「有电、寻址得到」和「能工作」区分开的东西：一颗晶振从来没起振过的 RTC，应答起来一样
 * 完美。
 *
 * 按地址宏分别用 #if 圈住，因为不是每个板型都定义它们。
 */

#if BOARD_HAS_PMIC_AXP2101
/*
 * AXP2101（在这块板子的 U4 上丝印是 TG28）。走 bsp_pmic 而不是裸读状态寄存器：
 * bsp_pmic_init() 本来就会校验芯片 ID，而更关键的是它会打开 ADC 通道。不开那些通道电压
 * 读回来就是 0，于是一份裸的状态 dump 分不出「PMIC 是健康的」和「它的模拟前端从来没起来」
 * —— 而后者才是有意思的那种故障。顺手报出电池和充电状态，也给操作者一个能靠插 USB 线对照
 * 现实的东西。
 */
static size_t check_pmic(bsp_selftest_result_t *out, size_t max, size_t n)
{
    static char detail[64];

    esp_err_t err = bsp_pmic_init();
    if (err != ESP_OK) {
        return push(out, max, n, "PMIC AXP2101/TG28", BSP_SELFTEST_FAIL,
                    err == ESP_ERR_NOT_FOUND ? "wrong or missing chip ID" : esp_err_to_name(err));
    }
    n = push(out, max, n, "PMIC AXP2101/TG28", BSP_SELFTEST_PASS, "chip ID OK, ADC enabled");

    bsp_pmic_status_t st;
    if (bsp_pmic_get_status(&st) != ESP_OK) {
        return push(out, max, n, "PMIC status", BSP_SELFTEST_FAIL, "status read failed");
    }

    if (!st.battery_connected) {
        /* 不装电芯、纯 USB 供电跑，是完全正常的台面调试配置，所以这不能算失败。 */
        snprintf(detail, sizeof(detail), "no battery, VBUS %s",
                 st.vbus_present ? "present" : "absent");
        return push(out, max, n, "PMIC status", BSP_SELFTEST_UNKNOWN, detail);
    }

    snprintf(detail, sizeof(detail), "%d%% %dmV%s%s", st.battery_percent, st.battery_mv,
             st.vbus_present ? ", VBUS" : "", st.charging ? ", charging" : "");
    /* 接着电池却量出 0 mV，意味着 ADC 没在转换；一颗真的锂电池总会落在 3.0 到 4.3 V 之间。 */
    bool plausible = (st.battery_mv > 2500 && st.battery_mv < 4500);
    return push(out, max, n, "PMIC status",
                plausible ? BSP_SELFTEST_PASS : BSP_SELFTEST_FAIL, detail);
}
#endif /* BOARD_HAS_PMIC_AXP2101 */

#if BOARD_HAS_IMU_QMI8658A
/*
 * QMI8658A。走 bsp_imu，它自己会查 WHO_AM_I。这里以前是直接去捅 CTRL1/CTRL2/CTRL7 来弄出
 * 一个采样；既然现在这颗器件归一个驱动管，就不该再那么干 —— 那样自检会悄悄把 IMU 留在一个
 * 驱动从没要求过的量程和速率上。
 */
static size_t check_imu(bsp_selftest_result_t *out, size_t max, size_t n)
{
    static char detail[56];

    /* 用 NORMAL，不是应用想要的那个：IMU 已经起来时这只会重新应用一次速率，而自检没有资格
       决定应用跑在什么速率上。在意速率的任务之后自己设。 */
    esp_err_t err = bsp_imu_init(BSP_IMU_RATE_NORMAL);
    if (err != ESP_OK) {
        return push(out, max, n, "IMU QMI8658A", BSP_SELFTEST_FAIL,
                    err == ESP_ERR_NOT_FOUND ? "wrong WHO_AM_I" : esp_err_to_name(err));
    }
    n = push(out, max, n, "IMU QMI8658A", BSP_SELFTEST_PASS, "WHO_AM_I OK, configured");

    vTaskDelay(pdMS_TO_TICKS(50));      /* 让 62 Hz 下的一个采样落地 */

    bsp_imu_data_t d;
    if (bsp_imu_read(&d) != ESP_OK) {
        return push(out, max, n, "IMU data", BSP_SELFTEST_FAIL, "sample read failed");
    }

    /* 用 milli-g 报，这样就永远不需要浮点格式化 —— 本工程链接的 nano printf 不提供那个。 */
    int mgx = (int)(d.accel_x * 1000.0f);
    int mgy = (int)(d.accel_y * 1000.0f);
    int mgz = (int)(d.accel_z * 1000.0f);
    snprintf(detail, sizeof(detail), "%d/%d/%d mg", mgx, mgy, mgz);

    /* 静止时不管器件怎么摆，作用在它上面的都恰好是一个 g，所以向量模长必须落在 1000 mg
       附近。全 0 意味着传感器没在转换；窗口开得宽，因为板子可能正在动。 */
    int32_t mag_sq = (int32_t)mgx * mgx + (int32_t)mgy * mgy + (int32_t)mgz * mgz;
    if (mag_sq < 300L * 300L || mag_sq > 3000L * 3000L) {
        return push(out, max, n, "IMU data", BSP_SELFTEST_FAIL, detail);
    }
    return push(out, max, n, "IMU data", BSP_SELFTEST_PASS, detail);
}
#endif /* BOARD_HAS_IMU_QMI8658A */

#ifdef BOARD_I2C_ADDR_RTC
/* PCF8563：control/status 2 里有电压过低标志；秒寄存器 0x02 的 bit 7 是 VL，
   bit 6..0 是 BCD 秒。 */
#define PCF8563_REG_SECONDS    (0x02)
#define PCF8563_VL_MASK        (0x80)

static size_t check_rtc(bsp_selftest_result_t *out, size_t max, size_t n)
{
    static char detail[56];

    uint8_t sec_raw = 0;
    if (i2c_read_reg(BOARD_I2C_ADDR_RTC, PCF8563_REG_SECONDS, &sec_raw, 1) != ESP_OK) {
        return push(out, max, n, "RTC read", BSP_SELFTEST_FAIL, "seconds read failed");
    }

    /* VL 置位意味着振荡器在某个时刻停过，所以里面保存的时间不可信。芯片仍然在计数，所以这
       算警告，不算失败。 */
    bool vl = (sec_raw & PCF8563_VL_MASK) != 0;
    uint8_t bcd = sec_raw & 0x7F;
    unsigned sec1 = ((bcd >> 4) * 10) + (bcd & 0x0F);

    /* 走时测试：晶振是最可能坏掉的那个部件，而坏掉的晶振照样会应答。等过一个整秒边界再读
       一次。 */
    vTaskDelay(pdMS_TO_TICKS(1100));
    if (i2c_read_reg(BOARD_I2C_ADDR_RTC, PCF8563_REG_SECONDS, &sec_raw, 1) != ESP_OK) {
        return push(out, max, n, "RTC read", BSP_SELFTEST_FAIL, "second read failed");
    }
    bcd = sec_raw & 0x7F;
    unsigned sec2 = ((bcd >> 4) * 10) + (bcd & 0x0F);

    if (sec1 == sec2) {
        snprintf(detail, sizeof(detail), "not ticking (stuck at %02u s)", sec1);
        return push(out, max, n, "RTC PCF8563 tick", BSP_SELFTEST_FAIL, detail);
    }
    snprintf(detail, sizeof(detail), "ticking %02u->%02u s%s", sec1, sec2,
             vl ? ", VL set: time unset" : "");
    return push(out, max, n, "RTC PCF8563 tick",
                vl ? BSP_SELFTEST_UNKNOWN : BSP_SELFTEST_PASS, detail);
}
#endif /* BOARD_I2C_ADDR_RTC */

#ifdef BOARD_I2C_ADDR_CODEC
/* ES8311 在寄存器 0xFD/0xFE 上把自己标为 0x83 0x11。
   每个寄存器各用一次事务读：这颗 codec 的地址指针不会自增，所以从 0xFD 起做一次 2 字节
   连读，回来的是 0x83 后面跟一个垃圾字节。 */
#define ES8311_REG_CHIPID1     (0xFD)
#define ES8311_REG_CHIPID2     (0xFE)
#define ES8311_CHIPID1_VAL     (0x83)
#define ES8311_CHIPID2_VAL     (0x11)

static size_t check_codec(bsp_selftest_result_t *out, size_t max, size_t n)
{
    static char detail[40];

    uint8_t id1 = 0, id2 = 0;
    if (i2c_read_reg(BOARD_I2C_ADDR_CODEC, ES8311_REG_CHIPID1, &id1, 1) != ESP_OK ||
        i2c_read_reg(BOARD_I2C_ADDR_CODEC, ES8311_REG_CHIPID2, &id2, 1) != ESP_OK) {
        return push(out, max, n, "Codec id", BSP_SELFTEST_FAIL, "chip ID read failed");
    }
    snprintf(detail, sizeof(detail), "ID 0x%02X%02X", id1, id2);
    bool ok = (id1 == ES8311_CHIPID1_VAL && id2 == ES8311_CHIPID2_VAL);
    return push(out, max, n, "Codec id", ok ? BSP_SELFTEST_PASS : BSP_SELFTEST_FAIL, detail);
}
#endif /* BOARD_I2C_ADDR_CODEC */

static size_t check_psram(bsp_selftest_result_t *out, size_t max, size_t n)
{
#if CONFIG_SPIRAM
    size_t total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    static char detail[32];
    if (total == 0) {
        return push(out, max, n, "PSRAM", BSP_SELFTEST_FAIL, "not detected");
    }
    snprintf(detail, sizeof(detail), "%u KB usable", (unsigned)(total / 1024));
    return push(out, max, n, "PSRAM", BSP_SELFTEST_PASS, detail);
#else
    return push(out, max, n, "PSRAM", BSP_SELFTEST_SKIP, "disabled in config");
#endif
}

static size_t check_flash(bsp_selftest_result_t *out, size_t max, size_t n)
{
    uint32_t size = 0;
    static char detail[32];
    if (esp_flash_get_size(NULL, &size) != ESP_OK) {
        return push(out, max, n, "Flash", BSP_SELFTEST_FAIL, "size query failed");
    }
    snprintf(detail, sizeof(detail), "%u MB", (unsigned)(size / (1024 * 1024)));
    return push(out, max, n, "Flash W25Q128", BSP_SELFTEST_PASS, detail);
}

/* ===========================================================================
 * 临时：WiFi 连通性自检。
 *
 * 这里放的是明文 SSID 和密码，所以它只是板级调试的脚手架 —— 在这份代码接近任何发布版本
 * 之前，把整块（直到下面对应的结束标记）连同 bsp_selftest_run() 里那个
 * check_wifi_connect() 调用一起删掉。BSP 里没有别的东西依赖它。
 *
 * 它为什么存在：上面那个扫描测试只证明射频能收能发。关联上、拿到 DHCP 租约、解析出域名、
 * 收到 ICMP 回包，是四件独立的事，会因为四种不同的原因失败，所以每件事在报告里各占一行。
 * ========================================================================= */
#define BSP_SELFTEST_WIFI_CONNECT   1

#if BSP_SELFTEST_WIFI_CONNECT
#include "freertos/event_groups.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"
#include "ping/ping_sock.h"

/* 按扫描结果里显示的写法填 SSID，别凭印象拼。 */
#define SELFTEST_WIFI_SSID          "your-ssid-here"
#define SELFTEST_WIFI_PASS          "your-password-here"
#define SELFTEST_PING_HOST          "baidu.com"

#define SELFTEST_WIFI_GOT_IP_BIT    BIT0
#define SELFTEST_WIFI_FAILED_BIT    BIT1
#define SELFTEST_PING_DONE_BIT      BIT2

/* 在拥挤的 2.4 GHz 频段上，关联本身就要花点时间；DHCP 还要再加一段。 */
#define SELFTEST_WIFI_CONNECT_MS    (20000)
#define SELFTEST_PING_COUNT         (4)
#define SELFTEST_PING_WAIT_MS       (10000)

static EventGroupHandle_t s_net_events;
static esp_ip4_addr_t     s_got_ip;
static uint8_t            s_disconnect_reason;
static uint32_t           s_ping_replies;
static uint32_t           s_ping_time_ms;

static void selftest_net_event_cb(void *arg, esp_event_base_t base,
                                  int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_got_ip = ((ip_event_got_ip_t *)data)->ip_info.ip;
        xEventGroupSetBits(s_net_events, SELFTEST_WIFI_GOT_IP_BIT);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        /* reason code 正是用来区分「密码错」（AUTH_FAIL / HANDSHAKE_TIMEOUT）和
           「AP 不在」（NO_AP_FOUND）的东西。 */
        s_disconnect_reason = ((wifi_event_sta_disconnected_t *)data)->reason;
        xEventGroupSetBits(s_net_events, SELFTEST_WIFI_FAILED_BIT);
    }
}

static void selftest_ping_success_cb(esp_ping_handle_t hdl, void *args)
{
    uint32_t elapsed = 0;
    esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &elapsed, sizeof(elapsed));
    s_ping_time_ms = elapsed;
    s_ping_replies++;
}

static void selftest_ping_end_cb(esp_ping_handle_t hdl, void *args)
{
    xEventGroupSetBits(s_net_events, SELFTEST_PING_DONE_BIT);
}

/*
 * 关联，然后解析域名并 ping。假定 esp_wifi 已经在 STA 模式下 init 并 start 过了
 * （check_wireless() 为它的扫描做了这件事），并且默认的 STA netif 已经存在。它把射频留在
 * 运行状态；由调用方去停。
 */
static size_t check_wifi_connect(bsp_selftest_result_t *out, size_t max, size_t n)
{
    static char ip_detail[48];
    static char dns_detail[56];
    static char ping_detail[56];
    static char assoc_detail[48];

    s_net_events = xEventGroupCreate();
    if (s_net_events == NULL) {
        return push(out, max, n, "WiFi connect", BSP_SELFTEST_FAIL, "no memory");
    }

    esp_event_handler_instance_t h_wifi = NULL, h_ip = NULL;
    esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
                                        selftest_net_event_cb, NULL, &h_wifi);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                        selftest_net_event_cb, NULL, &h_ip);

    wifi_config_t sta = { 0 };
    /* 在一个已清零的结构体上用 strncpy：驱动要的是以 NUL 结尾的字段，SSID 比数组还长时它会
       悄悄出问题。 */
    strncpy((char *)sta.sta.ssid, SELFTEST_WIFI_SSID, sizeof(sta.sta.ssid) - 1);
    strncpy((char *)sta.sta.password, SELFTEST_WIFI_PASS, sizeof(sta.sta.password) - 1);

    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &sta);
    if (err == ESP_OK) {
        err = esp_wifi_connect();
    }
    if (err != ESP_OK) {
        n = push(out, max, n, "WiFi connect", BSP_SELFTEST_FAIL, esp_err_to_name(err));
        goto cleanup;
    }

    ESP_LOGI(TAG, "connecting to \"%s\" ...", SELFTEST_WIFI_SSID);
    EventBits_t bits = xEventGroupWaitBits(s_net_events,
                                           SELFTEST_WIFI_GOT_IP_BIT | SELFTEST_WIFI_FAILED_BIT,
                                           pdFALSE, pdFALSE,
                                           pdMS_TO_TICKS(SELFTEST_WIFI_CONNECT_MS));

    if (!(bits & SELFTEST_WIFI_GOT_IP_BIT)) {
        if (bits & SELFTEST_WIFI_FAILED_BIT) {
            /* reason 15 = 四次握手超时，也就是几乎总意味着密码错；201 = 没找到 AP，也就是
               SSID 错或者不在覆盖范围内。 */
            snprintf(assoc_detail, sizeof(assoc_detail), "disconnected, reason %u",
                     (unsigned)s_disconnect_reason);
        } else {
            snprintf(assoc_detail, sizeof(assoc_detail), "timeout after %d s",
                     SELFTEST_WIFI_CONNECT_MS / 1000);
        }
        n = push(out, max, n, "WiFi connect " SELFTEST_WIFI_SSID,
                 BSP_SELFTEST_FAIL, assoc_detail);
        goto disconnect;
    }

    snprintf(ip_detail, sizeof(ip_detail), "IP " IPSTR, IP2STR(&s_got_ip));
    n = push(out, max, n, "WiFi connect " SELFTEST_WIFI_SSID, BSP_SELFTEST_PASS, ip_detail);

    /* DNS：证明这份租约里带回来的是一个真能用的域名服务器，而不是光有个地址。 */
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
    struct addrinfo *res = NULL;
    if (getaddrinfo(SELFTEST_PING_HOST, NULL, &hints, &res) != 0 || res == NULL) {
        n = push(out, max, n, "DNS " SELFTEST_PING_HOST, BSP_SELFTEST_FAIL, "resolve failed");
        goto disconnect;
    }
    struct in_addr host = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    snprintf(dns_detail, sizeof(dns_detail), "%s -> %s", SELFTEST_PING_HOST, inet_ntoa(host));
    n = push(out, max, n, "DNS " SELFTEST_PING_HOST, BSP_SELFTEST_PASS, dns_detail);

    ip_addr_t target = { 0 };
    target.type = IPADDR_TYPE_V4;
    target.u_addr.ip4.addr = host.s_addr;
    freeaddrinfo(res);

    esp_ping_config_t ping_cfg = ESP_PING_DEFAULT_CONFIG();
    ping_cfg.target_addr = target;
    ping_cfg.count       = SELFTEST_PING_COUNT;

    esp_ping_callbacks_t cbs = {
        .on_ping_success = selftest_ping_success_cb,
        .on_ping_end     = selftest_ping_end_cb,
    };
    esp_ping_handle_t ping = NULL;
    s_ping_replies = 0;
    if (esp_ping_new_session(&ping_cfg, &cbs, &ping) != ESP_OK) {
        n = push(out, max, n, "Ping " SELFTEST_PING_HOST, BSP_SELFTEST_FAIL, "session failed");
        goto disconnect;
    }
    esp_ping_start(ping);
    xEventGroupWaitBits(s_net_events, SELFTEST_PING_DONE_BIT, pdTRUE, pdTRUE,
                        pdMS_TO_TICKS(SELFTEST_PING_WAIT_MS));
    esp_ping_stop(ping);
    esp_ping_delete_session(ping);

    snprintf(ping_detail, sizeof(ping_detail), "%u/%u replies, %u ms",
             (unsigned)s_ping_replies, SELFTEST_PING_COUNT, (unsigned)s_ping_time_ms);
    /* 有的网络是故意丢 ICMP 的，所以在 DNS 已经通了之后，没有回包并不能证明有故障。 */
    n = push(out, max, n, "Ping " SELFTEST_PING_HOST,
             s_ping_replies > 0 ? BSP_SELFTEST_PASS : BSP_SELFTEST_UNKNOWN,
             s_ping_replies > 0 ? ping_detail : "no reply (ICMP may be blocked)");

disconnect:
    esp_wifi_disconnect();
cleanup:
    if (h_wifi) esp_event_handler_instance_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, h_wifi);
    if (h_ip)   esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, h_ip);
    vEventGroupDelete(s_net_events);
    s_net_events = NULL;
    return n;
}
#endif /* BSP_SELFTEST_WIFI_CONNECT */
/* ==================== 临时 WiFi 块结束 =================================== */

/*
 * 射频质量：把扫描结果读回来，报告信号最强那个 AP 的 RSSI。
 *
 * 这是不用任何实验室设备就能做到的、最接近天线检查的东西。一根匹配正确的 2.4 GHz 天线，
 * 离路由器几米远时大致落在 -35..-55 dBm；而天线失谐、pi 型匹配缺件、或者馈线跨过了地平面
 * 缺口的板子，在同一个位置通常要差 15-25 dB。所以下面的门限只是参考性的：它说的是「这块板
 * 看起来是聋的」，而不是证明存在故障 —— 距离和墙体对这个数字的影响，和布线错误一样大。
 */
static size_t check_rf_quality(bsp_selftest_result_t *out, size_t max, size_t n,
                               uint16_t ap_count)
{
    static char detail[64];

    if (ap_count == 0) {
        return push(out, max, n, "RF strength", BSP_SELFTEST_UNKNOWN, "no AP to measure");
    }

    /* 把整张表拉下来，然后只留最强的那个。esp_wifi_scan_get_ap_records 要一块能装下它将要
       返回的全部记录的缓冲，而且它会顺带把驱动里那份副本释放掉，所以只能调用一次。 */
    uint16_t want = ap_count > 20 ? 20 : ap_count;
    wifi_ap_record_t *recs = calloc(want, sizeof(wifi_ap_record_t));
    if (recs == NULL) {
        return push(out, max, n, "RF strength", BSP_SELFTEST_UNKNOWN, "no memory for records");
    }
    if (esp_wifi_scan_get_ap_records(&want, recs) != ESP_OK || want == 0) {
        free(recs);
        return push(out, max, n, "RF strength", BSP_SELFTEST_UNKNOWN, "record read failed");
    }

    int best = -127;
    const char *best_ssid = "?";
    uint8_t best_ch = 0;
    for (uint16_t i = 0; i < want; i++) {
        if (recs[i].rssi > best) {
            best = recs[i].rssi;
            best_ssid = (const char *)recs[i].ssid;
            best_ch = recs[i].primary;
        }
    }

    bsp_selftest_status_t st;
    if (best >= -60) {
        st = BSP_SELFTEST_PASS;          /* 前端健康 */
    } else if (best >= -75) {
        st = BSP_SELFTEST_UNKNOWN;       /* 能用，但也可能只是离得远 */
    } else {
        st = BSP_SELFTEST_FAIL;          /* 聋：怀疑天线或匹配 */
    }
    snprintf(detail, sizeof(detail), "best %d dBm ch%u \"%.16s\"",
             best, (unsigned)best_ch, best_ssid);
    ESP_LOGI(TAG, "RF: strongest of %u AP(s) = %d dBm on ch%u (\"%s\")",
             (unsigned)want, best, (unsigned)best_ch, best_ssid);
    free(recs);
    return push(out, max, n, "RF strength", st, detail);
}

/*
 * 无线：把 WiFi 驱动拉起来到足以读出射频自己的 MAC 并跑一次扫描，然后再关掉。这样不需要
 * AP 密码就能把射频前端遛一遍。BLE 和它共用同一个射频；WiFi init 成功就意味着射频和它的
 * 时钟都是活的，所以 BLE 是从读 MAC 得出结论的，而不是再起一套协议栈（那会和 WiFi 抢
 * 射频）。
 */
static size_t check_wireless(bsp_selftest_result_t *out, size_t max, size_t n)
{
    static char sta_detail[48];
    static char scan_detail[32];

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        n = push(out, max, n, "NVS", BSP_SELFTEST_FAIL, esp_err_to_name(err));
        return push(out, max, n, "WiFi radio", BSP_SELFTEST_SKIP, "NVS unavailable");
    }
    n = push(out, max, n, "NVS", BSP_SELFTEST_PASS, "mounted");

    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        snprintf(sta_detail, sizeof(sta_detail), "MAC %02X:%02X:%02X:%02X:%02X:%02X",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        n = push(out, max, n, "WiFi MAC", BSP_SELFTEST_PASS, sta_detail);
    } else {
        n = push(out, max, n, "WiFi MAC", BSP_SELFTEST_FAIL, "eFuse read failed");
    }

    if (esp_read_mac(mac, ESP_MAC_BT) == ESP_OK) {
        n = push(out, max, n, "BLE radio", BSP_SELFTEST_PASS, "MAC present, stack not started");
    } else {
        n = push(out, max, n, "BLE radio", BSP_SELFTEST_FAIL, "no BT MAC in eFuse");
    }

    /* 扫描测试：证明射频真的能发也能收。 */
    err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return push(out, max, n, "WiFi scan", BSP_SELFTEST_FAIL, "netif init failed");
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return push(out, max, n, "WiFi scan", BSP_SELFTEST_FAIL, "event loop failed");
    }
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&wcfg) != ESP_OK) {
        return push(out, max, n, "WiFi scan", BSP_SELFTEST_FAIL, "esp_wifi_init failed");
    }
    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK || esp_wifi_start() != ESP_OK) {
        esp_wifi_deinit();
        return push(out, max, n, "WiFi scan", BSP_SELFTEST_FAIL, "radio would not start");
    }

    uint16_t ap_count = 0;
    if (esp_wifi_scan_start(NULL, true) == ESP_OK &&
        esp_wifi_scan_get_ap_num(&ap_count) == ESP_OK) {
        snprintf(scan_detail, sizeof(scan_detail), "%u AP(s) found", (unsigned)ap_count);
        /* 在屏蔽室里扫到 0 个 AP 不是硬件故障。 */
        n = push(out, max, n, "WiFi scan", ap_count > 0 ? BSP_SELFTEST_PASS : BSP_SELFTEST_UNKNOWN,
                 ap_count > 0 ? scan_detail : "scan ran, no AP in range");
    } else {
        n = push(out, max, n, "WiFi scan", BSP_SELFTEST_FAIL, "scan failed");
    }

    /* 天线/射频匹配的判断，门限和理由见 check_rf_quality()。 */
    n = check_rf_quality(out, max, n, ap_count);

#if BSP_SELFTEST_WIFI_CONNECT
    /* 到这里射频还开着，而且还在 STA 模式，这正是连通性测试需要的状态。它自己会断开连接，
       但把驱动留在运行状态，交给下面的 stop。 */
    n = check_wifi_connect(out, max, n);
#endif

    esp_wifi_stop();
    esp_wifi_deinit();
    return n;
}

int bsp_i2c_scan(void)
{
    i2c_master_bus_handle_t bus = bsp_priv_i2c_bus();
    if (bus == NULL) {
        ESP_LOGE(TAG, "i2c scan: bus not initialized");
        return -1;
    }

    int found = 0;
    ESP_LOGI(TAG, "---- I2C scan (SDA=%d SCL=%d) ----", BOARD_I2C_SDA, BOARD_I2C_SCL);
    /* 0x00 和 0x78-0x7F 是 I2C 规范保留的地址，跳过。 */
    for (uint16_t addr = 0x08; addr <= 0x77; addr++) {
        if (i2c_master_probe(bus, addr, SELFTEST_I2C_TIMEOUT_MS) == ESP_OK) {
            ESP_LOGI(TAG, "  found device at 0x%02X", (unsigned)addr);
            found++;
        }
    }
    ESP_LOGI(TAG, "---- I2C scan done: %d device(s) ----", found);
    return found;
}

#if CONFIG_EEBADGE_HAS_TOUCH
int bsp_touch_monitor(int seconds)
{
    i2c_master_bus_handle_t bus = bsp_priv_i2c_bus();
    if (bus == NULL) {
        ESP_LOGE(TAG, "touch monitor: i2c bus not initialized");
        return -1;
    }

    /* 在共用总线上自己开一个 device 句柄：这样是直接读控制器，绕过 esp_lcd_touch 和 LVGL，
       所以这里能读到数据就证明芯片和总线都是好的，故障范围就缩小到 INT 走线或者 LVGL 那条
       路径上。 */
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = BOARD_I2C_ADDR_TOUCH,
        .scl_speed_hz    = BOARD_I2C_CLK_SPEED_HZ,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(bus, &dev_cfg, &dev) != ESP_OK) {
        ESP_LOGE(TAG, "touch monitor: add device 0x%02X failed", BOARD_I2C_ADDR_TOUCH);
        return -1;
    }

    ESP_LOGI(TAG, "---- touch monitor: TOUCH THE SCREEN NOW (%d s) ----", seconds);
    ESP_LOGI(TAG, "  addr 0x%02X, INT=GPIO%d, RST=GPIO%d",
             BOARD_I2C_ADDR_TOUCH, BOARD_LCD_TOUCH_INT, BOARD_LCD_TOUCH_RST);

    int hits = 0;
    const int polls = seconds * 20;             /* 50 ms 一次 */
    for (int i = 0; i < polls; i++) {
        /* CST816 系列上，寄存器 0x02 起是 [num, x_h, x_l, y_h, y_l, ...]。 */
        const uint8_t reg = TOUCH_DATA_START_REG;
        uint8_t buf[6] = {0};
        esp_err_t err = i2c_master_transmit_receive(dev, &reg, 1, buf, sizeof(buf),
                                                   SELFTEST_I2C_TIMEOUT_MS);
        int level = gpio_get_level(BOARD_LCD_TOUCH_INT);
        if (err == ESP_OK && buf[0] > 0) {
            uint16_t x = (uint16_t)(((buf[1] & 0x0F) << 8) | buf[2]);
            uint16_t y = (uint16_t)(((buf[3] & 0x0F) << 8) | buf[4]);
            ESP_LOGI(TAG, "  TOUCH n=%u x=%u y=%u (INT=%d)", buf[0], x, y, level);
            hits++;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    i2c_master_bus_rm_device(dev);
    ESP_LOGI(TAG, "---- touch monitor done: %d hit(s) ----", hits);
    if (hits == 0) {
        ESP_LOGW(TAG, "no touch data: chip silent on I2C (check addr/bus/reset)");
    }
    return hits;
}
#endif /* CONFIG_EEBADGE_HAS_TOUCH */

/* ---- 对外入口 ---- */

size_t bsp_selftest_run(bsp_selftest_result_t *out, size_t max)
{
    if (out == NULL || max == 0) {
        return 0;
    }
    memset(out, 0, max * sizeof(*out));

    size_t n = 0;
    n = check_display(out, max, n);
    n = check_i2c(out, max, n);
#if BOARD_HAS_PMIC_AXP2101
    n = check_pmic(out, max, n);
#endif
#if BOARD_HAS_IMU_QMI8658A
    n = check_imu(out, max, n);
#endif
#ifdef BOARD_I2C_ADDR_RTC
    n = check_rtc(out, max, n);
#endif
#ifdef BOARD_I2C_ADDR_CODEC
    n = check_codec(out, max, n);
#endif
    n = check_psram(out, max, n);
    n = check_flash(out, max, n);
    n = check_wireless(out, max, n);

    ESP_LOGI(TAG, "---- hardware self-test (%u checks) ----", (unsigned)n);
    for (size_t i = 0; i < n; i++) {
        ESP_LOGI(TAG, "  %-16s %-8s %s", out[i].name,
                 bsp_selftest_status_str(out[i].status), out[i].detail);
    }
    ESP_LOGI(TAG, "---------------------------------------");
    return n;
}
