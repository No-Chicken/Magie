#pragma once
#include "fake_ble_lifecycle.h"
#include "host/ble_store.h"
typedef struct { ble_addr_t identity,rpa;bool in_ram,in_nvs; } fake_ble_mapping_t;
extern fake_ble_mapping_t mappings[2];
extern int ram[9],durable[9],delete_calls,flush_calls,clear_error,clear_error_type,flush_error;
