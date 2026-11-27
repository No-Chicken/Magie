#pragma once
#include <stdint.h>

int32_t tinyrt_port_https_get(const char *url, uint32_t length);
int32_t tinyrt_port_https_read(void *dst, uint32_t capacity);
void tinyrt_port_https_cancel(void);

/* 应用会话内设置网络。空 SSID 和空密码清除本次配置。 */
int32_t tinyrt_port_wifi_configure(const char *ssid, uint32_t ssid_len,
                                  const char *password, uint32_t password_len);
int32_t tinyrt_port_wifi_status(void);
void tinyrt_port_wifi_reset(void);
