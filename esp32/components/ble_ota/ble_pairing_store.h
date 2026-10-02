#pragma once
/* 仅在 host 已停止且 NimBLE store 尚未 deinit 时调用。 */
int ble_pairing_store_clear_peers(void);
void ble_pairing_store_reset(void);
