#pragma once
#include <stdbool.h>
#include <stdint.h>

/* 文本生产者可以在 UART 或 NimBLE 任务中运行，Guest 回调只由应用 worker 消费。 */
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
