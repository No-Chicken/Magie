#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
/* 板级布局验证及相对寻址；调用者不可使用绝对 Flash 地址。 */
esp_err_t bsp_app_storage_init(void);
esp_err_t bsp_app_storage_read(uint32_t offset, void *bytes, size_t size);
esp_err_t bsp_app_storage_program(uint32_t offset, const void *bytes, size_t size);
esp_err_t bsp_app_storage_erase(uint32_t offset, size_t size);
const char *bsp_app_data_partition_label(void);
/* 只读检查 app_data；相对地址，单次最多 4096 字节，无写/擦接口。 */
esp_err_t bsp_app_data_read(uint32_t offset, void *bytes, size_t size);
typedef struct {
    uint32_t internal_total, internal_free, internal_largest;
    uint32_t external_total, external_free, external_largest;
} bsp_app_memory_stats_t;
/* 只读堆状态；未注册的内存区为 0，不依赖 Flash/NVS 初始化。
 * 每类内存的 free/largest 取自同一次 heap info；六项整体并非原子快照。 */
esp_err_t bsp_app_memory_stats(bsp_app_memory_stats_t *out);
