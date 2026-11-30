#pragma once
#include "svc_link.h"
#include "acc_msg.h"

int svc_link_set_prompt(const acc_prompt_t *prompt);
void svc_link_clear_prompts(void);
