#pragma once
#include "sdkconfig.h"
#include "svc_link.h"
#include "acc_msg.h"

int svc_link_set_prompt(const acc_prompt_t *prompt);
void svc_link_clear_prompts(void);
/* Level 9 焦点：必要时自动打开输入窗口。0 窗口已打开；-2 未绑定或不可用（焦点仍保存）。 */
#if CONFIG_MAGIE_EEDB
int32_t svc_link_focus(const acc_focus_meta_t *meta, const uint8_t *text, uint16_t len, int16_t caret, bool auto_open);
#else
int32_t svc_link_focus(const acc_focus_meta_t *meta, const uint8_t *text, uint16_t len, int16_t caret);
#endif
void svc_link_text_set(uint16_t rev, const uint8_t *text, uint16_t len, int16_t caret);
/* 发送退出并在 1 s 后关闭由焦点打开的窗口。 */
void svc_link_blur(uint16_t rev);
