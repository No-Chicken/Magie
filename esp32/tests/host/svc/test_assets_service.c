/* 生产服务与素材目录分别链接，平台依赖由可控替身提供。 */
#include "fake_assets.h"
#include "svc_assets_internal.h"
#include <string.h>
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
    fake_assets_reset();
    const ble_ota_sink_t *sink = svc_assets_sink();
    CHECK(sink != NULL);
    seed_directory();
    /* busy 检查与删除须在同一持锁区间，避免 START 读取正在修改的目录。 */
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
