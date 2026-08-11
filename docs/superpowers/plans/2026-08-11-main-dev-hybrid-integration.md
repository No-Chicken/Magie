# main / landin-dev Hybrid Integration Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在 `origin/main@4607e3a` 基础上恢复 dev 业务能力，形成同时支持 V1/S3、统一主页/launcher/壁纸、动态容量、动画传输与安全 rebind 的可验证固件。

**Architecture:** 以 main 的 LVGL 9.5、V1 BSP、home/sheet 和 svc 为外壳，以 dev 的 typed events、应用 runtime、存储和测试为业务核心。先反向应用删除功能的 revert 并人工合成公共接口，再按动态壁纸和 rebind 两个固定提交边界合入增量，最后让 home 通过统一 catalog 消费三类壁纸，并把 launcher 接到 home 底部手势。

**Tech Stack:** ESP-IDF 5.5.4、ESP32-S3、LVGL 9.5.0、NimBLE、SPIFFS、NVS、PowerShell architecture tests、CMake host tests。

**Design doc:** [2026-08-11-main-dev-hybrid-integration-design.md](../specs/2026-08-11-main-dev-hybrid-integration-design.md)

## Global Constraints

- 固定基线：`origin/main@4607e3aed1e18c39fee147a89a2b85a9c7550782`。
- 固定功能终点：animated `0f5b59bfd6de6051604ea00d82417166ebcd0aed`，rebind `0256c02b292109ae31419ad97f32296f7e45a74a`。
- 仅在 `C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev` 的 `codex/integrate-main-dev-hybrid` 上写入；不得修改原工作树。
- V1 为默认板：16 MB flash、CST820；S3 为可选板：32 MB flash、CST9217。
- LVGL 固定 `9.5.*`；公共配置继续启用 NimBLE、SPIFFS、PSRAM 和 dev 应用。
- `app_main` 是唯一调用 `nvs_flash_init()` 的位置；任何错误路径都不得调用全局 `nvs_flash_erase()`。
- 单个动画包最大 `5242880` 字节，最多 120 帧；容量和剩余可接收字节来自运行时存储几何。
- home 是根页面；顶部下拉 settings sheet，底部上滑 launcher，左右切换统一壁纸。
- UI 不直接访问 BLE、SPIFFS、NVS、板卡私有头或业务 task；只使用 `app_events`、`svc` 和 controller/model 接口。
- 每个任务先运行定向失败测试，再写最小改动，再运行定向测试；每个检查点必须独立提交。
- 自动测试成功不替代两块实体板的最终验证。

## File/Module Map

| 单元 | 责任 | 主要文件 |
|---|---|---|
| boot owner | 初始化 NVS、BSP、storage、svc、events、UI、app | `esp32/main/main.c` |
| board profiles | 板型选择、能力、引脚、条件驱动 | `esp32/components/bsp_eebadge/Kconfig`、`boards/*/board.h`、`board_select.h`、`CMakeLists.txt` |
| BSP facade | 两板一致的 display/touch/memory/wallpaper API | `esp32/components/bsp_eebadge/bsp_eebadge.c`、`include/bsp_eebadge.h` |
| persistence adapters | SPIFFS blob store、独立 NVS namespace、空间几何 | `esp32/components/eebadge_storage/*` |
| wallpaper repository | manifest、catalog、reservation、动态容量 | `esp32/components/app/providers/storage/wallpaper/*` |
| wallpaper runtime | transfer、animation、rebind、UI state | `esp32/components/app/services/wallpaper/*`、`tasks/task_wallpaper.*` |
| typed event bus | command/state/notification envelope | `esp32/components/app_events/*` |
| UI shell | page manager、home、sheet、launcher、gesture routing | `esp32/components/ui/common/*`、`pages/*`、`ui.c` |
| verification | host、architecture、BSP、porting、workflow gates | `esp32/tests/*` |

---

### Task 1: Restore the dev feature foundation on main

**Files:**
- Restore/merge: all paths changed by `9154b53`
- Resolve: `esp32/README.md`
- Resolve/delete: `esp32/components/app/tasks/task_demo.c`
- Resolve/delete: `esp32/components/app/tasks/task_demo.h`
- Resolve: `esp32/components/app_events/include/app_events.h`
- Resolve: `esp32/components/bsp_eebadge/CMakeLists.txt`
- Resolve: `esp32/components/bsp_eebadge/Kconfig`
- Restore: `esp32/components/bsp_eebadge/boards/eebadge_s3/board.h`
- Resolve: `esp32/components/bsp_eebadge/bsp_eebadge.c`
- Resolve: `esp32/components/bsp_eebadge/include/bsp_eebadge.h`
- Restore: `esp32/components/esp_lcd_touch_cst9217/*`
- Resolve: `esp32/components/ui/CMakeLists.txt`
- Resolve: `esp32/components/ui/Kconfig`
- Resolve: `esp32/components/ui/common/lv_lib_pm.c`
- Resolve: `esp32/components/ui/common/lv_lib_pm.h`
- Resolve: `esp32/components/ui/pages/ui_page_startup.c`
- Resolve: `esp32/components/ui/ui.c`
- Resolve: `esp32/sdkconfig.defaults.esp32s3`

**Interfaces:**
- Consumes: main home/sheet/svc/V1 implementation and the inverse patch of `9154b53`.
- Produces: one conflict-free tree containing dev applications/tests plus main functionality, while still using LVGL 9.5.

- [ ] **Step 1: Prove the fixed inputs and clean tree**

Run:

```powershell
git status --porcelain
git rev-parse origin/main origin/landin-dev feature/animated-wallpaper feature/wallpaper-rebind
```

Expected: status is empty and hashes equal the values in Global Constraints.

- [ ] **Step 2: Apply the inverse revert without committing**

Run:

```powershell
git revert --no-commit 9154b53
git diff --name-only --diff-filter=U
```

Expected: exactly the 17 conflict paths listed in the design document; no unrelated unmerged path.

- [ ] **Step 3: Resolve the semantic conflicts**

Use these exact decisions:

```text
task_demo.c/.h                         delete; dev app runtime replaces the demo
eebadge_s3/board.h + CST9217 component restore complete dev implementation
Kconfig / board_select                 main V1 default + V1 capabilities + dev S3 capabilities
BSP facade/implementation              main V1/selftest/LVGL9.5 + dev mask/memory/wallpaper/diagnostics
app_events                             dev typed API; model battery/settings as typed state/notification
page manager                           main four-field descriptor/notify/pending-destroy; app lifecycle moves to registry observer
startup                                navigate to "home"
ui.c                                   register home, launcher, settings, and all dev applications
sdkconfig                              retain main V1 defaults and dev BLE/custom-memory requirements for later board split
```

Do not copy an entire side for any other conflict. Restore the complete CST9217 directory, including `CMakeLists.txt`, public headers, component manifest and license.

- [ ] **Step 4: Run structural conflict gates**

Run:

```powershell
$u = git diff --name-only --diff-filter=U
if ($u) { throw "unmerged paths: $u" }
$m = rg -n '^(<<<<<<<|=======|>>>>>>>)' esp32 docs
if ($LASTEXITCODE -eq 0) { throw "conflict markers remain: $m" }
git diff --check
```

Expected: no unmerged path, no conflict marker, no whitespace error.

- [ ] **Step 5: Run the restored fast test suite**

Run:

```powershell
pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite architecture
pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite host
```

Expected: restored test harness runs. Failures caused by known LVGL 9.5/V1 integration are recorded and fixed inside this task; no test is deleted or skipped to turn red into green.

- [ ] **Step 6: Commit checkpoint I1**

```powershell
git add -A
git diff --cached --check
git commit -m "merge: restore dev features on main framework"
```

---

### Task 2: Make V1 and S3 first-class build profiles

**Files:**
- Modify: `esp32/components/bsp_eebadge/Kconfig`
- Modify: `esp32/components/bsp_eebadge/boards/board_select.h`
- Modify: `esp32/components/bsp_eebadge/boards/eebadge_v1/board.h`
- Modify: `esp32/components/bsp_eebadge/boards/eebadge_s3/board.h`
- Modify: `esp32/components/bsp_eebadge/CMakeLists.txt`
- Modify: `esp32/components/bsp_eebadge/bsp_eebadge.c`
- Modify: `esp32/components/bsp_eebadge/include/bsp_eebadge.h`
- Create: `esp32/sdkconfig.defaults.eebadge_v1`
- Create: `esp32/sdkconfig.defaults.eebadge_s3`
- Create: `esp32/tools/build.ps1`
- Modify: `esp32/CMakeLists.txt`
- Modify: `esp32/sdkconfig.defaults`
- Modify: `esp32/sdkconfig.defaults.esp32s3`
- Modify: `esp32/tests/bsp/bsp-contract.test.ps1`
- Modify: `esp32/tests/workflow/build-contract.test.ps1`

**Interfaces:**
- Consumes: `CONFIG_EEBADGE_BOARD_EEBADGE_V1`, `CONFIG_EEBADGE_BOARD_EEBADGE_S3` and capability flags.
- Produces: identical `bsp_eebadge.h` API for either profile and two reproducible build commands.

- [ ] **Step 1: Add failing profile contract checks**

Add assertions that require:

```powershell
Assert-Contains $kconfig 'default EEBADGE_BOARD_EEBADGE_V1'
Assert-Contains $kconfig 'select EEBADGE_TOUCH_CST820'
Assert-Contains $kconfig 'select EEBADGE_TOUCH_CST9217'
Assert-Contains $cmake 'if(CONFIG_EEBADGE_TOUCH_CST9217)'
Assert-Contains $cmake 'if(CONFIG_EEBADGE_TOUCH_CST820)'
Assert-Contains $v1Defaults 'CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y'
Assert-Contains $v1Defaults 'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/partitions_16mb.csv"'
Assert-Contains $s3Defaults 'CONFIG_ESPTOOLPY_FLASHSIZE_32MB=y'
Assert-Contains $s3Defaults 'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/partitions_32mb.csv"'
```

Run: `pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite bsp`
Expected: FAIL because profile files/contracts are not complete.

- [ ] **Step 2: Implement capability-selected drivers and defaults**

Keep the Kconfig choice and board selector equivalent to:

```c
#if defined(CONFIG_EEBADGE_BOARD_EEBADGE_S3)
#include "eebadge_s3/board.h"
#elif defined(CONFIG_EEBADGE_BOARD_EEBADGE_V1)
#include "eebadge_v1/board.h"
#else
#include "eebadge_v1/board.h"
#endif
```

In CMake, append the registry component `esp_lcd_touch_cst816s` only for `CONFIG_EEBADGE_TOUCH_CST820` and the local component `esp_lcd_touch_cst9217` only for `CONFIG_EEBADGE_TOUCH_CST9217`. Preserve the display-mask, LVGL-memory, static-wallpaper and animation BSP source files restored in Task 1.

`tools/build.ps1 -Board eebadge_v1|eebadge_s3` must select one overlay, one generated sdkconfig path and one build directory. Add a configure-time fatal check for the board/flash/partition triples `V1+16MB+partitions_16mb.csv` and `S3+32MB+partitions_32mb.csv`; stale or mixed sdkconfig input must fail rather than silently build the wrong image.

Move display-buffer policy into both board profiles. For the unified animation/blur path, set `BOARD_LCD_BUFFER_HEIGHT=466`, `BOARD_LCD_BUFFER_COUNT=2`, `BOARD_LCD_SPI_TRANSFER_ROWS=8`, `BOARD_LCD_TRANS_QUEUE_DEPTH=2` and `BOARD_LVGL_TASK_STACK_BYTES=16384` on both boards; allocate the two 466x466 RGB565 draw buffers from PSRAM and reserve 65536 internal bytes for queued DMA/control work. Keep touch orientation profile-specific.

- [ ] **Step 3: Run BSP contracts**

Run: `pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite bsp`
Expected: PASS.

- [ ] **Step 4: Clean-build both board configurations**

Run from `esp32` after dot-sourcing the local IDF 5.5.4 `export.ps1` with UTF-8 environment:

```powershell
$env:PYTHONUTF8='1'
$env:PYTHONIOENCODING='utf-8'
$env:IDF_TOOLS_PATH='C:\Users\landin\Desktop\kingham\EEBadge-fw\esp32\.toolchain\espressif'
. 'C:\Users\landin\Desktop\kingham\EEBadge-fw\esp32\.toolchain\esp-idf-v5.5.4\export.ps1'
idf.py -B build-v1 -D SDKCONFIG=sdkconfig.v1 -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.esp32s3;sdkconfig.defaults.eebadge_v1' build
idf.py -B build-s3 -D SDKCONFIG=sdkconfig.s3 -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.esp32s3;sdkconfig.defaults.eebadge_s3' build
```

Expected: both produce `eebadge.bin`; V1 selects 16 MB/CST820 and S3 selects 32 MB/CST9217.

- [ ] **Step 5: Commit checkpoint I2a**

```powershell
git add esp32/components/bsp_eebadge esp32/components/esp_lcd_touch_cst9217 esp32/sdkconfig.defaults* esp32/tests/bsp esp32/tests/workflow
git diff --cached --check
git commit -m "feat(bsp): support V1 and S3 board profiles"
```

---

### Task 3: Centralize NVS and storage initialization

**Files:**
- Modify: `esp32/main/main.c`
- Modify: `esp32/components/svc/svc_settings.c`
- Modify: `esp32/components/svc/include/svc_settings.h`
- Modify: `esp32/components/bsp_eebadge/bsp_selftest.c`
- Modify: `esp32/components/app/app.c`
- Modify: `esp32/components/app/include/app.h`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_io_worker.c`
- Modify: `esp32/components/eebadge_storage/storage_nvs.c`
- Modify: `esp32/components/eebadge_storage/include/eebadge/storage.h`
- Modify: `esp32/tests/host/storage_adapter_test.c`
- Create: `esp32/tests/architecture/nvs-ownership.test.ps1`
- Modify: `esp32/tests/run-tests.ps1`

**Interfaces:**
- Produces: `app_main` as the sole direct owner of `nvs_flash_init()`; components only call `eebadge_nvs_open(context, namespace)` after successful runtime init.
- Produces: `void app_set_persistence_available(bool available)` and `void svc_set_persistence_available(bool available)` before `app_start()` / `svc_init()`.
- Produces: independent namespaces `svc_settings`, `wp_repo`, `wp_auth`, NimBLE's library-owned namespace, and `app_state`; owner and rebind journal share `wp_auth` because their keys form one transaction.

- [ ] **Step 1: Add failing ownership and fail-closed tests**

The architecture test must enumerate C sources and enforce:

```powershell
$owners = rg -l 'nvs_flash_init\s*\(' esp32/main esp32/components
if (@($owners).Count -ne 1 -or $owners -notmatch 'esp32[\\/]main[\\/]main.c') {
    throw "nvs_flash_init must have exactly one owner: main.c"
}
if (rg -n 'nvs_flash_erase\s*\(' esp32/main esp32/components) {
    throw 'global NVS erase is forbidden'
}
```

Add host assertions that `probe()` distinguishes `PRESENT`, `ABSENT`, and `ERROR`, and that read errors are not converted to empty/default security state.

Run: `pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite architecture`
Expected: FAIL on duplicate initialization and/or erase paths.

- [ ] **Step 2: Add one boot-owned initialization result**

Use this boot shape in `main.c`:

```c
static esp_err_t init_persistence(void)
{
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS init failed: %s; preserving partition",
                 esp_err_to_name(err));
    }
    return err;
}

void app_main(void)
{
    const esp_err_t persistence_status = init_persistence();
    app_set_persistence_available(persistence_status == ESP_OK);
    svc_set_persistence_available(persistence_status == ESP_OK);
    /* then BSP, events, svc, UI, and app in the documented order */
}
```

Remove duplicate initialization/erase logic from `svc_settings.c`, `bsp_selftest.c` and `wallpaper_io_worker.c`. `svc` falls back to RAM defaults when unavailable. Wallpaper owner/rebind receives an explicit unavailable store and fails closed; it must not manufacture an unowned state after an I/O error. Migrate the old `wallpaper` namespace once: write/readback/commit `wp_repo` and `wp_auth` before deleting old keys; migration failure leaves the old domain intact and fails closed.

- [ ] **Step 3: Run storage and ownership tests**

Run:

```powershell
pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite host
pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite architecture
```

Expected: PASS for storage adapter and NVS ownership checks.

- [ ] **Step 4: Build both boards and commit I2b**

Run the two Task 2 build commands. Expected: PASS.

```powershell
git add esp32/main esp32/components/svc esp32/components/app esp32/components/eebadge_storage esp32/tests
git diff --cached --check
git commit -m "refactor(storage): centralize persistent initialization"
```

---

### Task 4: Merge the animated-wallpaper history

**Files:**
- Merge source: `feature/animated-wallpaper@0f5b59b`
- Resolve only paths reported by Git; preserve Task 2-3 APIs.
- Create when the merged image exceeds 4 MiB: `esp32/partitions/partitions_32mb_v2.csv`
- Modify when the merged image exceeds 4 MiB: `esp32/sdkconfig.defaults.eebadge_s3`
- Modify: `esp32/cmake/eebadge_profile.cmake`
- Modify: `esp32/tests/workflow/profile-validation.test.ps1`

**Interfaces:**
- Consumes: dual-board/NVS foundation and dev static wallpaper pipeline.
- Produces: EEPA bounded decoder/player, transfer v2, mixed-media manifest and animation BSP interface.

- [ ] **Step 1: Record pre-merge green evidence**

Run host + architecture suites and both builds. Expected: PASS.

- [ ] **Step 2: Merge the fixed branch tip**

```powershell
git merge --no-ff --no-commit 0f5b59bfd6de6051604ea00d82417166ebcd0aed
```

Resolve reported conflicts by retaining Task 2 dual-board CMake, Task 3 centralized NVS ownership, and all animated media validation.

The S3 baseline has only `0x23d0` bytes left in its legacy 4 MiB app slot, so measure the merged image before accepting the build. If it no longer fits, add a versioned 32 MiB layout instead of silently editing the legacy CSV:

```csv
# EEBadge S3 32 MB v2 layout; upgrading requires a full-device reflash.
# Name,   Type, SubType, Offset,   Size, Flags
nvs,      data, nvs,     0x9000,   0x6000,
phy_init, data, phy,     0xf000,   0x1000,
factory,  app,  factory, 0x10000,  8M,
storage,  data, spiffs,  ,         23M,
```

Point only the S3 overlay/profile validator at `partitions_32mb_v2.csv`; retain `partitions_32mb.csv` for legacy recovery. Add executable profile tests and record that changing from the legacy table requires full-chip reflash/data migration.

- [ ] **Step 3: Run animation-specific gates**

```powershell
pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite host
pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite architecture
pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite porting
```

Expected: EEPA package/player, transfer-v2 GATT, conformance, source integrity and existing tests PASS.

- [ ] **Step 4: Build both boards and commit I3a**

Run both Task 2 builds. Expected: PASS.

```powershell
git add -A
git diff --cached --check
git commit -m "merge: integrate animated wallpaper support"
```

---

### Task 5: Replace fixed wallpaper slots with runtime capacity

**Files:**
- Modify: `esp32/components/eebadge_storage/include/eebadge/storage.h`
- Modify: `esp32/components/eebadge_storage/storage_spiffs.c`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.h`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_protocol.h`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_protocol.c`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_transfer_service.c`
- Modify: `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.h`
- Modify: `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.c`
- Modify: `esp32/tests/host/fakes/fake_wallpaper_storage.*`
- Modify: `esp32/tests/host/wallpaper_repository_test.c`
- Modify: `esp32/tests/host/wallpaper_transfer_service_test.c`

**Interfaces:**
- Consumes: Task 4's mixed-media manifest, transfer v2 and `WALLPAPER_REPOSITORY_ANIMATION_MAX_BYTES`.
- Produces: `bool eebadge_blob_space(const eebadge_blob_store_t *, eebadge_blob_space_t *)`.
- Produces: `wallpaper_repository_space_t wallpaper_repository_space(const wallpaper_repository_t *, uint32_t protected_item_id)`.
- Produces: an optional encrypted/MITM `Storage Info` GATT Read+Notify characteristic; existing v1/v2 Status and Capabilities frames remain byte-for-byte unchanged.
- Maximum accepted object remains `WALLPAPER_REPOSITORY_ANIMATION_MAX_BYTES` (`5242880`).

- [ ] **Step 1: Add failing capacity/reservation tests**

Define and exercise these types:

```c
typedef struct {
    uint64_t total_bytes;
    uint64_t used_bytes;
} eebadge_blob_space_t;

typedef struct {
    uint64_t total_bytes;
    uint64_t used_bytes;
    uint64_t free_bytes;
    uint64_t reclaimable_bytes;
    uint64_t max_acceptable_bytes;
    uint64_t generation;
    uint16_t item_count;
    uint16_t item_limit;
} wallpaper_repository_space_t;
```

Tests must cover the production 7 MiB V1 and 23 MiB S3 v2 stores, staging reservation, abort release, commit accounting, full manifest, protected current item, minimal FIFO victim selection and the 5 MiB single-object cap. Cover `free == length + 64 KiB`, one byte below it, exactly 5 MiB and 5 MiB + 1. The 23 MiB store must advertise the larger free value without increasing the per-object cap. An additional 27 MiB fake-store case may be retained only to prove capacity is derived from runtime geometry rather than a board name or partition constant.

Run: `pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite host`
Expected: FAIL because stats/reservation APIs are absent.

- [ ] **Step 2: Implement storage geometry and repository reservation**

Add a `space` callback and last-error classification to `eebadge_blob_store_t`; implement them with `esp_spiffs_info()` and distinguish ENOSPC from generic I/O. Compute:

```c
max_acceptable = min(free_bytes + eligible_reclaimable_bytes > reserve_floor
                         ? free_bytes + eligible_reclaimable_bytes - reserve_floor
                         : 0,
                     WALLPAPER_REPOSITORY_ANIMATION_MAX_BYTES);
item_limit = WALLPAPER_MANIFEST_MAX_ITEMS;
```

The repository owns one active staging reservation. Before opening staging, delete stale temporaries/orphans, then select the smallest FIFO victim set needed for `incoming + 64 KiB`, skipping the active/protected item. Publish and read back the victim-free manifest before unlinking blobs. Commit/abort clear reservation exactly once. When count alone reaches eight but bytes are sufficient, defer FIFO replacement until the new blob validates. Do not derive capacity from board names or flash-size Kconfig symbols.

- [ ] **Step 3: Publish runtime capacity through the protocol**

Do not change the frozen 32-byte v1/v2 Status or Capabilities encodings. Add a separately discoverable fixed 56-byte little-endian `Storage Info` Read+Notify value with magic `EEPS`, schema/flags/length, total/used/free/reclaimable/max-acceptable/reserve/staging-expected/committed byte counters, manifest generation, custom count/limit and CRC32. Recalculate at BEGIN; the GATT value is advisory. Require encryption+MITM and notify after commit/delete/abort/timeout/eviction.

- [ ] **Step 4: Run focused tests and two builds**

Run:

```powershell
pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite host
pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite architecture
```

Then run both Task 2 builds. Expected: all PASS.

- [ ] **Step 5: Commit checkpoint I3b**

```powershell
git add esp32/components/eebadge_storage esp32/components/app/providers/storage/wallpaper esp32/components/app/providers/ble/wallpaper esp32/components/app/services/wallpaper esp32/tests/host
git diff --cached --check
git commit -m "feat(wallpaper): derive capacity from storage geometry"
```

---

### Task 6: Merge the request-driven rebind history

**Files:**
- Merge source: `feature/wallpaper-rebind@0256c02`
- Resolve: wallpaper storage/service/task/UI/test paths reported by Git.

**Interfaces:**
- Consumes: unified NVS ownership, mixed-media repository and BLE transfer v2.
- Produces: durable journal, bounded session, request-driven GATT, disconnect recovery and dedicated rebind UI state.

- [ ] **Step 1: Merge only the rebind delta**

Because `feature/wallpaper-rebind` already contains animated wallpaper, run:

```powershell
git merge --no-ff --no-commit 0256c02b292109ae31419ad97f32296f7e45a74a
```

Expected: Git sees the already-merged animated tip as an ancestor and applies only rebind changes.

- [ ] **Step 2: Preserve fail-closed persistence rules**

Keep separate namespaces and tri-state reads. The journal/owner decision must follow:

```c
const eebadge_kv_probe_result_t probe =
    store->probe(store->ctx, key, &length);
if (probe == EEBADGE_KV_PROBE_ERROR) {
    return RECORD_IO_ERROR;
}
if (probe == EEBADGE_KV_PROBE_ABSENT) {
    return RECORD_ABSENT;
}
if (length != expected_length ||
    !store->get(store->ctx, key, encoded, &length) ||
    !wallpaper_auth_record_decode(record, encoded, length)) {
    return RECORD_INVALID;
}
return RECORD_PRESENT;
```

No error path may silently erase a journal, declare the device unowned, or call global NVS erase.

- [ ] **Step 3: Run rebind gates**

Run host, architecture and porting suites. Expected: session/journal/service/worker/GATT/readiness/disconnect tests PASS.

- [ ] **Step 4: Build both boards and commit I4**

Run both Task 2 builds. Expected: PASS.

```powershell
git add -A
git diff --cached --check
git commit -m "merge: integrate wallpaper owner rebind"
```

---

### Task 7: Feed home and the wallpaper app from one typed catalog

**Files:**
- Modify: `esp32/components/ui/assets/wallpaper/wallpaper_assets.h`
- Modify: `esp32/components/ui/assets/wallpaper/wallpaper_assets.c`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.h`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.h`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.c`
- Modify: `esp32/components/app/tasks/task_runtime.c`
- Modify: `esp32/components/app/tasks/task_wallpaper.c`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_io_worker.c`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_command.h`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_state.h`
- Modify: `esp32/components/ui/pages/ui_page_home.c`
- Modify: `esp32/components/ui/pages/ui_page_home.h`
- Create: `esp32/components/ui/pages/ui_page_home_wallpaper.h`
- Create: `esp32/components/ui/pages/ui_page_home_wallpaper.c`
- Create: `esp32/components/ui/pages/ui_wallpaper_rebind_modal.h`
- Create: `esp32/components/ui/pages/ui_wallpaper_rebind_modal.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/components/ui/CMakeLists.txt`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/wallpaper_repository_test.c`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`

**Interfaces:**
- Consumes: the feature branch's `app_ui_wallpaper_item_t` media/source fields and transition acknowledgement.
- Produces: one repository order and one `APP_UI_STATE_WALLPAPER` stream containing main's three builtins, the existing EEPaki builtin, uploaded static items and uploaded animations.
- Produces: a previous/current/next neighbor window, plus separate catalog and radio epochs.

- [ ] **Step 1: Add failing unified-state tests**

Retain the existing item type and publish this neighbor shape instead of creating a parallel home-only catalog or exposing repository pages:

```c
typedef struct {
    uint32_t item_id;
    uint8_t kind;          /* BUILT_IN or CUSTOM source */
    uint8_t available;
    uint8_t media_kind;    /* STATIC or ANIMATION */
    uint8_t package_version;
    uint16_t frame_count;
    uint32_t duration_ticks;
    uint32_t byte_length;
    char name[APP_UI_WALLPAPER_NAME_BYTES];
    char blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES];
} app_ui_wallpaper_item_t;

typedef struct {
    uint16_t visible_index;
    app_ui_wallpaper_item_t item;
} app_ui_wallpaper_slot_t;

typedef struct {
    uint32_t catalog_revision;
    uint32_t selected_item_id;
    uint16_t selected_visible_index;
    uint16_t total_count;
    app_ui_wallpaper_slot_t previous;
    app_ui_wallpaper_slot_t current;
    app_ui_wallpaper_slot_t next;
    uint32_t transition_target_item_id;
    uint16_t transition_target_visible_index;
    int8_t transition_direction;
    uint8_t transition_active;
} app_ui_wallpaper_carousel_state_t;
```

Assert deterministic ordering, stable selection across refresh, wrap-around neighbors, one/two-item degeneracy, transition acknowledgement, skip-corrupt behavior, four builtin descriptors and both uploaded media kinds. Remove assertions that hard-code `builtin <= 1` or `custom <= 3`.

Run host suite. Expected: FAIL because home still owns a separate three-image index and feature caches reject the expanded catalog.

- [ ] **Step 2: Put all builtins behind repository descriptors**

Add main's three RGB565 images to the builtin asset-key table used by `wallpaper_repository_at()`. Each builtin maps to its own descriptor; never materialize every builtin as `wallpaper_asset_eepaki`. Increase `WALLPAPER_REPOSITORY_BUILTIN_COUNT` from the actual descriptor table, keep stable IDs in the builtin ID range, and use the manifest's eight entries only for uploaded items. These product builtins must compile regardless of the old `EEBADGE_UI_DEMO_WALLPAPERS` switch.

- [ ] **Step 3: Make home consume the typed wallpaper window**

Remove `WALLPAPER_COUNT` and the local home index. Home requests/retains `app_ui_wallpaper_carousel_state_t`, sends the existing select/transition-complete commands, and renders by `kind + media_kind`. Static entries use the bounded RGB565 path; animated entries start `bsp_wallpaper_animation` only after becoming active. Stop the previous animation before transition and retain the prior valid item if the target cannot open. Preserve the feature cache generation fence, semantic acknowledgement and draw-complete frame-token release, but bound materialized surfaces to previous/current/next.

`ui.c` always forwards wallpaper state to the resident home model before optionally routing it to the current app. Split the old `session_epoch` into `catalog_epoch` and `radio_epoch`. Home mount sends a catalog-state request only; it must not send `OPEN_APP` or `RADIO_START`. BLE transfer/rebind radio lifecycle is controlled only by the explicit management UI, and RADIO_STOP must not invalidate catalog/playback results.

Move the rebind code modal to `ui_wallpaper_rebind_modal` under home's topmost overlay so it remains visible and wins gesture capture even when the wallpaper management page is not active. Drawer motion, rebind visibility and home WILL_LEAVE stop animation playback; settled closed/current animated state may restart only after the playback permission sequence matches.

- [ ] **Step 4: Run tests/builds and commit I5a**

Run host + architecture suites and both builds. Expected: PASS.

```powershell
git add esp32/components/app esp32/components/app_events esp32/components/ui esp32/tests
git diff --cached --check
git commit -m "feat(ui): unify home wallpaper carousel"
```

---

### Task 8: Make home the root and connect bottom-swipe launcher

**Files:**
- Modify: `esp32/components/ui/common/gesture_router.c`
- Modify: `esp32/components/ui/common/gesture_router.h`
- Modify: `esp32/components/ui/common/app_registry.c`
- Modify: `esp32/components/ui/common/app_registry.h`
- Modify: `esp32/components/ui/common/lv_lib_pm.c`
- Modify: `esp32/components/ui/common/lv_lib_pm.h`
- Modify: `esp32/components/ui/common/lv_lib_sheet.c`
- Create: `esp32/components/ui/common/ui_metrics.h`
- Create: `esp32/components/ui/common/ui_metrics.c`
- Modify: `esp32/components/ui/pages/ui_page_home.c`
- Modify: `esp32/components/ui/pages/ui_page_launcher.c`
- Modify: `esp32/components/ui/pages/ui_page_startup.c`
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/components/ui/apps/weather/weather_app.c`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_app.c`
- Modify: `esp32/components/ui/apps/codex_usage/codex_usage_app.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_app.c`
- Modify: `esp32/tests/host/page_manager_test.c`
- Create: `esp32/tests/host/gesture_arena_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Create: `esp32/tests/architecture/home-navigation-contract.test.ps1`

**Interfaces:**
- Produces: one 12-pixel axis-locked gesture owner per press sequence.
- Produces: root flow `startup -> home`, `home swipe-up -> launcher`, `launcher -> app`, and symmetric pop animations back to home.
- Produces: app enter/leave callbacks through an app-registry/page-manager observer while preserving main's four-field generic page descriptor.

- [ ] **Step 1: Add failing navigation/gesture gates**

Require the following arena decision order:

```c
if (modal_capture || current_capture) {
    return captured_owner;
}
if (sheet_control_hit || sheet_is_open || gesture_started_in_top_zone) {
    return GESTURE_OWNER_SETTINGS_SHEET;
}
if (gesture_started_in_bottom_zone && dominant_axis == AXIS_VERTICAL && dy < 0) {
    return GESTURE_OWNER_LAUNCHER;
}
if (dominant_axis == AXIS_HORIZONTAL) {
    return GESTURE_OWNER_WALLPAPER;
}
if (page_local_vertical_or_long_press) {
    return GESTURE_OWNER_PAGE;
}
return GESTURE_OWNER_NONE;
```

Tests must cover a 12-pixel diagonal threshold, one-time axis lock, modal capture, sheet-open exclusivity, edge-zone checks, PRESS_LOST/CANCEL cleanup, transition-active suppression and one navigation per release. Drawer-open state disables carousel and launcher gestures.

Run host + architecture suites. Expected: FAIL on missing root/launcher contract.

- [ ] **Step 2: Implement root navigation and lifecycle**

Register pages in `ui.c`, navigate startup to `home`, and retain main's generic page type exactly:

```c
typedef struct {
    const char *name;
    void (*build)(lv_obj_t *screen);
    void (*destroy)(void);
    void (*on_notify)(int id, const void *data);
} lv_lib_pm_page_t;

typedef enum {
    LV_LIB_PM_TRANSITION_NONE = 0,
    LV_LIB_PM_TRANSITION_LEFT,
    LV_LIB_PM_TRANSITION_RIGHT,
    LV_LIB_PM_TRANSITION_UP,
    LV_LIB_PM_TRANSITION_DOWN,
} lv_lib_pm_transition_t;

typedef struct {
    void (*will_leave)(const char *page_name, void *context);
    void (*did_enter)(const char *page_name, void *context);
} lv_lib_pm_observer_t;

void lv_lib_pm_set_observer(const lv_lib_pm_observer_t *observer,
                            void *context);
esp_err_t lv_lib_pm_goto_root_ex(const char *name,
                                 lv_lib_pm_transition_t transition);
esp_err_t lv_lib_pm_push_ex(const char *name,
                            lv_lib_pm_transition_t transition);
esp_err_t lv_lib_pm_pop_ex(lv_lib_pm_transition_t transition);
```

Add a page-manager observer whose `will_leave(page_name)` and `did_enter(page_name)` callbacks let `app_registry` invoke each controller's `deactivate`/`activate` functions. Preserve main's `flush_pending_destroy()` ownership algorithm so a second navigation safely completes pending destruction instead of leaking a screen. Clear static widget/timer pointers during destroy. Test rapid `A -> B -> A`: observer callbacks occur once per accepted transition and each old screen is destroyed once.

Expose directional push/pop entry points. Use `MOVE_TOP` for home -> launcher, `MOVE_BOTTOM` for launcher -> home, `MOVE_LEFT` for launcher -> app and `MOVE_RIGHT` for app -> launcher. Launcher down-swipe pops; an empty stack falls back to `home` rather than cycling registered pages.

Replace navigation/gesture constants `464`/`466` with `ui_metrics` values derived from `lv_display_get_horizontal_resolution(NULL)` and `lv_display_get_vertical_resolution(NULL)`; image decoding may remain fixed at the 466x466 asset contract, but UI edge zones and transition distances may not depend on a board header or literal panel size.

- [ ] **Step 3: Run UI gates and both builds**

Run host + architecture suites and both Task 2 builds. Expected: PASS.

- [ ] **Step 4: Commit checkpoint I5b**

```powershell
git add esp32/components/ui esp32/tests
git diff --cached --check
git commit -m "feat(ui): open launcher from home bottom swipe"
```

---

### Task 9: Full automated verification and integration handoff

**Files:**
- Modify: `esp32/README.md`
- Modify: `docs/architecture/firmware-architecture.md`
- Create: `docs/handover/2026-08-11-main-dev-hybrid-integration.md`

**Interfaces:**
- Consumes: checkpoints I1-I5.
- Produces: reproducible build/test evidence and explicit two-board manual checklist.

- [ ] **Step 1: Run all automated tests from a clean state**

```powershell
pwsh -NoProfile -File esp32/tests/run-tests.ps1 -Suite all
```

Expected: PASS with no skipped regression introduced by this integration.

- [ ] **Step 2: Clean-build both boards and capture sizes**

Remove only the explicit generated directories `esp32/build-v1` and `esp32/build-s3`, rerun both Task 2 build commands, then run:

```powershell
idf.py -B build-v1 size
idf.py -B build-s3 size
```

Expected: both application binaries fit their selected app partition and partition tables fit 16 MB/32 MB flash respectively.

- [ ] **Step 3: Verify repository integrity**

```powershell
git diff --check origin/main...HEAD
rg -n '^(<<<<<<<|=======|>>>>>>>)' esp32 docs
rg -n 'nvs_flash_erase\s*\(' esp32/main esp32/components
git status --short
```

Expected: no whitespace/conflict marker/global erase; only handoff documentation is pending before the final commit.

- [ ] **Step 4: Write the handoff evidence**

Record exact hashes, automated commands/results, V1/S3 binary sizes, partition headroom, and this required physical matrix:

```text
V1: boot/selftest, CST820 touch, display, top sheet, horizontal carousel,
    bottom launcher, static upload, animation upload/playback, rebind/reboot.
S3: boot/selftest, CST9217 touch, display, top sheet, horizontal carousel,
    bottom launcher, static upload, animation upload/playback, rebind/reboot.
Faults on both: interrupted upload, full storage, corrupt package, owner mismatch,
                interrupted rebind, persistence unavailable without global erase.
```

Any unexecuted physical row is marked `NOT RUN` rather than reported as passing.

- [ ] **Step 5: Commit checkpoint I6**

```powershell
git add esp32/README.md docs/architecture/firmware-architecture.md docs/handover/2026-08-11-main-dev-hybrid-integration.md
git diff --cached --check
git commit -m "docs: hand off hybrid firmware integration"
git status --short --branch
```

Expected: clean integration branch ready for review and later merge into `landin-dev`; do not push or update `landin-dev` without an explicit request.
