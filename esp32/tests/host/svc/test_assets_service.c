/* 生产服务与素材目录分别链接，平台依赖由可控替身提供。 */
#include "fake_assets.h"
#include "svc_assets_internal.h"
#include <string.h>
#define FLASH_SECTOR_BYTES 4096u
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

static void test_journal_recovery(const ble_ota_sink_t *sink)
{
    seed_directory();
    /* Emulate the older serial image layout: first bank shares the directory sector. */
    uint32_t first_bank = ASSET_STORE_HDR_SIZE;
    memcpy(flash_bytes + 12, &first_bank, sizeof(first_bank));
    memset(flash_bytes + first_bank, 0x5a, 100);
    uint8_t shared[FLASH_SECTOR_BYTES - ASSET_STORE_HDR_SIZE];
    memcpy(shared, flash_bytes + ASSET_STORE_HDR_SIZE, sizeof(shared));
    CHECK(asset_store_init() == ESP_OK);

    interrupt_directory_erase = true;
    CHECK(svc_assets_delete(1) == ESP_FAIL && posted == 0);
    CHECK(sink->begin(NULL, 68) == ESP_ERR_INVALID_STATE);
    CHECK(svc_assets_delete(0) == ESP_ERR_INVALID_STATE);
    require_directory_lock = false; /* boot */
    CHECK(asset_store_init() == ESP_OK);
    CHECK(asset_store_get()->count == 2);
    CHECK(!strcmp(asset_store_get()->slots[1].name, "two"));
    CHECK(memcmp(shared, flash_bytes + ASSET_STORE_HDR_SIZE, sizeof(shared)) == 0);

    require_directory_lock = true;
    interrupt_directory_erase = true;
    CHECK(svc_assets_erase_all() == ESP_FAIL);
    require_directory_lock = false; /* boot */
    CHECK(asset_store_init() == ESP_ERR_NOT_FOUND);
}

static void test_legacy_tail_with_matching_journal(void)
{
    seed_directory();
    interrupt_directory_erase = true;
    CHECK(svc_assets_delete(1) == ESP_FAIL && posted == 0);

    /* An older directory owns the tail even when its bank happens to contain
       a valid journal-shaped byte sequence. The EEGF header starts before it. */
    uint32_t offset = 53248;
    uint32_t length = 12288;
    const uint8_t bank_header[] = {
        'E', 'E', 'G', 'F', 2, 0, 2, 0, 1, 0, 2, 0, 2, 0, 4, 0, 8, 0, 0, 0
    };
    memcpy(flash_bytes + 12, &offset, sizeof(offset));
    memcpy(flash_bytes + 16, &length, sizeof(length));
    memcpy(flash_bytes + offset, bank_header, sizeof(bank_header));
    uint8_t journal_tail[2 * FLASH_SECTOR_BYTES];
    memcpy(journal_tail, flash_bytes + 57344, sizeof(journal_tail));

    require_directory_lock = false; /* boot */
    CHECK(asset_store_init() == ESP_OK);
    CHECK(asset_store_get()->count == 3);
    CHECK(asset_store_get()->slots[0].offset == offset);
    CHECK(memcmp(journal_tail, flash_bytes + 57344, sizeof(journal_tail)) == 0);

    require_directory_lock = true;
    CHECK(svc_assets_delete(1) == ESP_OK);
    CHECK(memcmp(journal_tail, flash_bytes + 57344, sizeof(journal_tail)) == 0);
    CHECK(svc_assets_erase_all() == ESP_OK);
    CHECK(asset_store_get()->count == 0);
    CHECK(asset_store_init() == ESP_ERR_NOT_FOUND);
}

static void test_legacy_tail(void)
{
    seed_directory();
    uint32_t legacy_offset = sizeof(flash_bytes) - FLASH_SECTOR_BYTES;
    memcpy(flash_bytes + 12, &legacy_offset, sizeof(legacy_offset));
    memset(flash_bytes + legacy_offset, 0xa5, FLASH_SECTOR_BYTES);
    CHECK(asset_store_init() == ESP_OK);
    CHECK(asset_store_get()->slots[0].offset == legacy_offset);
    uint32_t offset, limit;
    CHECK(asset_store_alloc(5 * FLASH_SECTOR_BYTES, &offset, &limit) == ESP_OK);
    CHECK(limit == 57344);
    CHECK(asset_store_commit(57344, 1, ASSET_KIND_IMAGE, "tail") == ESP_ERR_INVALID_ARG);
    CHECK(svc_assets_delete(1) == ESP_OK);
    CHECK(svc_assets_erase_all() == ESP_OK);
    for (uint32_t i = legacy_offset; i < sizeof(flash_bytes); ++i) {
        CHECK(flash_bytes[i] == 0xa5);
    }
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
    test_journal_recovery(sink);
    test_legacy_tail_with_matching_journal();
    test_legacy_tail();
    puts("PASS serialized asset delete/commit, stable selection, empty directory, failures and busy rejection");
    return 0;
}
