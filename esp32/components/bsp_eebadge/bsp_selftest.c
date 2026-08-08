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
