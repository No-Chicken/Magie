#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
esp_err_t bsp_app_storage_init(void);
esp_err_t bsp_app_storage_read(uint32_t,void*,size_t);
esp_err_t bsp_app_storage_program(uint32_t,const void*,size_t);
esp_err_t bsp_app_storage_erase(uint32_t,size_t);
const char *bsp_app_data_partition_label(void);
esp_err_t bsp_app_data_read(uint32_t,void*,size_t);
