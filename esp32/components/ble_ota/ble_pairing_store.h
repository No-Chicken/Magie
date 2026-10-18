#pragma once
#include <stdbool.h>
#include "esp_err.h"
/* 蓝牙尚未启动时只读绑定是否存在，不初始化 host、不加载密钥。 */
esp_err_t ble_pairing_store_has_peers(bool *out);
/* 仅在 host 已停止且 NimBLE store 尚未 deinit 时调用。 */
int ble_pairing_store_clear_peers(void);
void ble_pairing_store_reset(void);
