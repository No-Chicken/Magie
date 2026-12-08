#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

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
/* Level 13 直连。工作任务调用，可能阻塞到射频启动完成。会话已配置凭据时启动或复用站点，
 * ESP-NOW 跟随 AP 信道；否则以不连 AP 的空闲站点启动，用给定信道和本地管理 MAC。
 * 成功返回时 ESP-NOW 已初始化。detach 停 ESP-NOW，并关闭为直连单独开的射频。 */
esp_err_t net_session_peer_attach(uint8_t channel, const uint8_t mac[6], bool *follows_ap);
void net_session_peer_detach(void);
