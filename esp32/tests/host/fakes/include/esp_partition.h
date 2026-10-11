#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"
#include "esp_flash.h"
typedef uintptr_t esp_partition_mmap_handle_t;
typedef struct {const char *label; uint32_t address,size; uint8_t type,subtype; bool encrypted; bool readonly; uint32_t erase_size; esp_flash_t *flash_chip;} esp_partition_t;
typedef int esp_partition_type_t;
typedef int esp_partition_subtype_t;
#define ESP_PARTITION_TYPE_DATA 1
#define ESP_PARTITION_TYPE_APP 0
#define ESP_PARTITION_SUBTYPE_ANY 255
const esp_partition_t *esp_partition_find_first(esp_partition_type_t,esp_partition_subtype_t,const char *);
esp_err_t esp_partition_read(const esp_partition_t *,size_t,void *,size_t);
esp_err_t esp_partition_write(const esp_partition_t *,size_t,const void *,size_t);
esp_err_t esp_partition_erase_range(const esp_partition_t *,size_t,size_t);
#define ESP_PARTITION_TYPE_ANY 255
typedef struct test_iterator *esp_partition_iterator_t;
esp_partition_iterator_t esp_partition_find(esp_partition_type_t,esp_partition_subtype_t,const char *);
const esp_partition_t *esp_partition_get(esp_partition_iterator_t);
esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t);
void esp_partition_iterator_release(esp_partition_iterator_t);
esp_err_t esp_partition_register_external(esp_flash_t *,uint32_t,uint32_t,const char *,esp_partition_type_t,esp_partition_subtype_t,const esp_partition_t **);

#define ESP_PARTITION_MMAP_DATA 0
esp_err_t esp_partition_mmap(const esp_partition_t *,size_t,size_t,int,const void **,esp_partition_mmap_handle_t *);
void esp_partition_munmap(esp_partition_mmap_handle_t);
