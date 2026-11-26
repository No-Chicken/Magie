#pragma once
#include <stdint.h>

int32_t svc_apps_https_get(const char *url, uint32_t length);
int32_t svc_apps_https_read(void *dst, uint32_t capacity);
void svc_apps_https_cancel(void);
