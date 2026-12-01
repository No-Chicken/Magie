#pragma once
#include "acc_msg.h"

void svc_accessory_on_gamepad(void *ctx, const acc_gamepad_t *pad, bool connected);
void svc_accessory_on_home(void *ctx);
int svc_accessory_set_prompt(const acc_prompt_t *prompt);
void svc_accessory_begin_text_session(uint32_t session);
void svc_accessory_clear_prompts(void);
/* Level 9 焦点镜像到 pogo 文本外设。0 外设已协商 FOCUS；-2 未连接（焦点仍保存，握手后重放）。 */
int svc_accessory_focus(const acc_focus_meta_t *meta, const uint8_t *text, uint16_t len, int16_t caret);
void svc_accessory_text_set(uint16_t rev, const uint8_t *text, uint16_t len, int16_t caret);
void svc_accessory_blur(uint16_t rev);
