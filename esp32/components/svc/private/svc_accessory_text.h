#pragma once
#include "acc_msg.h"

void svc_accessory_on_gamepad(void *ctx, const acc_gamepad_t *pad, bool connected);
void svc_accessory_on_home(void *ctx);
int svc_accessory_set_prompt(const acc_prompt_t *prompt);
void svc_accessory_begin_text_session(uint32_t session);
void svc_accessory_clear_prompts(void);
