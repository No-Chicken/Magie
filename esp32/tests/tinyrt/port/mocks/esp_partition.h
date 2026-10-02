#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_flash.h"
#define ESP_PARTITION_TYPE_ANY 0xff
#define ESP_PARTITION_SUBTYPE_ANY 0xff
#define ESP_PARTITION_TYPE_DATA 1
typedef struct {
    char label[17];
    uint8_t type,subtype;
    uint32_t address,size,erase_size;
    esp_flash_t *flash_chip;
    bool encrypted,readonly;
} esp_partition_t;
typedef struct test_iterator *esp_partition_iterator_t;
esp_partition_iterator_t esp_partition_find(uint8_t,uint8_t,const char*);
const esp_partition_t *esp_partition_get(esp_partition_iterator_t);
esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t);
void esp_partition_iterator_release(esp_partition_iterator_t);
const esp_partition_t *esp_partition_find_first(uint8_t,uint8_t,const char*);
esp_err_t esp_partition_register_external(esp_flash_t*,uint32_t,uint32_t,const char*,uint8_t,uint8_t,const esp_partition_t**);
esp_err_t esp_partition_read(const esp_partition_t*,uint32_t,void*,size_t);
esp_err_t esp_partition_write(const esp_partition_t*,uint32_t,const void*,size_t);
esp_err_t esp_partition_erase_range(const esp_partition_t*,uint32_t,size_t);
