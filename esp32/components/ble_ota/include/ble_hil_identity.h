#pragma once
#ifdef MAGIE_BLE_HIL
#include <stdint.h>
#include "esp_err.h"

esp_err_t ble_hil_identity_address(uint8_t out_be[6]);
esp_err_t ble_hil_new_challenge(uint32_t *pin, uint8_t challenge[16]);
#endif
