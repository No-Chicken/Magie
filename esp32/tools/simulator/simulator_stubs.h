#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 仅供受控截图使用；普通仿真不主动建立模拟连接。 */
void simulator_set_ota_channel(int channel);
void simulator_set_bluetooth_connected(bool connected);
void simulator_set_ota_status(int state, unsigned received, unsigned total, int error);
void simulator_set_pairing(bool bonded, bool pairing_open, bool passkey_visible, bool authenticated);

#ifdef __cplusplus
}
#endif
