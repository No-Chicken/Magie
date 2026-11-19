#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/*
 * pogo 外设口：3V3 UART（8N1，无流控）+ RX 在位检测。没有外设口的板返回 NOT_SUPPORTED。
 *
 * RX 常驻内部下拉：没插外设时读低，外设 TX 空闲为高即表示在位。UART 始终挂在
 * RX 上，未插入时线上为低，最多收到一个 break 字节，由协议层丢弃。
 */

/* 在中断上下文里调用：只能做 ISR 安全的事（如 vTaskNotifyGiveFromISR），且必须 IRAM_ATTR。 */
typedef void (*bsp_acc_port_edge_cb_t)(void *arg);

esp_err_t bsp_acc_port_init(uint32_t baud, bsp_acc_port_edge_cb_t on_rise, void *arg);
bool bsp_acc_port_rx_high(void);
/* 等待在位时打开 RX 高电平单次中断及唤醒；收发期间关闭并持防休眠锁。
 * enable=true 且 RX 为低才释放锁；配置失败保留已有保护并返回错误。 */
esp_err_t bsp_acc_port_watch(bool enable);
/* 丢弃已缓冲的接收数据。 */
esp_err_t bsp_acc_port_flush(void);
/* 阻塞到收到至少 1 字节或超时，再顺带取走已缓冲的字节。
 * 返回读到的字节数，超时为 0，未初始化或出错为负。 */
int bsp_acc_port_read(uint8_t *buf, size_t capacity, uint32_t timeout_ms);
esp_err_t bsp_acc_port_write(const uint8_t *data, size_t len);
/* 与 watch 和 write 串行调用。先 watch(false) 持防休眠锁，再等待 TX 发完并切换反相。
 * TX 持续低电平期间禁止发送和重臂在位检测，结束时用 false 恢复。 */
esp_err_t bsp_acc_port_tx_hold_low(bool low);
#ifdef __cplusplus
}
#endif
