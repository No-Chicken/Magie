#include "bsp_acc_port.h"
#include "bsp_private.h"
#include "boards/board_select.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_attr.h"
#include "esp_pm.h"
#include "freertos/FreeRTOS.h"
#if BOARD_HAS_ACCESSORY_PORT
/* 帧最长 66 字节；驱动 TX 不设缓冲，写入直接进硬件 FIFO。 */
#define ACC_RX_BUFFER 512
/* 2 个字符没有新数据就报接收超时，一帧收完约 0.2 ms 内唤醒读取方。 */
#define ACC_RX_TIMEOUT_SYMBOLS 2
/* 115200 baud 下，66 字节完整发出约需 6 ms。 */
#define ACC_TX_DRAIN_MS 10
static bool s_ready;
/* 串口控制由外设服务串行调用；ISR 只关闭 IRQ 并通知任务。 */
static esp_pm_lock_handle_t s_uart_awake;
static bool s_uart_awake_held;
static bool s_tx_low;
static esp_err_t keep_uart_awake(void)
{
    if (s_uart_awake_held) return ESP_OK;
    esp_err_t err = esp_pm_lock_acquire(s_uart_awake);
    if (err == ESP_OK) s_uart_awake_held = true;
    return err;
}
static bsp_acc_port_edge_cb_t s_on_rise;
static void *s_arg;
static void IRAM_ATTR rx_rise_isr(void *arg)
{
    (void)arg;
    /* 高电平 IRQ 只报一次，避免外设 TX 空闲时持续进入中断。 */
    (void)gpio_intr_disable(BOARD_ACC_RX);
    if (s_on_rise) s_on_rise(s_arg);
}
#endif
esp_err_t bsp_acc_port_init(uint32_t baud, bsp_acc_port_edge_cb_t on_rise, void *arg)
{
#if BOARD_HAS_ACCESSORY_PORT
    if (s_ready) return ESP_OK;
    if (!on_rise) return ESP_ERR_INVALID_ARG;
    esp_err_t err = ESP_OK;
    if (!s_uart_awake)
        err = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "acc_uart", &s_uart_awake);
    if (err != ESP_OK) return err;
    err = keep_uart_awake();
    if (err != ESP_OK) {
        if (esp_pm_lock_delete(s_uart_awake) == ESP_OK) s_uart_awake = NULL;
        return err;
    }
    s_on_rise = on_rise;
    s_arg = arg;
    const uart_config_t config = {
        .baud_rate = (int)baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    err = uart_driver_install(BOARD_ACC_UART_NUM, ACC_RX_BUFFER, 0, 0, NULL, 0);
    bool installed = err == ESP_OK;
    if (err == ESP_OK) err = uart_param_config(BOARD_ACC_UART_NUM, &config);
    if (err == ESP_OK)
        err = uart_set_pin(BOARD_ACC_UART_NUM, BOARD_ACC_TX, BOARD_ACC_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err == ESP_OK) err = uart_set_rx_timeout(BOARD_ACC_UART_NUM, ACC_RX_TIMEOUT_SYMBOLS);
    /* 板上没有外部下拉：内部下拉同时承担在位检测，所有状态下都保持。
       uart_set_pin 不改 GPIO 矩阵引脚的上下拉，所以放在它之后设置。 */
    if (err == ESP_OK) err = gpio_set_pull_mode(BOARD_ACC_RX, GPIO_PULLDOWN_ONLY);
    /* handler_add 会自动开 IRQ；任务句柄尚未建立时保持触发类型禁用。 */
    if (err == ESP_OK) err = gpio_set_intr_type(BOARD_ACC_RX, GPIO_INTR_DISABLE);
    if (err == ESP_OK) err = gpio_intr_disable(BOARD_ACC_RX);
    if (err == ESP_OK) err = bsp_priv_gpio_isr_init();
    if (err == ESP_OK) err = gpio_isr_handler_add(BOARD_ACC_RX, rx_rise_isr, NULL);
    if (err == ESP_OK) err = gpio_intr_disable(BOARD_ACC_RX);
    if (err != ESP_OK) {
        if (installed) (void)uart_driver_delete(BOARD_ACC_UART_NUM);
        if (esp_pm_lock_release(s_uart_awake) == ESP_OK) s_uart_awake_held = false;
        if (!s_uart_awake_held && esp_pm_lock_delete(s_uart_awake) == ESP_OK) s_uart_awake = NULL;
        return err;
    }
    s_ready = true;
    return ESP_OK;
#else
    (void)baud; (void)on_rise; (void)arg;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
bool bsp_acc_port_rx_high(void)
{
#if BOARD_HAS_ACCESSORY_PORT
    return s_ready && gpio_get_level(BOARD_ACC_RX);
#else
    return false;
#endif
}
esp_err_t bsp_acc_port_watch(bool enable)
{
#if BOARD_HAS_ACCESSORY_PORT
    if (!s_ready || (enable && s_tx_low)) return ESP_ERR_INVALID_STATE;
    /* UART 等待接收时不能自动休眠；先持锁，再修改 IRQ/wakeup 配置。
       配置或 release 失败都保留锁，不能把未知状态当作安全空闲。 */
    esp_err_t err = keep_uart_awake();
    if (err != ESP_OK) return err;
    err = gpio_intr_disable(BOARD_ACC_RX);
    if (err != ESP_OK) return err;
    if (!enable) return gpio_wakeup_disable(BOARD_ACC_RX);
    /* wakeup 和普通 IRQ 共用 int_type，统一用高电平并由 ISR 单次关闭。 */
    err = gpio_wakeup_enable(BOARD_ACC_RX, GPIO_INTR_HIGH_LEVEL);
    if (err == ESP_OK) err = gpio_intr_enable(BOARD_ACC_RX);
    if (err != ESP_OK) return err;
    /* 高电平可能仍在在位消抖阶段，必须保留锁；未插入时释放，保持基线省电。
       读低后刚插入的竞态由仍有效的高电平 wakeup 覆盖。 */
    if (!gpio_get_level(BOARD_ACC_RX)) {
        err = esp_pm_lock_release(s_uart_awake);
        if (err == ESP_OK) s_uart_awake_held = false;
    }
    return err;
#else
    (void)enable;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
esp_err_t bsp_acc_port_flush(void)
{
#if BOARD_HAS_ACCESSORY_PORT
    return s_ready ? uart_flush_input(BOARD_ACC_UART_NUM) : ESP_ERR_INVALID_STATE;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
int bsp_acc_port_read(uint8_t *buf, size_t capacity, uint32_t timeout_ms)
{
#if BOARD_HAS_ACCESSORY_PORT
    if (!s_ready || !buf || !capacity) return -1;
    int n = uart_read_bytes(BOARD_ACC_UART_NUM, buf, 1, pdMS_TO_TICKS(timeout_ms));
    if (n <= 0 || capacity == 1) return n;
    /* uart_read_bytes 要凑够长度才返回；先等 1 字节再取缓冲，避免多等一个超时。 */
    size_t more = 0;
    if (uart_get_buffered_data_len(BOARD_ACC_UART_NUM, &more) != ESP_OK || !more) return n;
    if (more > capacity - 1) more = capacity - 1;
    int m = uart_read_bytes(BOARD_ACC_UART_NUM, buf + 1, more, 0);
    return m > 0 ? n + m : n;
#else
    (void)buf; (void)capacity; (void)timeout_ms;
    return -1;
#endif
}
esp_err_t bsp_acc_port_write(const uint8_t *data, size_t len)
{
#if BOARD_HAS_ACCESSORY_PORT
    if (!s_ready || s_tx_low) return ESP_ERR_INVALID_STATE;
    return uart_write_bytes(BOARD_ACC_UART_NUM, data, len) == (int)len ? ESP_OK : ESP_FAIL;
#else
    (void)data; (void)len;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
esp_err_t bsp_acc_port_tx_hold_low(bool low)
{
#if BOARD_HAS_ACCESSORY_PORT
    if (!s_ready || (low && !s_uart_awake_held)) return ESP_ERR_INVALID_STATE;
    if (low == s_tx_low) return ESP_OK;
    if (low) {
        /* 写入返回时 FIFO 和移位寄存器可能仍在发送，先等停位发完。 */
        esp_err_t err = uart_wait_tx_done(BOARD_ACC_UART_NUM, pdMS_TO_TICKS(ACC_TX_DRAIN_MS));
        if (err != ESP_OK) return err;
    }
    esp_err_t err = uart_set_line_inverse(BOARD_ACC_UART_NUM, low ? UART_SIGNAL_TXD_INV : UART_SIGNAL_INV_DISABLE);
    if (err == ESP_OK) s_tx_low = low;
    return err;
#else
    (void)low;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
