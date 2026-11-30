#pragma once
#include "svc_apps_state.h"

/* 为旧会话和 UI/worker 交错用例建立指定起点。生产二进制没有这些写入口。 */
void session_fixture_boot(const tinyrt_package_id_t *first);
void session_fixture_catalog(uint32_t count, const char *second);
void session_fixture_intent(uint32_t desired);
void session_fixture_permissions(uint32_t permissions);
void session_fixture_running(uint32_t session, uint32_t permissions, tinyrt_package_fallback_t fallback);
const svc_apps_snapshot_t *session_fixture_snapshot(void);
