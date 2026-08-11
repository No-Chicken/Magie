#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

typedef int esp_partition_type_t;
typedef int esp_partition_subtype_t;

#define ESP_PARTITION_TYPE_DATA 0x01
#define ESP_PARTITION_SUBTYPE_DATA_SPIFFS 0x82

typedef struct {
    uint32_t size;
    char label[17];
} esp_partition_t;

const esp_partition_t *esp_partition_find_first(
    esp_partition_type_t type,
    esp_partition_subtype_t subtype,
    const char *label);
esp_err_t esp_partition_read(
    const esp_partition_t *partition,
    size_t src_offset,
    void *destination,
    size_t size);
