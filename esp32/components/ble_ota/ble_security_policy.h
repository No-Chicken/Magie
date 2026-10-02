#ifndef BLE_SECURITY_POLICY_H
#define BLE_SECURITY_POLICY_H
#include <stdbool.h>
bool ble_security_allowed(bool encrypted, bool authenticated, bool bonded,
                          bool owner_matches, unsigned key_size);
bool ble_management_allowed(bool transfer_active, unsigned opcode);
#endif
