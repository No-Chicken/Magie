#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sdkconfig.h"

/* 文本生产者可以在 UART、USB 或 NimBLE 任务中运行，Guest 回调只由应用 worker 消费。
 * source 即应用事件的来源号：0 pogo，1 BLE，2 USB（Type-C 数据线）。 */
enum { SVC_TEXT_SOURCE_POGO = 0, SVC_TEXT_SOURCE_BLE = 1, SVC_TEXT_SOURCE_USB = 2 };
uint8_t svc_apps_text_push(uint8_t source, uint8_t field, const uint8_t *text, uint8_t len);
void svc_apps_link_changed(int32_t status);
void svc_apps_text_session(bool enable);
void svc_apps_text_activate(uint32_t session);
bool svc_apps_link_next(int32_t *status);
bool svc_apps_text_next(int32_t *field, int32_t *len, int32_t *source);
void svc_apps_text_finish(void);
int32_t svc_apps_text_read(void *dst, uint32_t capacity);
int32_t svc_apps_text_prompt(uint32_t field, uint32_t flags, uint32_t max,
                             const char *label, uint32_t length);

/* Level 9 焦点式文本。状态由应用 worker 修改，外设回调只调用 svc_apps_text_edit。
 * 每个会话一个焦点；rev 在每次被接受的改动后递增，手机端据此丢弃旧回显。 */
#define SVC_TEXT_FOCUS_MAX 256u
int32_t svc_apps_text_focus_state(uint32_t flags, uint32_t max, const char *text, uint32_t len,
                                  int32_t caret, uint16_t *rev);
int32_t svc_apps_text_set_state(const char *text, uint32_t len, int32_t caret, uint16_t *rev);
/* 返回退出前的 rev；没有焦点时返回 -1。 */
int32_t svc_apps_text_blur_state(void);
int32_t svc_apps_text_value(void *dst, uint32_t capacity);
uint32_t svc_apps_text_focus_flags(void);
/* 外设提交完整新值（source 0 pogo，1 BLE，2 USB；flags ACC_EDIT_COMMIT/CANCEL）。返回 ACC_TEXT_*。 */
uint8_t svc_apps_text_edit(uint8_t source, uint16_t focus_id, const uint8_t *text, uint16_t len, int16_t caret,
                           uint8_t flags, uint16_t *rev);
/* 合并后的编辑事件：最多每 50 ms 一次，COMMIT/CANCEL/FOCUS_LOST 立即投递。 */
bool svc_apps_edit_next(int32_t *caret, int32_t *len, int32_t *arg);

#if CONFIG_MAGIE_EEDB
#include "acc_msg.h"
typedef struct {
    uint32_t token;
    uint16_t max, len;
    uint8_t flags, hint_len;
    char hint[ACC_FOCUS_HINT_MAX];
    uint8_t value[SVC_TEXT_FOCUS_MAX];
} svc_apps_usb_focus_t;
/* 应用 worker 绑定已验证的焦点说明，并取得 USB 编辑器就绪状态。 */
bool svc_apps_text_usb_bind(uint16_t rev, const char *hint, uint8_t hint_len);
bool svc_apps_text_usb_focus(svc_apps_usb_focus_t *out);
/* 应用 worker 的 EDIT 回调已返回；仍保留的焦点可以开始下一次输入。 */
void svc_apps_text_edit_finish(void);
/* data 为固定 256 字节槽，len 以后的字节必须为零。 */
uint8_t svc_apps_text_usb_commit(uint32_t token, const uint8_t data[SVC_TEXT_FOCUS_MAX], uint16_t len);
#endif
