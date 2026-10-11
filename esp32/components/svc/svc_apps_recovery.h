#pragma once
#include "tinyrt_store.h"
#include <stdbool.h>
/* Worker-only durable crash marker. The timer hook only stamps RTC + resets. */
tinyrt_status_t svc_apps_recovery_init(void);
/* 仅初始化成功且本次启动已持久化隔离时为 true；由服务 owner 读取。 */
bool svc_apps_recovery_recovered(void);
bool svc_apps_recovery_blocked(const tinyrt_package_id_t *);
tinyrt_status_t svc_apps_recovery_begin(const tinyrt_package_id_t *);
tinyrt_status_t svc_apps_recovery_finish(void);
/* Successful explicit uninstall releases this app's bounded isolation slot. */
tinyrt_status_t svc_apps_recovery_forget(const tinyrt_package_id_t *);
void svc_apps_recovery_restart(void *);

/* 组件内部恢复状态；RTC cookie 仅供复位恢复与主机故障注入使用。 */
extern bool svc_apps_recovery_pending;
extern volatile uint32_t svc_apps_recovery_cookie[2];
