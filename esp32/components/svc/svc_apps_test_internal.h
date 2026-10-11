/* 开发控制台的组件内部接口；只由控制台任务操作诊断状态。 */
#pragma once
#include "svc_apps.h"
#include <stddef.h>
extern size_t failed_size;
extern uint32_t failed_caps,failed_count;
extern const char *failed_function;
extern uint32_t tx_failures,tx_retries,tx_format_failures;
bool diagnostic_reply(const char *,...);
void command(const char *,tinyrt_frame_t *,svc_apps_snapshot_t *);
void svc_apps_test_start(void);
