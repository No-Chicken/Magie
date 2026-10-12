/* 开发控制台的组件内部接口；只由控制台任务操作诊断状态。 */
#pragma once
#include "svc_apps.h"
#include <stddef.h>
extern size_t svc_apps_test_failed_size;
extern uint32_t svc_apps_test_failed_caps,svc_apps_test_failed_count;
extern const char *svc_apps_test_failed_function;
extern uint32_t svc_apps_test_tx_failures,svc_apps_test_tx_retries,svc_apps_test_tx_format_failures;
bool svc_apps_test_diagnostic_reply(const char *,...);
void svc_apps_test_command(const char *,tinyrt_frame_t *,svc_apps_snapshot_t *);
void svc_apps_test_start(void);
