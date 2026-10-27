#include "bsp_acc_port.h"
#include "boards/board_select.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#if BOARD_HAS_ACCESSORY_PORT
/* 帧最长 66 字节；驱动 TX 不设缓冲，写入直接进硬件 FIFO。 */
#define ACC_RX_BUFFER 512
/* 2 个字符没有新数据就报接收超时，一帧收完约 0.2 ms 内唤醒读取方。 */
#define ACC_RX_TIMEOUT_SYMBOLS 2
static bool s_ready;
static bsp_acc_port_edge_cb_t s_on_rise;
static void *s_arg;
static void IRAM_ATTR rx_rise_isr(void *arg)
{
    (void)arg;
    if (s_on_rise) s_on_rise(s_arg);
}
#endif
esp_err_t bsp_acc_port_init(uint32_t baud, bsp_acc_port_edge_cb_t on_rise, void *arg)
{
#if BOARD_HAS_ACCESSORY_PORT
    if (s_ready) return ESP_OK;
    if (!on_rise) return ESP_ERR_INVALID_ARG;
    s_on_rise = on_rise;
    s_arg = arg;
    const uart_config_t config = {
        .baud_rate = (int)baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_driver_install(BOARD_ACC_UART_NUM, ACC_RX_BUFFER, 0, 0, NULL, 0);
    if (err != ESP_OK) return err;
    err = uart_param_config(BOARD_ACC_UART_NUM, &config);
    if (err == ESP_OK)
        err = uart_set_pin(BOARD_ACC_UART_NUM, BOARD_ACC_TX, BOARD_ACC_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err == ESP_OK) err = uart_set_rx_timeout(BOARD_ACC_UART_NUM, ACC_RX_TIMEOUT_SYMBOLS);
    /* 板上没有外部下拉：内部下拉同时承担在位检测，所有状态下都保持。
       uart_set_pin 不改 GPIO 矩阵引脚的上下拉，所以放在它之后设置。 */
    if (err == ESP_OK) err = gpio_set_pull_mode(BOARD_ACC_RX, GPIO_PULLDOWN_ONLY);
    if (err == ESP_OK) err = gpio_set_intr_type(BOARD_ACC_RX, GPIO_INTR_POSEDGE);
    if (err == ESP_OK) err = gpio_intr_disable(BOARD_ACC_RX);
    if (err == ESP_OK) {
        /* PMIC IRQ 可能已经装过 ISR 服务，那不是错误。 */
        err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
        if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;
    }
    if (err == ESP_OK) err = gpio_isr_handler_add(BOARD_ACC_RX, rx_rise_isr, NULL);
    if (err != ESP_OK) {
        (void)uart_driver_delete(BOARD_ACC_UART_NUM);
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
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    return enable ? gpio_intr_enable(BOARD_ACC_RX) : gpio_intr_disable(BOARD_ACC_RX);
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
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    return uart_write_bytes(BOARD_ACC_UART_NUM, data, len) == (int)len ? ESP_OK : ESP_FAIL;
#else
    (void)data; (void)len;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
