#include "pcf8563.h"

#include <stdlib.h>
#include <string.h>

#include "esp_check.h"

static const char *TAG = "pcf8563";

/* 寄存器映射（NXP PCF8563 数据手册表 4）。 */
#define REG_CTRL_STATUS1  0x00
#define REG_VL_SECONDS    0x02   /* 七个时间寄存器里的第一个 */
#define REG_COUNT         7      /* 0x02..0x08：秒、分、时、日、星期、月、年 */

#define CTRL1_STOP        (1 << 5)
#define SECONDS_VL        (1 << 7)   /* 电压过低：时间不可信 */

/* 这七字节时间块里的下标。 */
#define IDX_SEC   0
#define IDX_MIN   1
#define IDX_HOUR  2
#define IDX_MDAY  3
#define IDX_WDAY  4
#define IDX_MON   5
#define IDX_YEAR  6

/* 大多数寄存器的高位芯片自己是不管的；把它们掩掉，别把垃圾喂给 BCD 解码。 */
#define MASK_SEC   0x7F
#define MASK_MIN   0x7F
#define MASK_HOUR  0x3F
#define MASK_MDAY  0x3F
#define MASK_WDAY  0x07
#define MASK_MON   0x1F

#define I2C_TIMEOUT_MS  100

struct pcf8563_t {
    i2c_master_dev_handle_t dev;
};

static inline uint8_t bcd2bin(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }
static inline uint8_t bin2bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

static esp_err_t reg_read(pcf8563_handle_t h, uint8_t reg, uint8_t *buf, size_t len)
{
    return i2c_master_transmit_receive(h->dev, &reg, 1, buf, len, I2C_TIMEOUT_MS);
}

static esp_err_t reg_write(pcf8563_handle_t h, uint8_t reg, const uint8_t *buf, size_t len)
{
    /* 最大的一次写就是七个时间寄存器加上一个寄存器地址。 */
    uint8_t tx[1 + REG_COUNT];
    if (len > sizeof(tx) - 1) {
        return ESP_ERR_INVALID_SIZE;
    }
    tx[0] = reg;
    memcpy(&tx[1], buf, len);
    return i2c_master_transmit(h->dev, tx, len + 1, I2C_TIMEOUT_MS);
}

esp_err_t pcf8563_create(i2c_master_bus_handle_t bus, uint8_t addr,
                         uint32_t scl_speed_hz, pcf8563_handle_t *out)
{
    ESP_RETURN_ON_FALSE(bus && out, ESP_ERR_INVALID_ARG, TAG, "bad args");

    pcf8563_handle_t h = calloc(1, sizeof(struct pcf8563_t));
    ESP_RETURN_ON_FALSE(h, ESP_ERR_NO_MEM, TAG, "no mem");

    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = addr,
        .scl_speed_hz    = scl_speed_hz,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &h->dev);
    if (err != ESP_OK) {
        free(h);
        return err;
    }
    *out = h;
    return ESP_OK;
}

esp_err_t pcf8563_delete(pcf8563_handle_t handle)
{
    if (!handle) {
        return ESP_OK;
    }
    esp_err_t err = i2c_master_bus_rm_device(handle->dev);
    free(handle);
    return err;
}

esp_err_t pcf8563_is_valid(pcf8563_handle_t handle, bool *valid)
{
    ESP_RETURN_ON_FALSE(handle && valid, ESP_ERR_INVALID_ARG, TAG, "bad args");

    uint8_t sec;
    ESP_RETURN_ON_ERROR(reg_read(handle, REG_VL_SECONDS, &sec, 1), TAG, "read VL failed");
    *valid = (sec & SECONDS_VL) == 0;
    return ESP_OK;
}

esp_err_t pcf8563_get_time(pcf8563_handle_t handle, struct tm *out)
{
    ESP_RETURN_ON_FALSE(handle && out, ESP_ERR_INVALID_ARG, TAG, "bad args");

    uint8_t r[REG_COUNT];
    /* 一次连读：芯片在第一个读动作时就把整块冻住了，所以这七个寄存器不会在秒的进位边界上被
       撕开。 */
    ESP_RETURN_ON_ERROR(reg_read(handle, REG_VL_SECONDS, r, sizeof(r)), TAG, "read time failed");

    memset(out, 0, sizeof(*out));
    out->tm_sec  = bcd2bin(r[IDX_SEC]  & MASK_SEC);
    out->tm_min  = bcd2bin(r[IDX_MIN]  & MASK_MIN);
    out->tm_hour = bcd2bin(r[IDX_HOUR] & MASK_HOUR);
    out->tm_mday = bcd2bin(r[IDX_MDAY] & MASK_MDAY);
    out->tm_wday = r[IDX_WDAY] & MASK_WDAY;
    out->tm_mon  = bcd2bin(r[IDX_MON]  & MASK_MON) - 1;   /* 芯片是 1..12，tm 是 0..11 */
    /* 世纪标志（月寄存器的 bit 7）忽略 —— 见头文件：这个编码由本驱动自己定，写的时候恒为
       0，于是范围固定在 2000..2099。tm_year 是从 1900 数起的。 */
    out->tm_year = bcd2bin(r[IDX_YEAR]) + 100;
    return ESP_OK;
}

esp_err_t pcf8563_set_time(pcf8563_handle_t handle, const struct tm *in)
{
    ESP_RETURN_ON_FALSE(handle && in, ESP_ERR_INVALID_ARG, TAG, "bad args");
    /* tm_year 100..199 就是 2000..2099，也就是上面那个世纪约定覆盖的范围。 */
    ESP_RETURN_ON_FALSE(in->tm_year >= 100 && in->tm_year <= 199,
                        ESP_ERR_INVALID_ARG, TAG, "year %d out of 2000..2099", in->tm_year + 1900);
    ESP_RETURN_ON_FALSE(in->tm_mon >= 0 && in->tm_mon <= 11 &&
                        in->tm_mday >= 1 && in->tm_mday <= 31 &&
                        in->tm_hour >= 0 && in->tm_hour <= 23 &&
                        in->tm_min  >= 0 && in->tm_min  <= 59 &&
                        in->tm_sec  >= 0 && in->tm_sec  <= 60 &&
                        in->tm_wday >= 0 && in->tm_wday <= 6,
                        ESP_ERR_INVALID_ARG, TAG, "time fields out of range");

    uint8_t r[REG_COUNT];
    /* 清掉电压过低标志的办法，就是在写秒的时候把 VL 位一起写 0，所以一次成功的设置会让时间
       重新变得可信。 */
    r[IDX_SEC]  = bin2bcd((uint8_t)(in->tm_sec == 60 ? 59 : in->tm_sec));  /* 芯片没有闰秒 */
    r[IDX_MIN]  = bin2bcd((uint8_t)in->tm_min);
    r[IDX_HOUR] = bin2bcd((uint8_t)in->tm_hour);
    r[IDX_MDAY] = bin2bcd((uint8_t)in->tm_mday);
    r[IDX_WDAY] = (uint8_t)in->tm_wday;
    r[IDX_MON]  = bin2bcd((uint8_t)(in->tm_mon + 1));   /* 世纪位留在 0 */
    r[IDX_YEAR] = bin2bcd((uint8_t)(in->tm_year - 100));

    /* 先把计数链停住：不停的话，秒可能在我们两次写之间进位，然后进到一个我们已经写过的
       分钟上。 */
    const uint8_t stop = CTRL1_STOP;
    ESP_RETURN_ON_ERROR(reg_write(handle, REG_CTRL_STATUS1, &stop, 1), TAG, "stop failed");

    esp_err_t err = reg_write(handle, REG_VL_SECONDS, r, sizeof(r));

    /* 就算写失败了也要重新启动，否则一次偶发的总线错误会把时钟永久冻在那里。 */
    const uint8_t run = 0;
    esp_err_t err_run = reg_write(handle, REG_CTRL_STATUS1, &run, 1);

    ESP_RETURN_ON_ERROR(err, TAG, "write time failed");
    ESP_RETURN_ON_ERROR(err_run, TAG, "restart failed");
    return ESP_OK;
}
