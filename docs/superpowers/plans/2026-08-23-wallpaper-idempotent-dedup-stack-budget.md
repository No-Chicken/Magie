# Wallpaper Idempotent Dedup and Stack Budget Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make static and animated Wallpaper commits idempotent, atomically merge historical duplicate content at boot, and remove the two 1,304-byte migration buffers from the Wallpaper worker task stack.

**Architecture:** Content identity is SHA256 plus byte length. Manifest normalization retains the lowest item ID and blob while copying title, subtitle, and media metadata from the highest matching item ID. Boot normalization publishes the merged manifest before namespace cleanup; future duplicate commits update the retained entry and discard staging without creating a new item. The migration buffers become fields of the single static `wallpaper_io_worker_t` owner so compiler inlining cannot add them to `worker_task`'s fixed stack frame.

**Tech Stack:** C11, ESP-IDF 5.5.4, FreeRTOS, SPIFFS, NVS, PowerShell architecture gates, MinGW host tests, Xtensa ESP32-S3 binutils.

## Global Constraints

- Keep branch `codex/integrate-main-dev-hybrid`; do not switch, merge, rebase, or push.
- Do not stage or alter the user's existing dirty files outside the paths named by each task.
- Do not erase the Wallpaper partition or NVS.
- Treat content as duplicate only when SHA256 and byte length are both equal.
- Preserve the lowest item ID and its blob; use title, subtitle, and media metadata from the highest matching item ID or newest upload.
- Delete duplicate blobs only after the merged manifest is durably written, read back, decoded, and committed.
- Keep the EEPA package format, GATT protocol, gallery first-frame cover, and preview loop player unchanged.
- Use TDD for every production behavior change: write the focused test, observe the expected failure, implement the minimum fix, and rerun the focused test.

---

### Task 1: Move legacy migration buffers into the single Worker owner

**Files:**
- Modify: `esp32/tests/architecture/wallpaper-ble-layering.test.ps1:216`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_io_worker.c:1710-1760,3451-3478`

**Interfaces:**
- Consumes: `WALLPAPER_MANIFEST_SERIALIZED_BYTES` and `eebadge_kv_migrate(...)`.
- Produces: `wallpaper_io_worker_t.legacy_migration_value` and `wallpaper_io_worker_t.legacy_migration_readback`, each exactly `WALLPAPER_MANIFEST_SERIALIZED_BYTES` bytes.

- [ ] **Step 1: Add a failing architecture assertion for Worker-owned migration scratch**

Append this check after the existing Worker contract token loop in `wallpaper-ble-layering.test.ps1`:

```powershell
foreach ($field in @(
        'legacy_migration_value',
        'legacy_migration_readback')) {
    if ($worker -notmatch (
            "uint8_t\s+$field\s*\[\s*" +
            'WALLPAPER_MANIFEST_SERIALIZED_BYTES\s*\]')) {
        throw "Wallpaper migration scratch is not Worker-owned: $field"
    }
}
$migrationBody = Get-CFunctionBody `
    -Text $worker -Name 'migrate_legacy_wallpaper_nvs'
if ($migrationBody -match (
        'uint8_t\s+(?:value|readback)\s*\[')) {
    throw 'Wallpaper migration scratch remains on the task stack'
}
foreach ($field in @(
        'worker->legacy_migration_value',
        'worker->legacy_migration_readback')) {
    if (-not $migrationBody.Contains($field)) {
        throw "Wallpaper migration does not use Worker scratch: $field"
    }
}
```

- [ ] **Step 2: Run the architecture gate and verify RED**

Run:

```powershell
pwsh -NoProfile -File esp32/tests/architecture/wallpaper-ble-layering.test.ps1
```

Expected: FAIL with `Wallpaper migration scratch is not Worker-owned: legacy_migration_value`.

- [ ] **Step 3: Add the two buffers to `wallpaper_io_worker_t` and use them**

Add these fields next to the persistence adapter fields:

```c
    uint8_t legacy_migration_value[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    uint8_t legacy_migration_readback[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
```

Replace the automatic arrays and migration call in `migrate_legacy_wallpaper_nvs` with:

```c
    const bool migrated = eebadge_kv_migrate(
        &legacy, keys, sizeof(keys) / sizeof(keys[0]),
        worker->legacy_migration_value,
        worker->legacy_migration_readback,
        sizeof(worker->legacy_migration_value));
```

- [ ] **Step 4: Run the architecture gate and focused Worker tests**

Run:

```powershell
pwsh -NoProfile -File esp32/tests/architecture/wallpaper-ble-layering.test.ps1
pwsh -NoProfile -File esp32/tests/architecture/wallpaper-capacity-worker.test.ps1
```

Expected: both commands print their `EEBADGE_*_OK` marker and exit 0.

- [ ] **Step 5: Commit the stack ownership change**

```powershell
git add -- `
  esp32/components/app/services/wallpaper/wallpaper_io_worker.c `
  esp32/tests/architecture/wallpaper-ble-layering.test.ps1
git diff --cached --check
git commit -m "fix(wallpaper): move migration scratch off worker stack"
```

---

### Task 2: Canonicalize historical duplicate manifest entries at boot

**Files:**
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.h:61-76`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.c:144-184`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c:812-869`
- Modify: `esp32/tests/host/wallpaper_repository_test.c:330-455,2520-2610`

**Interfaces:**
- Consumes: a semantically valid, item-ID-sorted `wallpaper_manifest_t`.
- Produces: `bool wallpaper_manifest_merge_content_duplicates(wallpaper_manifest_t *manifest)`, returning `true` only when at least one duplicate was removed or retained metadata changed.
- Produces: boot normalization that publishes a V2 manifest before cleanup whenever duplicates were merged.

- [ ] **Step 1: Add focused manifest and boot recovery tests**

Add this manifest helper and test fixture code to `wallpaper_repository_test.c`:

```c
static wallpaper_manifest_item_t duplicate_item(
    uint32_t item_id, const char *title, uint32_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES])
{
    wallpaper_manifest_item_t item = {
        .item_id = item_id,
        .byte_length = length,
        .media = {
            .kind = WALLPAPER_MEDIA_STATIC,
            .package_version = 0U,
            .frame_count = 1U,
            .duration_ticks = 0U,
        },
    };
    (void)snprintf(
        item.blob_key, sizeof(item.blob_key),
        "wp_%08lu.bin", (unsigned long)item_id);
    (void)snprintf(item.title, sizeof(item.title), "%s", title);
    memcpy(item.digest, digest, sizeof(item.digest));
    return item;
}

static void test_manifest_duplicate_merge_keeps_oldest_identity_and_latest_metadata(void)
{
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 4U;
    manifest.next_item_id = 4U;
    manifest.item_count = 3U;
    manifest.items[0] = duplicate_item(
        1U, "First", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    manifest.items[1] = duplicate_item(
        2U, "Different length", CANONICAL_BLOB_BYTES - 1U,
        k_one_canonical_digest);
    manifest.items[1].media = (wallpaper_repository_media_t){
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = 1U,
        .frame_count = 2U,
        .duration_ticks = 200U,
    };
    manifest.items[2] = duplicate_item(
        3U, "Latest", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    (void)snprintf(
        manifest.items[2].subtitle,
        sizeof(manifest.items[2].subtitle), "Newest metadata");

    assert(wallpaper_manifest_merge_content_duplicates(&manifest));
    assert(manifest.item_count == 2U);
    assert(manifest.items[0].item_id == 1U);
    assert(strcmp(manifest.items[0].title, "Latest") == 0);
    assert(strcmp(manifest.items[0].subtitle, "Newest metadata") == 0);
    assert(strcmp(manifest.items[0].blob_key, "wp_00000001.bin") == 0);
    assert(manifest.items[1].item_id == 2U);
    assert(!wallpaper_manifest_merge_content_duplicates(&manifest));
}
```

Add an end-to-end boot test which seeds two durable blobs and a two-entry manifest with the same digest and length, then asserts:

```c
static void test_boot_atomically_merges_duplicate_content(void)
{
    fixture_t fixture;
    fake_wallpaper_storage_init(&fixture.storage);
    assert(put_durable_zero_padded_blob(
        &fixture.storage, "wp_00000001.bin", "one"));
    assert(put_durable_zero_padded_blob(
        &fixture.storage, "wp_00000002.bin", "one"));
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 7U;
    manifest.next_item_id = 3U;
    manifest.item_count = 2U;
    manifest.items[0] = duplicate_item(
        1U, "Original", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    manifest.items[1] = duplicate_item(
        2U, "Latest", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    seed_manifest(&fixture.storage, 0U, &manifest);

    assert(try_open_fixture(&fixture, 3U));
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(custom_at(&fixture, 0U)->item_id == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Latest") == 0);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    assert(fixture.repository.manifest.generation == 8U);
}
```

Register both tests in `main()`; Task 2 adds one further fault test below, so its final reported case count will be 60.

- [ ] **Step 2: Run the repository test and verify RED**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_repository_test
esp32/.cache/host-tests/app-events/wallpaper_repository_test.exe
```

Expected: compile failure because `wallpaper_manifest_merge_content_duplicates` is not declared.

- [ ] **Step 3: Implement deterministic manifest merging**

Declare in `wallpaper_manifest.h`:

```c
bool wallpaper_manifest_merge_content_duplicates(
    wallpaper_manifest_t *manifest);
```

Implement in `wallpaper_manifest.c`:

```c
static bool same_content(
    const wallpaper_manifest_item_t *left,
    const wallpaper_manifest_item_t *right)
{
    return left->byte_length == right->byte_length &&
           memcmp(left->digest, right->digest,
                  sizeof(left->digest)) == 0;
}

bool wallpaper_manifest_merge_content_duplicates(
    wallpaper_manifest_t *manifest)
{
    if (!wallpaper_manifest_is_semantically_valid(manifest)) {
        return false;
    }
    bool changed = false;
    for (size_t keep = 0U; keep < manifest->item_count; ++keep) {
        size_t candidate = keep + 1U;
        while (candidate < manifest->item_count) {
            if (!same_content(
                    &manifest->items[keep],
                    &manifest->items[candidate])) {
                ++candidate;
                continue;
            }
            wallpaper_manifest_item_t latest =
                manifest->items[candidate];
            memcpy(
                manifest->items[keep].title, latest.title,
                sizeof(manifest->items[keep].title));
            memcpy(
                manifest->items[keep].subtitle, latest.subtitle,
                sizeof(manifest->items[keep].subtitle));
            manifest->items[keep].media = latest.media;
            memmove(
                &manifest->items[candidate],
                &manifest->items[candidate + 1U],
                (manifest->item_count - candidate - 1U) *
                    sizeof(manifest->items[0]));
            manifest->item_count--;
            memset(
                &manifest->items[manifest->item_count], 0,
                sizeof(manifest->items[0]));
            changed = true;
        }
    }
    return changed;
}
```

- [ ] **Step 4: Integrate atomic boot normalization and add fault tests**

In `wallpaper_repository_open`, call the helper after capturing `durable_manifest` and before capacity downshift:

```c
    const bool duplicates_merged =
        wallpaper_manifest_merge_content_duplicates(
            &repository->manifest);
    bool normalization_needed = duplicates_merged;
```

Replace the publish and cleanup selection with:

```c
    const bool publish_normalization =
        normalization_needed && (!manifest_is_v1 || duplicates_merged);
    if (publish_normalization) {
        if (repository->manifest.generation == UINT64_MAX) {
            return false;
        }
        repository->manifest.generation++;
        if (!publish_manifest(repository, &repository->manifest)) {
            return false;
        }
    }
    const bool preserve_v1_durable =
        manifest_is_v1 && normalization_needed && !duplicates_merged;
    const wallpaper_manifest_t *cleanup_references =
        preserve_v1_durable ? &durable_manifest : &repository->manifest;
```

Add a helper that seeds the same durable duplicate pair for each fault fixture:

```c
static void seed_duplicate_static_pair(fixture_t *fixture)
{
    fake_wallpaper_storage_init(&fixture->storage);
    assert(put_durable_zero_padded_blob(
        &fixture->storage, "wp_00000001.bin", "one"));
    assert(put_durable_zero_padded_blob(
        &fixture->storage, "wp_00000002.bin", "one"));
    wallpaper_manifest_t manifest;
    wallpaper_manifest_initialize(&manifest);
    manifest.generation = 7U;
    manifest.next_item_id = 3U;
    manifest.item_count = 2U;
    manifest.items[0] = duplicate_item(
        1U, "Original", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    manifest.items[1] = duplicate_item(
        2U, "Latest", CANONICAL_BLOB_BYTES, k_one_canonical_digest);
    seed_manifest(&fixture->storage, 0U, &manifest);
}

static void test_boot_duplicate_merge_is_power_loss_safe(void)
{
    fixture_t before_publish;
    seed_duplicate_static_pair(&before_publish);
    fake_wallpaper_storage_fail_once(
        &before_publish.storage, FAKE_WALLPAPER_FAIL_MANIFEST_WRITE);
    assert(!try_open_fixture(&before_publish, 3U));
    assert(fake_wallpaper_storage_blob_exists(
        &before_publish.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &before_publish.storage, "wp_00000002.bin"));

    fixture_t after_publish;
    seed_duplicate_static_pair(&after_publish);
    fake_wallpaper_storage_fail_once(
        &after_publish.storage, FAKE_WALLPAPER_FAIL_EVICTED_DELETE);
    assert(!try_open_fixture(&after_publish, 3U));
    assert(fake_wallpaper_storage_blob_exists(
        &after_publish.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &after_publish.storage, "wp_00000002.bin"));
    reboot_fixture(&after_publish, 3U);
    assert(wallpaper_repository_custom_count(
               &after_publish.repository) == 1U);
    assert(custom_at(&after_publish, 0U)->item_id == 1U);
    assert(!fake_wallpaper_storage_blob_exists(
        &after_publish.storage, "wp_00000002.bin"));
}
```

Register `test_boot_duplicate_merge_is_power_loss_safe()` in `main()` and include it in the Task 2 case-count increment.

- [ ] **Step 5: Run focused repository tests and commit**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_repository_test
esp32/.cache/host-tests/app-events/wallpaper_repository_test.exe
```

Expected: `WALLPAPER_REPOSITORY_TESTS_OK cases=60` and exit 0.

Commit:

```powershell
git add -- `
  esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.h `
  esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.c `
  esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c `
  esp32/tests/host/wallpaper_repository_test.c
git diff --cached --check
git commit -m "fix(wallpaper): merge duplicate content at boot"
```

---

### Task 3: Make verified staging commits idempotent

**Files:**
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c:872-1010`
- Modify: `esp32/tests/host/wallpaper_repository_test.c:2040-2165,2520-2615`

**Interfaces:**
- Consumes: verified staging blob, title, SHA256, byte length, and validated `wallpaper_repository_media_t`.
- Produces: duplicate COMMIT success with the retained existing item ID and unchanged repository count.
- Produces: latest title and media metadata on the retained item after durable manifest publication.

- [ ] **Step 1: Add failing static and animation idempotency tests**

Add these focused tests to `wallpaper_repository_test.c`:

```c
static void test_verified_static_reupload_is_idempotent(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    uint32_t first_id = 0U;
    uint32_t repeated_id = 0U;
    assert(add(&fixture, "Original", "one", k_one_digest, &first_id));
    assert(add(&fixture, "Renamed", "one", k_one_digest, &repeated_id));
    assert(first_id == 1U);
    assert(repeated_id == first_id);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 1U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Renamed") == 0);
    assert(fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000001.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, "wp_00000002.bin"));
    assert(!fake_wallpaper_storage_blob_exists(
        &fixture.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
}

static void test_verified_animation_reupload_is_idempotent_by_length_and_digest(void)
{
    fixture_t fixture;
    open_fixture(&fixture, 3U);
    const uint32_t first = commit_large_animation(&fixture, "Pulse", 104U);
    const uint32_t repeated =
        commit_large_animation(&fixture, "Pulse renamed", 104U);
    const uint32_t different_length =
        commit_large_animation(&fixture, "Longer", 105U);
    assert(first == 1U);
    assert(repeated == first);
    assert(different_length == 2U);
    assert(wallpaper_repository_custom_count(&fixture.repository) == 2U);
    assert(strcmp(custom_at(&fixture, 0U)->title, "Pulse renamed") == 0);
}
```

Register both tests in `main()`; Task 3 adds one further failure test below, so its final reported case count will be 63.

- [ ] **Step 2: Run the repository test and verify RED**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_repository_test
esp32/.cache/host-tests/app-events/wallpaper_repository_test.exe
```

Expected: assertion failure because the repeated commit returns item ID 2 and repository count becomes 2.

- [ ] **Step 3: Add existing-content lookup and duplicate staging commit**

Add to `wallpaper_repository.c`:

```c
static size_t find_content_index(
    const wallpaper_repository_t *repository, size_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES])
{
    for (size_t index = 0U;
         index < repository->manifest.item_count; ++index) {
        const wallpaper_manifest_item_t *item =
            &repository->manifest.items[index];
        if (item->byte_length == length &&
            memcmp(item->digest, digest, sizeof(item->digest)) == 0) {
            return index;
        }
    }
    return SIZE_MAX;
}

static bool commit_duplicate_staging(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t title_length,
    const wallpaper_repository_media_t *media, size_t index,
    uint32_t *item_id)
{
    wallpaper_manifest_t proposed = repository->manifest;
    wallpaper_manifest_item_t *entry = &proposed.items[index];
    const bool metadata_changed =
        strcmp(entry->title, title) != 0 ||
        entry->subtitle[0] != '\0' ||
        memcmp(&entry->media, media, sizeof(*media)) != 0;
    if (metadata_changed) {
        memset(entry->title, 0, sizeof(entry->title));
        memcpy(entry->title, title, title_length + 1U);
        memset(entry->subtitle, 0, sizeof(entry->subtitle));
        if (proposed.generation == UINT64_MAX) {
            return false;
        }
        proposed.generation++;
        if (!publish_manifest(repository, &proposed)) {
            return false;
        }
        repository->manifest = proposed;
        publish_committed_entries(repository, entry->item_id);
        advance_catalog_revision(repository);
    }
    if (!eebadge_blob_remove(&repository->blobs, staging_key)) {
        return false;
    }
    *item_id = repository->manifest.items[index].item_id;
    if (repository->reservation_active &&
        !wallpaper_repository_release_reservation(repository)) {
        return false;
    }
    return true;
}
```

At the start of `commit_verified_staging`, after staging key validation and before `eebadge_blob_adopt`, add:

```c
    const size_t existing =
        find_content_index(repository, length, digest);
    if (existing != SIZE_MAX) {
        return commit_duplicate_staging(
            repository, staging_key, title, title_length,
            media, existing, item_id);
    }
```

- [ ] **Step 4: Add publish and staging-delete fault assertions**

Add this complete failure test, register it in `main()`, and set the final repository case count to 63:

```c
static void test_duplicate_commit_failures_preserve_retained_content(void)
{
    fixture_t publish_failure;
    open_fixture(&publish_failure, 3U);
    uint32_t item_id = 0U;
    assert(add(
        &publish_failure, "Original", "one", k_one_digest, &item_id));
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &publish_failure.storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        (const uint8_t *)"one", 3U, CANONICAL_BLOB_BYTES));
    const eebadge_blob_store_t publish_blobs =
        fake_wallpaper_blob_store(&publish_failure.storage);
    assert(eebadge_blob_sync(
        &publish_blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    fake_wallpaper_storage_fail_once(
        &publish_failure.storage, FAKE_WALLPAPER_FAIL_MANIFEST_WRITE);
    assert(!wallpaper_repository_commit_verified_staging(
        &publish_failure.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Renamed", CANONICAL_BLOB_BYTES,
        k_one_canonical_digest, &item_id));
    assert(wallpaper_repository_custom_count(
               &publish_failure.repository) == 1U);
    assert(strcmp(custom_at(&publish_failure, 0U)->title, "Original") == 0);
    assert(fake_wallpaper_storage_blob_exists(
        &publish_failure.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &publish_failure.storage, WALLPAPER_REPOSITORY_STAGING_KEY));

    fixture_t remove_failure;
    open_fixture(&remove_failure, 3U);
    assert(add(
        &remove_failure, "Original", "one", k_one_digest, &item_id));
    assert(fake_wallpaper_storage_stage_zero_padded_blob(
        &remove_failure.storage, WALLPAPER_REPOSITORY_STAGING_KEY,
        (const uint8_t *)"one", 3U, CANONICAL_BLOB_BYTES));
    const eebadge_blob_store_t remove_blobs =
        fake_wallpaper_blob_store(&remove_failure.storage);
    assert(eebadge_blob_sync(
        &remove_blobs, WALLPAPER_REPOSITORY_STAGING_KEY));
    fake_wallpaper_storage_fail_once(
        &remove_failure.storage, FAKE_WALLPAPER_FAIL_EVICTED_DELETE);
    assert(!wallpaper_repository_commit_verified_staging(
        &remove_failure.repository, WALLPAPER_REPOSITORY_STAGING_KEY,
        "Renamed", CANONICAL_BLOB_BYTES,
        k_one_canonical_digest, &item_id));
    assert(wallpaper_repository_custom_count(
               &remove_failure.repository) == 1U);
    assert(strcmp(custom_at(&remove_failure, 0U)->title, "Renamed") == 0);
    assert(fake_wallpaper_storage_blob_exists(
        &remove_failure.storage, "wp_00000001.bin"));
    assert(fake_wallpaper_storage_blob_exists(
        &remove_failure.storage, WALLPAPER_REPOSITORY_STAGING_KEY));
}
```

- [ ] **Step 5: Run repository and transfer host tests**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target `
  wallpaper_repository_test wallpaper_transfer_service_test
esp32/.cache/host-tests/app-events/wallpaper_repository_test.exe
esp32/.cache/host-tests/app-events/wallpaper_transfer_service_test.exe
```

Expected:

```text
WALLPAPER_REPOSITORY_TESTS_OK cases=63
WALLPAPER_TRANSFER_SERVICE_TESTS_OK
```

- [ ] **Step 6: Commit the idempotent COMMIT behavior**

```powershell
git add -- `
  esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c `
  esp32/tests/host/wallpaper_repository_test.c
git diff --cached --check
git commit -m "fix(wallpaper): make verified commits idempotent"
```

---

### Task 4: Verify production stack frames, complete suites, and device behavior

**Files:**
- Verify: `esp32/build-v1/eebadge.elf`
- Verify: `esp32/build-v1/eebadge.bin`
- Verify: `esp32/artifacts/build-manifest-v1.json`

**Interfaces:**
- Consumes: the completed repository and Worker changes from Tasks 1–3.
- Produces: exact ELF frame evidence, complete automated test evidence, final firmware hashes, and non-erasing COM4 runtime evidence.

- [ ] **Step 1: Run focused Host and Architecture suites**

Run:

```powershell
pwsh -NoProfile -File esp32/tests/host/app-events-host.test.ps1
pwsh -NoProfile -File esp32/tests/architecture/wallpaper-ble-layering.test.ps1
pwsh -NoProfile -File esp32/tests/architecture/wallpaper-capacity-worker.test.ps1
```

Expected: every command exits 0; Host output includes repository cases 63 and all Wallpaper transfer/player markers.

- [ ] **Step 2: Run the complete test suite with Windows PowerShell 5.1**

Run:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass `
  -File esp32/tests/run-tests.ps1 -Suite all
```

Expected: `EEBADGE_TESTS_OK suite=all count=34 failures=0`. Windows PowerShell 5.1 is required because `source-integrity.test.ps1` checks the WinRT uploader type surface.

- [ ] **Step 3: Build the production V1 image**

Run:

```powershell
Set-Location esp32
.\tools\build.ps1 -Board eebadge_v1
Set-Location ..
```

Expected: `EEBADGE_BUILD_OK board=eebadge_v1` with an application size below the 8 MiB partition.

- [ ] **Step 4: Inspect exact Xtensa stack frames**

Run:

```powershell
$toolBin = Join-Path $PWD `
  'esp32/.toolchain/espressif/tools/xtensa-esp-elf/esp-14.2.0_20260121/xtensa-esp-elf/bin'
$elf = Join-Path $PWD 'esp32/build-v1/eebadge.elf'
foreach ($name in @(
    'worker_task',
    'commit_verified_staging',
    'publish_manifest',
    'wallpaper_manifest_decode')) {
    & (Join-Path $toolBin 'xtensa-esp32s3-elf-objdump.exe') `
      -d "--disassemble=$name" $elf |
      Select-String -Pattern '<.*>:|entry\s+a1' |
      Select-Object -First 2
}
```

Expected: `worker_task` frame decreases by approximately 2,608 B from the previous `0xbf0` frame. Sum the exact nested COMMIT frames and record at least 2 KiB remaining below `WALLPAPER_IO_WORKER_STACK_BYTES == 12288U`; if the margin is smaller, stop before flashing and move manifest publish/codec scratch out of the task stack.

- [ ] **Step 5: Flash COM4 without erasing storage**

Run:

```powershell
Set-Location esp32
.\tools\flash.ps1 -Board eebadge_v1 -Port COM4
Set-Location ..
```

Expected: `EEBADGE_FLASH_OK board=eebadge_v1 port=COM4`. Do not call erase-flash, NVS erase, factory reset, or partition formatting commands.

- [ ] **Step 6: Observe boot dedup and stable animation playback**

Open COM4 at 115200 with DTR and RTS disabled for at least 60 seconds. Record:

```text
panic_markers=0
assert_markers=0
unexpected_reboots=0
```

Verify on device that historical duplicate cards collapse to one retained card, the retained title is the newest title, gallery shows the EEPA first-frame cover, and preview loops through all animation frames. Re-upload the same package once and verify repository/card count remains unchanged and COMMITTED reports the retained item ID.

- [ ] **Step 7: Record final state without pushing**

Run:

```powershell
git branch --show-current
git status --short
git log -8 --oneline
Get-FileHash -Algorithm SHA256 esp32/build-v1/eebadge.bin
Get-FileHash -Algorithm SHA256 esp32/build-v1/eebadge.elf
```

Expected: branch remains `codex/integrate-main-dev-hybrid`; only the user's pre-existing dirty paths remain; no push, merge, rebase, storage erase, or factory reset has occurred.
