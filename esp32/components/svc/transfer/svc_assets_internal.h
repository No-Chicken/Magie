/*
 * svc_assets 的组件内部接口：把 sink 交给 svc_ota 去注册。
 *
 * 不放 include/svc_assets.h 是因为那个头是公开的，而 ble_ota_sink_t 是协议层类型 ——
 * svc 的 CMakeLists 把 ble_ota 放在 PRIV_REQUIRES，正是为了让依赖 svc 的组件（ui）
 * 看不到 GATT 那一套。sink 只在 svc 内部从 svc_assets 传到 svc_ota，所以它属于这里。
 */
#pragma once

#include "ble_ota.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 拿素材接收的 sink，给 ble_ota_start() 的表用。
 *
 * 返回的指针指向静态存储，永不为 NULL。
 */
const ble_ota_sink_t *svc_assets_sink(void);

#ifdef __cplusplus
}
#endif
