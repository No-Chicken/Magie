#include "fake_assets.h"
#include "app_bridge.h"
#include "freertos/semphr.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include <string.h>
const esp_partition_t partition = { .size = 65536 };
uint8_t flash_bytes[65536];
int lock_depth, posted, fail_erase;
bool require_directory_lock, interrupt_directory_erase;
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t h, unsigned ticks)
{ (void)h; (void)ticks; CHECK(lock_depth == 0); lock_depth++; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t h)
{ (void)h; CHECK(lock_depth == 1); lock_depth--; return pdTRUE; }
int64_t esp_timer_get_time(void) { return 1000; }
const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *name)
{ (void)type; (void)subtype; CHECK(!strcmp(name, "storage")); return &partition; }
esp_err_t esp_partition_read(const esp_partition_t *p, size_t off, void *out, size_t len)
{ CHECK(off + len <= p->size); memcpy(out, flash_bytes + off, len); return ESP_OK; }
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t off, size_t len)
{
    CHECK(off + len <= p->size);
    if (require_directory_lock && off == 0) CHECK(lock_depth == 1);
    if (fail_erase) return ESP_FAIL;
    if (off == 0 && interrupt_directory_erase) {
        interrupt_directory_erase = false;
        /* Magic survives; partially erased offset 0x1000 now looks like a legacy tail bank. */
        flash_bytes[13] |= 0xe0;
        memset(flash_bytes + ASSET_STORE_HDR_SIZE, 255, len - ASSET_STORE_HDR_SIZE);
        return ESP_FAIL;
    }
    memset(flash_bytes + off, 255, len); return ESP_OK;
}
esp_err_t esp_partition_write(const esp_partition_t *p, size_t off, const void *data, size_t len)
{ CHECK(off + len <= p->size); memcpy(flash_bytes + off, data, len); return ESP_OK; }
esp_err_t app_event_post(app_event_id_t event, const void *data, size_t len)
{
    (void)data; (void)len; CHECK(event == APP_EVT_ASSETS_CHANGED);
    /* 真实事件接收侧可能重入快照，发布期间不能持 service mutex。 */
    CHECK(lock_depth == 0);
    asset_store_t snapshot;
    CHECK(svc_assets_directory_get(&snapshot) == ESP_OK);
    posted++;
    return ESP_OK;
}

void fake_assets_reset(void) {memset(flash_bytes,255,sizeof(flash_bytes));lock_depth=posted=fail_erase=0;require_directory_lock=false;}
