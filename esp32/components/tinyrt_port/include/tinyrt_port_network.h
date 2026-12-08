#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int32_t tinyrt_port_https_get(const char *url, uint32_t length);
int32_t tinyrt_port_https_read(void *dst, uint32_t capacity);
void tinyrt_port_https_cancel(void);

/* Level 9 句柄式 HTTP(S)、WebSocket 与套接字，语义见 tinyrt_runtime.h 的 tinyrt_device_api_t。
 * 句柄从 1 开始，打开时 0 表示句柄已用完。所有调用只拷贝缓冲，不等待网络。 */
int32_t tinyrt_port_http_request(uint32_t method, const char *url, uint32_t url_len,
                                 const char *headers, uint32_t headers_len,
                                 const void *body, uint32_t body_len, uint32_t total_ms, uint32_t idle_ms);
int32_t tinyrt_port_http_write(int32_t handle, const void *data, uint32_t length);
int32_t tinyrt_port_http_status(int32_t handle);
int32_t tinyrt_port_http_read(int32_t handle, void *dst, uint32_t capacity);
int32_t tinyrt_port_http_header(int32_t handle, const char *name, uint32_t name_len, void *dst, uint32_t capacity);
void tinyrt_port_http_close(int32_t handle);
void tinyrt_port_http_close_all(void);
bool tinyrt_port_http_busy(void);

int32_t tinyrt_port_ws_open(const char *url, uint32_t url_len, const char *headers, uint32_t headers_len,
                            uint32_t timeout_ms);
int32_t tinyrt_port_ws_state(int32_t handle);
int32_t tinyrt_port_ws_send(int32_t handle, uint32_t type, const void *data, uint32_t length);
int32_t tinyrt_port_ws_recv(int32_t handle, void *dst, uint32_t capacity, uint32_t *type);
void tinyrt_port_ws_close(int32_t handle);
void tinyrt_port_ws_close_all(void);
bool tinyrt_port_ws_busy(void);

int32_t tinyrt_port_sock_open(uint32_t type, const char *host, uint32_t host_len, uint32_t port, uint32_t timeout_ms);
int32_t tinyrt_port_sock_state(int32_t handle);
int32_t tinyrt_port_sock_send(int32_t handle, const void *data, uint32_t length);
int32_t tinyrt_port_sock_recv(int32_t handle, void *dst, uint32_t capacity);
void tinyrt_port_sock_close(int32_t handle);
void tinyrt_port_sock_close_all(void);
bool tinyrt_port_sock_busy(void);

/* 应用会话内设置网络。空 SSID 和空密码清除本次配置。站点在本会话内常驻，重置时关闭全部连接。 */
int32_t tinyrt_port_wifi_configure(const char *ssid, uint32_t ssid_len,
                                  const char *password, uint32_t password_len);
int32_t tinyrt_port_wifi_status(void);
void tinyrt_port_wifi_reset(void);
int32_t tinyrt_port_wifi_mac(uint8_t mac[6]);

/* Level 13 附近徽章直连（ESP-NOW），语义见 tinyrt_device_api_t 的 peer_*。
 * set_app 在会话启动时登记 app_id，包头带它的哈希，不同应用互不可见。
 * open/close 不等待射频，射频在后台任务里启停。 */
void tinyrt_port_peer_set_app(const char *app_id, size_t length);
int32_t tinyrt_port_peer_open(uint32_t channel, uint32_t flags);
int32_t tinyrt_port_peer_send(uint32_t peer, const void *data, uint32_t length);
int32_t tinyrt_port_peer_recv(uint32_t *peer, int32_t *rssi, void *dst, uint32_t capacity);
int32_t tinyrt_port_peer_pair(uint32_t peer, uint32_t code);
void tinyrt_port_peer_close(void);
