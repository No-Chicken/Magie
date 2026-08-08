/*
 * Hardware self-test for the EEBadge.
 *
 * Probes each block and produces a flat pass/fail report. Lives inside the BSP
 * because it needs the private I2C bus handle and the board profile; callers
 * only ever see device names and verdicts.
 *
 * Deliberate non-checks:
 *  - The touch controller is NOT required to answer a bare I2C probe. A CST820
 *    clock-gates its I2C block and only responds after a touch event, so
 *    silence there is reported as UNKNOWN, not FAIL.
 *  - The panel has no read-back path over QSPI on this board, so "display" can
 *    only be verified as far as "the driver initialized". Whether pixels are
 *    actually lit is a human judgement, which is what the diagnostics UI is for.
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

/* Per-probe I2C timeout. Generous: some devices are slow to ACK after reset. */
#define SELFTEST_I2C_TIMEOUT_MS   (50)

/* First touch-data register on the CST816 family (and so on the CST820). */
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

/* Append one result if there is room. Returns the new count. */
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

/* ---- Individual checks ---- */

static size_t check_display(bsp_selftest_result_t *out, size_t max, size_t n)
{
#if CONFIG_EEBADGE_HAS_DISPLAY
    /* No read-back path over QSPI: "initialized" is all we can assert here. */
    bool up = bsp_priv_display_ready();
    n = push(out, max, n, "Display CO5300", up ? BSP_SELFTEST_PASS : BSP_SELFTEST_FAIL,
             up ? "panel init OK, check image by eye" : "panel init failed");
#else
    n = push(out, max, n, "Display", BSP_SELFTEST_SKIP, "not fitted");
#endif
    return n;
}

/*
 * Read @p len bytes starting at register @p reg from the device at @p addr.
 *
 * Opens and closes its own device handle each call: the probes below run once at
 * boot, so the churn is irrelevant and it keeps them independent of whatever
 * drivers own these chips later on.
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

    /* Bus-level verdict: at least one required device must answer, otherwise the
       fault is more likely the bus (pull-ups, wrong pins) than every chip. */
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

    /* Insert the bus verdict ahead of the device lines in the log, but keep the
       report flat: append it and let the caller order by name if it cares. */
    bool bus_ok = (required_ok > 0);
    n = push(out, max, n, "I2C bus", bus_ok ? BSP_SELFTEST_PASS : BSP_SELFTEST_FAIL,
             bus_ok ? "responding" : "no device answered");
    (void)required_total;
    return n;
}

/*
 * ---- Functional checks ----
 *
 * An I2C probe only proves a chip ACKs its address. These read the chips' own
 * registers, which is what separates "powered and addressable" from "working":
 * an RTC whose crystal never started still ACKs perfectly.
 *
 * Guarded per address macro because not every board profile defines them.
 */

#ifdef BOARD_I2C_ADDR_PMIC
/*
 * AXP2101 (marked TG28 on this board's U4). Chip ID lives at 0x03; the two
 * status registers below say what the PMIC currently sees on its inputs, which
 * is the part worth reading -- an ID match only proves the die is addressable,
 * whereas the status bytes change with USB and battery, so they prove the
 * analog front end is actually measuring something.
 */
#define AXP2101_REG_STATUS1    (0x00)
#define AXP2101_REG_STATUS2    (0x01)
#define AXP2101_REG_CHIP_ID    (0x03)
#define AXP2101_CHIP_ID_VAL    (0x4A)

static size_t check_pmic(bsp_selftest_result_t *out, size_t max, size_t n)
{
    static char id_detail[40];
    static char st_detail[48];

    uint8_t id = 0;
    if (i2c_read_reg(BOARD_I2C_ADDR_PMIC, AXP2101_REG_CHIP_ID, &id, 1) != ESP_OK) {
        return push(out, max, n, "PMIC id", BSP_SELFTEST_FAIL, "chip ID read failed");
    }
    snprintf(id_detail, sizeof(id_detail), "chip ID 0x%02X", id);
    /* Report the value either way: a mismatch here means the part is a variant
       or a different die, not necessarily a fault, so it is not a hard FAIL. */
    n = push(out, max, n, "PMIC AXP2101/TG28 id",
             id == AXP2101_CHIP_ID_VAL ? BSP_SELFTEST_PASS : BSP_SELFTEST_UNKNOWN, id_detail);

    uint8_t st1 = 0, st2 = 0;
    if (i2c_read_reg(BOARD_I2C_ADDR_PMIC, AXP2101_REG_STATUS1, &st1, 1) != ESP_OK ||
        i2c_read_reg(BOARD_I2C_ADDR_PMIC, AXP2101_REG_STATUS2, &st2, 1) != ESP_OK) {
        return push(out, max, n, "PMIC status", BSP_SELFTEST_FAIL, "status read failed");
    }
    snprintf(st_detail, sizeof(st_detail), "status 0x%02X 0x%02X", st1, st2);
    /* All-zero on both would mean the register file is not being driven. */
    return push(out, max, n, "PMIC status",
                (st1 == 0 && st2 == 0) ? BSP_SELFTEST_FAIL : BSP_SELFTEST_PASS, st_detail);
}
#endif /* BOARD_I2C_ADDR_PMIC */

#ifdef BOARD_I2C_ADDR_IMU
/* QMI8658A: WHO_AM_I always reads 0x05; accelerometer output registers follow. */
#define QMI8658_REG_WHO_AM_I   (0x00)
#define QMI8658_REG_CTRL1      (0x02)
#define QMI8658_REG_CTRL2      (0x03)
#define QMI8658_REG_CTRL7      (0x08)
#define QMI8658_REG_AX_L       (0x35)
#define QMI8658_WHO_AM_I_VAL   (0x05)

static size_t check_imu(bsp_selftest_result_t *out, size_t max, size_t n)
{
    static char id_detail[40];
    static char acc_detail[48];

    uint8_t id = 0;
    esp_err_t err = i2c_read_reg(BOARD_I2C_ADDR_IMU, QMI8658_REG_WHO_AM_I, &id, 1);
    if (err != ESP_OK) {
        return push(out, max, n, "IMU id", BSP_SELFTEST_FAIL, "WHO_AM_I read failed");
    }
    if (id != QMI8658_WHO_AM_I_VAL) {
        snprintf(id_detail, sizeof(id_detail), "WHO_AM_I 0x%02X, expected 0x%02X",
                 id, QMI8658_WHO_AM_I_VAL);
        n = push(out, max, n, "IMU id", BSP_SELFTEST_FAIL, id_detail);
        return n;
    }
    n = push(out, max, n, "IMU id", BSP_SELFTEST_PASS, "QMI8658A (WHO_AM_I 0x05)");

    /* Enable the accelerometer: CTRL1 sets address auto-increment, CTRL2 picks
       +/-8g at 1000 Hz, CTRL7 turns the sensor on. Values from the datasheet's
       minimal start-up sequence; the driver proper will configure this properly. */
    uint8_t seq[][2] = {
        { QMI8658_REG_CTRL1, 0x60 },
        { QMI8658_REG_CTRL2, 0x24 },
        { QMI8658_REG_CTRL7, 0x01 },
    };
    i2c_master_bus_handle_t bus = bsp_priv_i2c_bus();
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = BOARD_I2C_ADDR_IMU,
        .scl_speed_hz    = BOARD_I2C_CLK_SPEED_HZ,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (bus == NULL || i2c_master_bus_add_device(bus, &dev_cfg, &dev) != ESP_OK) {
        return push(out, max, n, "IMU data", BSP_SELFTEST_UNKNOWN, "could not open device");
    }
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        i2c_master_transmit(dev, seq[i], 2, SELFTEST_I2C_TIMEOUT_MS);
    }
    i2c_master_bus_rm_device(dev);
    vTaskDelay(pdMS_TO_TICKS(50));      /* let one sample land */

    /* Six bytes: ax, ay, az as little-endian signed 16-bit. */
    uint8_t raw[6] = {0};
    err = i2c_read_reg(BOARD_I2C_ADDR_IMU, QMI8658_REG_AX_L, raw, sizeof(raw));
    if (err != ESP_OK) {
        return push(out, max, n, "IMU data", BSP_SELFTEST_FAIL, "accel read failed");
    }
    int16_t ax = (int16_t)((raw[1] << 8) | raw[0]);
    int16_t ay = (int16_t)((raw[3] << 8) | raw[2]);
    int16_t az = (int16_t)((raw[5] << 8) | raw[4]);

    /* At rest exactly one g acts on the device, so the vector magnitude must be
       non-trivial. All-zero means the sensor is not converting. Full-scale is
       +/-8 g over 32768 counts, so 1 g is ~4096 counts. */
    int32_t mag_sq = (int32_t)ax * ax + (int32_t)ay * ay + (int32_t)az * az;
    snprintf(acc_detail, sizeof(acc_detail), "ax=%d ay=%d az=%d", ax, ay, az);
    if (mag_sq == 0) {
        return push(out, max, n, "IMU data", BSP_SELFTEST_FAIL, "all axes zero");
    }
    return push(out, max, n, "IMU data", BSP_SELFTEST_PASS, acc_detail);
}
#endif /* BOARD_I2C_ADDR_IMU */

#ifdef BOARD_I2C_ADDR_RTC
/* PCF8563: control/status 2 holds the voltage-low flag; seconds register 0x02
   carries VL in bit 7 and BCD seconds in bits 6..0. */
#define PCF8563_REG_SECONDS    (0x02)
#define PCF8563_VL_MASK        (0x80)

static size_t check_rtc(bsp_selftest_result_t *out, size_t max, size_t n)
{
    static char detail[56];

    uint8_t sec_raw = 0;
    if (i2c_read_reg(BOARD_I2C_ADDR_RTC, PCF8563_REG_SECONDS, &sec_raw, 1) != ESP_OK) {
        return push(out, max, n, "RTC read", BSP_SELFTEST_FAIL, "seconds read failed");
    }

    /* VL set means the oscillator stopped at some point, so the held time is not
       trustworthy. The chip still counts, so this is a warning, not a failure. */
    bool vl = (sec_raw & PCF8563_VL_MASK) != 0;
    uint8_t bcd = sec_raw & 0x7F;
    unsigned sec1 = ((bcd >> 4) * 10) + (bcd & 0x0F);

    /* Ticking test: the crystal is the part most likely to be dead, and a dead
       crystal still ACKs. Wait past a second boundary and re-read. */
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
/* ES8311 identifies itself as 0x83 0x11 across registers 0xFD/0xFE.
   Each register is read on its own transaction: this codec does not
   auto-increment its address pointer, so a 2-byte burst read from 0xFD
   returns 0x83 and then garbage. */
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
 * TEMPORARY: WiFi connectivity self-test.
 *
 * Contains a plaintext SSID and password, so it is bring-up scaffolding only --
 * delete this whole block (down to the matching end marker) plus the
 * check_wifi_connect() call in bsp_selftest_run() before this goes anywhere
 * near a release. Nothing else in the BSP depends on it.
 *
 * Why this exists at all: the scan test above only proves the radio can
 * transmit and receive. Associating, getting a DHCP lease, resolving a name and
 * getting ICMP replies back are four separate things that fail for four
 * different reasons, so each gets its own line in the report.
 * ========================================================================= */
#define BSP_SELFTEST_WIFI_CONNECT   1

#if BSP_SELFTEST_WIFI_CONNECT
#include "freertos/event_groups.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"
#include "ping/ping_sock.h"

/* Spelled as the scan reports it: "huawei", not "huaiwei". */
#define SELFTEST_WIFI_SSID          "your-ssid-here"
#define SELFTEST_WIFI_PASS          "your-password-here"
#define SELFTEST_PING_HOST          "baidu.com"

#define SELFTEST_WIFI_GOT_IP_BIT    BIT0
#define SELFTEST_WIFI_FAILED_BIT    BIT1
#define SELFTEST_PING_DONE_BIT      BIT2

/* Association can take a while on a busy 2.4 GHz band; DHCP adds to it. */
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
        /* The reason code is what separates "wrong password" (AUTH_FAIL /
           HANDSHAKE_TIMEOUT) from "AP not there" (NO_AP_FOUND). */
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
 * Associate, then resolve and ping. Assumes esp_wifi is already inited and
 * started in STA mode (check_wireless() does that for its scan) and that the
 * default STA netif exists. Leaves the radio running; the caller stops it.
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
    /* strncpy over a zeroed struct: the driver wants NUL-terminated fields and
       silently misbehaves if the SSID is longer than the array. */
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
            /* Reason 15 = 4-way handshake timeout, i.e. almost always a wrong
               password; 201 = no AP found, i.e. wrong SSID or out of range. */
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

    /* DNS: proves the lease carried a usable resolver, not just an address. */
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
    /* Some networks drop ICMP on purpose, so silence is not proof of a fault
       once DNS has already worked. */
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
/* ==================== end of temporary WiFi block ======================== */

/*
 * RF quality: read back the scan results and report the strongest AP's RSSI.
 *
 * This is the closest thing to an antenna check that needs no lab gear. A
 * correctly matched 2.4 GHz antenna a few metres from a router lands around
 * -35..-55 dBm; a board with a detuned antenna, a missing pi-match component or
 * a feed line routed over a ground gap typically reads 15-25 dB worse from the
 * same spot. The thresholds below are therefore advisory: they flag "this looks
 * deaf" rather than proving a fault, since distance and walls move the number
 * as much as a layout mistake does.
 */
static size_t check_rf_quality(bsp_selftest_result_t *out, size_t max, size_t n,
                               uint16_t ap_count)
{
    static char detail[64];

    if (ap_count == 0) {
        return push(out, max, n, "RF strength", BSP_SELFTEST_UNKNOWN, "no AP to measure");
    }

    /* Pull the whole list, then keep the strongest. esp_wifi_scan_get_ap_records
       needs a buffer for as many records as it will return, and frees the
       driver's copy as a side effect, so it must be called exactly once. */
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
        st = BSP_SELFTEST_PASS;          /* healthy front end */
    } else if (best >= -75) {
        st = BSP_SELFTEST_UNKNOWN;       /* workable, but could be distance */
    } else {
        st = BSP_SELFTEST_FAIL;          /* deaf: suspect antenna or matching */
    }
    snprintf(detail, sizeof(detail), "best %d dBm ch%u \"%.16s\"",
             best, (unsigned)best_ch, best_ssid);
    ESP_LOGI(TAG, "RF: strongest of %u AP(s) = %d dBm on ch%u (\"%s\")",
             (unsigned)want, best, (unsigned)best_ch, best_ssid);
    free(recs);
    return push(out, max, n, "RF strength", st, detail);
}

/*
 * Wireless: bring the WiFi driver up far enough to read the radio's own MAC and
 * run one scan, then shut it back down. This exercises the RF front end without
 * needing an AP password. BLE shares the same radio; a successful WiFi init
 * means the radio and its clocks are alive, so BLE is reported from the MAC
 * read rather than by starting a second stack (which would fight for the radio).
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

    /* Scan test: proves the radio actually transmits and receives. */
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
        /* Zero APs in a shielded room is not a hardware fault. */
        n = push(out, max, n, "WiFi scan", ap_count > 0 ? BSP_SELFTEST_PASS : BSP_SELFTEST_UNKNOWN,
                 ap_count > 0 ? scan_detail : "scan ran, no AP in range");
    } else {
        n = push(out, max, n, "WiFi scan", BSP_SELFTEST_FAIL, "scan failed");
    }

    /*
     * Antenna / RF matching verdict. The strongest AP in range is the useful
     * number: a board whose antenna is badly matched or whose feed line is wrong
     * reads 15-25 dB down on the same spot as a good one. Absolute values depend
     * on where the router is, so this is a smoke test, not a measurement --
     * compare against a known-good board in the same position to judge properly.
     */
    n = check_rf_quality(out, max, n, ap_count);

#if BSP_SELFTEST_WIFI_CONNECT
    /* Radio is still up and in STA mode here, which is what the connect test
       needs. It disconnects itself but leaves the driver running for the stop
       below. */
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
    /* 0x00 and 0x78-0x7F are reserved by the I2C spec; skip them. */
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

    /* Own device handle on the shared bus: this reads the controller directly,
       bypassing esp_lcd_touch and LVGL, so a hit here proves the chip and the
       bus are fine and narrows the fault to INT wiring or the LVGL path. */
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
    const int polls = seconds * 20;             /* 50 ms period */
    for (int i = 0; i < polls; i++) {
        /* Register 0x02: [num, x_h, x_l, y_h, y_l, ...] on the CST816 family. */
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

/* ---- Public entry point ---- */

size_t bsp_selftest_run(bsp_selftest_result_t *out, size_t max)
{
    if (out == NULL || max == 0) {
        return 0;
    }
    memset(out, 0, max * sizeof(*out));

    size_t n = 0;
    n = check_display(out, max, n);
    n = check_i2c(out, max, n);
#ifdef BOARD_I2C_ADDR_PMIC
    n = check_pmic(out, max, n);
#endif
#ifdef BOARD_I2C_ADDR_IMU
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
