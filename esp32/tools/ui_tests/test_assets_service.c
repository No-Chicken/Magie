/* 完整生产 svc/目录代码；仅用内存分区和确定性锁替代 Flash/FreeRTOS。 */
#define _CRT_SECURE_NO_WARNINGS
#include <stdbool.h>
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "svc_assets.h"
#ifdef _MSC_VER
#define __attribute__(x)
#endif
#include "ble_ota.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_INVALID_VERSION 0x10a
#define ESP_ERR_NOT_FINISHED 0x10b
#define ESP_PARTITION_TYPE_DATA 1
#define ESP_PARTITION_SUBTYPE_ANY 255
#define APP_EVT_ASSETS_CHANGED 7
#define portMAX_DELAY 0xffffffff
typedef void *SemaphoreHandle_t;
typedef struct { uint32_t size; } esp_partition_t;
static const esp_partition_t partition = { .size = 65536 };
static uint8_t flash_bytes[65536];
static int lock_depth, posted, fail_erase;
static bool require_directory_lock;
static SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
static void xSemaphoreTake(SemaphoreHandle_t h, unsigned ticks)
{ (void)h; (void)ticks; CHECK(lock_depth == 0); lock_depth++; }
static void xSemaphoreGive(SemaphoreHandle_t h)
{ (void)h; CHECK(lock_depth == 1); lock_depth--; }
static int64_t esp_timer_get_time(void) { return 1000; }
static const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *name)
{ (void)type; (void)subtype; CHECK(!strcmp(name, "storage")); return &partition; }
static esp_err_t esp_partition_read(const esp_partition_t *p, size_t off, void *out, size_t len)
{ CHECK(off + len <= p->size); memcpy(out, flash_bytes + off, len); return ESP_OK; }
static esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t off, size_t len)
{
    CHECK(off + len <= p->size);
    if (require_directory_lock && off == 0) CHECK(lock_depth == 1);
    if (fail_erase) return ESP_FAIL;
    memset(flash_bytes + off, 255, len); return ESP_OK;
}
static esp_err_t esp_partition_write(const esp_partition_t *p, size_t off, const void *data, size_t len)
{ CHECK(off + len <= p->size); memcpy(flash_bytes + off, data, len); return ESP_OK; }
static void app_event_post(int event, const void *data, size_t len)
{
    (void)data; (void)len; CHECK(event == APP_EVT_ASSETS_CHANGED);
    /* 真实事件接收侧可能重入快照，发布期间不能持 service mutex。 */
    CHECK(lock_depth == 0);
    asset_store_t snapshot;
    CHECK(svc_assets_directory_get(&snapshot) == ESP_OK);
    posted++;
}
#define TAG asset_store_tag
#include "asset_store_under_test.h"
#undef TAG
#include "assets_under_test.h"

static void seed_directory(void)
{
    require_directory_lock = false;
    memset(flash_bytes, 255, sizeof(flash_bytes));
    CHECK(asset_store_init() == ESP_ERR_NOT_FOUND);
    CHECK(asset_store_commit(4096, 100, ASSET_KIND_IMAGE, "one") == ESP_OK);
    CHECK(asset_store_commit(8192, 100, ASSET_KIND_ANIM, "clip") == ESP_OK);
    CHECK(asset_store_commit(12288, 100, ASSET_KIND_IMAGE, "two") == ESP_OK);
    require_directory_lock = true;
    posted = 0;
}

int main(void)
{
    const ble_ota_sink_t *sink = svc_assets_sink();
    CHECK(sink != NULL);
    seed_directory();
    /* 曾在检查 busy 后释放锁再删除：START 可在这个间隙读到不一致目录。 */
    CHECK(svc_assets_delete(0) == ESP_OK);
    CHECK(asset_store_get()->count == 2 && posted == 1);
    asset_store_t snapshot;
    CHECK(svc_assets_directory_get(NULL) == ESP_ERR_INVALID_ARG);
    CHECK(svc_assets_delete_slot(NULL) == ESP_ERR_INVALID_ARG);
    seed_directory();
    CHECK(svc_assets_directory_get(&snapshot) == ESP_OK && snapshot.count == 3);
    CHECK(svc_assets_delete_slot(&snapshot.slots[0]) == ESP_OK);
    /* 第二个勾选项原下标 2，现在已经移到 1；仍应删 "two"，保留 clip。 */
    CHECK(svc_assets_delete_slot(&snapshot.slots[2]) == ESP_OK);
    CHECK(asset_store_get()->count == 1);
    CHECK(!strcmp(asset_store_get()->slots[0].name, "clip"));
    CHECK(snapshot.count == 3 && !strcmp(snapshot.slots[0].name, "one"));
    CHECK(svc_assets_delete_slot(&snapshot.slots[2]) == ESP_ERR_NOT_FOUND);
    CHECK(posted == 2);
    CHECK(svc_assets_delete_slot(&snapshot.slots[1]) == ESP_OK);
    CHECK(asset_store_get()->count == 0 && posted == 3);

    seed_directory();
    CHECK(svc_assets_directory_get(&snapshot) == ESP_OK);
    asset_slot_t mismatch = snapshot.slots[0];
    mismatch.length++;
    CHECK(svc_assets_delete_slot(&mismatch) == ESP_ERR_NOT_FOUND);
    mismatch = snapshot.slots[0]; mismatch.kind = ASSET_KIND_ANIM;
    CHECK(svc_assets_delete_slot(&mismatch) == ESP_ERR_NOT_FOUND);
    mismatch = snapshot.slots[0]; strcpy(mismatch.name, "replacement");
    CHECK(svc_assets_delete_slot(&mismatch) == ESP_ERR_NOT_FOUND);
    mismatch = snapshot.slots[0]; mismatch.offset = 16384;
    CHECK(svc_assets_delete_slot(&mismatch) == ESP_ERR_NOT_FOUND && posted == 0);
    fail_erase = 1;
    CHECK(svc_assets_delete_slot(&snapshot.slots[0]) == ESP_FAIL);
    CHECK(asset_store_get()->count == 3 && posted == 0);
    fail_erase = 0;

    CHECK(sink->begin(NULL, 68) == ESP_OK);
    CHECK(svc_assets_delete_slot(&snapshot.slots[0]) == ESP_ERR_INVALID_STATE);
    CHECK(svc_assets_delete(0) == ESP_ERR_INVALID_STATE);
    CHECK(svc_assets_delete_nth_of_kind(ASSET_KIND_IMAGE, 0) == ESP_ERR_INVALID_STATE);
    CHECK(svc_assets_erase_all() == ESP_ERR_INVALID_STATE && posted == 0);
    CHECK(svc_assets_directory_get(&snapshot) == ESP_OK && snapshot.count == 3);
    uint8_t data[68] = { 'E', 'E', 'N', 'V', ASSET_KIND_IMAGE };
    memcpy(data + 8, "new", 4);
    CHECK(sink->write(NULL, data, sizeof(data)) == ESP_OK);
    CHECK(sink->finish(NULL) == ESP_OK);
    CHECK(asset_store_get()->count == 4 && posted == 1);
    CHECK(svc_assets_delete_slot(&snapshot.slots[0]) == ESP_OK);
    CHECK(asset_store_get()->count == 3 && posted == 2);
    CHECK(svc_assets_erase_all() == ESP_OK);
    CHECK(asset_store_get()->count == 0 && posted == 3);
    CHECK(lock_depth == 0);
    puts("PASS serialized asset delete/commit, stable selection, empty directory, failures and busy rejection");
    return 0;
}
