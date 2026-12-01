#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

/* 应用会话的 Wi-Fi。凭据只存在 RAM。首个网络请求拉起站点，之后在本会话内常驻；
 * 换凭据或 wifi_reset（应用退出、故障）时递增代号，并在后台任务里关闭射频。 */
int32_t net_session_configure(const char *ssid, uint32_t ssid_len,
                              const char *password, uint32_t password_len);
void net_session_reset(void);
bool net_session_configured(void);
uint32_t net_session_generation(void);
/* 工作任务调用：确保本代站点已启动并等待 IP。代号过期、cancelled 置位或超时返回 false。 */
bool net_session_wait_online(uint32_t generation, atomic_bool *cancelled, uint32_t timeout_ms);
/* 当前代站点已拿到 IP。 */
bool net_session_online(void);
