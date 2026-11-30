#pragma once

#include <stdint.h>
#include "esp_err.h"

esp_err_t svc_link_start(void);
void svc_link_set_session(uint32_t session);
void svc_link_end_session(uint32_t session);
int32_t svc_link_open(uint32_t flags);
void svc_link_close(void);
int32_t svc_link_status(void);
/* 应用 worker 处理空闲到期与失败的关闭请求。 */
void svc_link_poll(void);
