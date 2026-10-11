#pragma once
#include "ble_hs.h"
#define BLE_STORE_OBJ_TYPE_OUR_SEC 1
#define BLE_STORE_OBJ_TYPE_PEER_SEC 2
#define BLE_STORE_OBJ_TYPE_CCCD 3
#define BLE_STORE_OBJ_TYPE_CSFC 8
#define BLE_STORE_OBJ_TYPE_PEER_ADDR 6
#define BLE_STORE_OBJ_TYPE_ENC_ADV_DATA 5
#define BLE_STORE_OBJ_TYPE_LOCAL_IRK 7
union ble_store_key {int unused;struct {ble_addr_t peer_rpa_addr;uint8_t idx;} rpa_rec;};
int ble_store_util_bonded_peers(ble_addr_t *,int *,int);
int ble_store_util_delete_all(int,const union ble_store_key *);
void ble_store_config_init(void);
