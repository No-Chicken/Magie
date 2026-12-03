#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "acc_msg.h"

/*
 * Type-C 有线输入：EEOT 的 ACC 消息承载 acc_proto 内帧（acc_proto/PROTOCOL.md「USB 数据线」）。
 * 会话规则与 pogo 相同：数据线物理接入即可用，不要求配对，也不需要 link_open。
 * 吧唧发出的帧排进出站队列，由下一次 ACC 应答捎带，EEOT 保持一问一答。
 *
 * 锁顺序：svc_ota_usb 的接收锁 → 本模块的锁。应用 worker 只取本模块的锁；
 * svc_usb_input_session 不持本模块的锁调用 svc_ota_usb_input。
 */

/* ACC 请求 payload：空（只取出站帧）或一帧 6..64 字节的内帧。
 * 应答 payload：status:u32（esp_err_t）、pending:u8（应答后仍在排队的帧数，最多 255）、
 * 随后为若干完整内帧（每帧按 len 字段自定界）。 */
#define SVC_USB_INPUT_REPLY_HEADER 5u
#define SVC_USB_INPUT_QUEUE 1536u

esp_err_t svc_usb_input_init(void);

/* 应用 worker：前台应用开始 / 结束。结束时松开全部按键、撤销字段并清空队列。
 * 输入模式（USB 驱动、接收任务）只在应用运行且数据线连着电脑（收到 SOF）时打开：
 * 只插充电器或用电池时不占内存。 */
void svc_usb_input_session(bool active);
/* 应用 worker 每轮调用：最多每 100 ms 查一次 SOF。连上立即打开输入模式，
 * 持续断开 1 s 才关闭（SOF 检测会短暂误报）。 */
void svc_usb_input_poll(void);

/* svc_ota_usb 持接收锁调用。listen 打开或关闭输入模式。 */
void svc_usb_input_listen(bool on);
/* 处理一条 ACC 请求，把应答写进 reply，返回应答长度。capacity 小于 5 返回 0。 */
size_t svc_usb_input_request(const uint8_t *request, size_t length, uint8_t *reply, size_t capacity);
/* 每轮 USB 读取后调用（约 10–20 ms）：推进超时与 HOST_STATE 心跳。 */
void svc_usb_input_tick(void);
/* 有线输入会话已握手：此时拒收固件、素材和应用包。 */
bool svc_usb_input_active(void);

/* 应用 worker：与 pogo、BLE 相同的字段与焦点镜像。返回值同 svc_accessory_*。 */
int svc_usb_input_set_prompt(const acc_prompt_t *prompt);
int svc_usb_input_focus(const acc_focus_meta_t *meta, const uint8_t *text, uint16_t len, int16_t caret);
void svc_usb_input_text_set(uint16_t rev, const uint8_t *text, uint16_t len, int16_t caret);
void svc_usb_input_blur(uint16_t rev);
void svc_usb_input_clear_prompts(void);

typedef struct {
    uint32_t phase;   /* 0 ABSENT，1 WAIT_HELLO，2 ACTIVE */
    uint32_t crc_err, len_err, ver_err, unknown_type, seq_gap, rate_drop;
    uint32_t queue_drop;
} svc_usb_input_stats_t;
esp_err_t svc_usb_input_stats_get(svc_usb_input_stats_t *out);
