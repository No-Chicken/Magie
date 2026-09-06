# Uncompressed Animated Wallpaper Firmware Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace compressed EEPA v1 playback with a single EEPA v2 format containing 2–12 complete main-compatible RGB565 frames, while leaving `origin/main` display and hardware behavior authoritative.

**Architecture:** Keep parsing and raw-frame playback outside main's BSP display path. A strict EEPA v2 parser validates fixed offsets and CRCs; an independent player reads each complete frame directly into one of three aligned PSRAM slots; the UI thread wraps ready pixels in the same LVGL descriptor shape used by main. Wallpaper Transfer v2, repository ownership, navigation, and COMMITTED semantics remain, with only animation metadata updated.

**Tech Stack:** C11, Python 3 standard library, PowerShell, ESP-IDF 5.5.4, FreeRTOS, SPIFFS, NVS, PSRAM, LVGL 9.4.x, NimBLE, CMake/Ninja host tests.

## Global Constraints

- Implement against `codex/integrate-main-dev-hybrid` after design commit `9dbf9ed`.
- `origin/main@8137385162698cc261f4cb12bd58c2bb821caca8` is the architecture and behavior authority.
- Do not add animation behavior to `esp32/components/bsp_eebadge/bsp_display.c`, the LVGL flush path, hardware tasks, built-in wallpaper arrays, or main's static home-wallpaper flow.
- EEPA v2 is exactly 466 x 466 RGB565_LE, row-major, stride 932, 434,312 bytes per frame, 2–12 frames, at least 100 ticks per frame, at most 12,000 total ticks, and at most 5,242,880 bytes.
- No PackBits, RLE, tile records, frame deltas, identical-frame merging, dense/sparse paths, padding, trailing bytes, or EEPA v1 compatibility.
- Keep the 7 MiB SPIFFS partition, Wallpaper Transfer v2 flow control, Owner fencing, recovery window, package SHA-256, idempotent COMMIT, rollback, and fail-closed behavior.
- BLE callbacks never call storage or LVGL. Playback workers never call LVGL. UI callbacks never mutate storage manifests or delete files.
- Advance the custom-wallpaper storage schema and clear all custom wallpaper blobs, manifests, staging, and recovery state once; do not migrate old packages.
- A full NVS/SPIFFS user-data erase is authorized for device acceptance, but no task may erase or flash a device before the device-acceptance task.
- Use test-driven development: observe each new test fail for the intended missing behavior before changing production code.
- End Tasks 1–6 with a focused commit containing only that task's files. Do not push, merge, or force-update history without explicit user approval.

---

## File Structure

| Path | Responsibility after this change |
| --- | --- |
| `esp32/components/wallpaper_animation/wallpaper_animation.c` | Dependency-light EEPA v2 header/directory/raw-frame validation. |
| `esp32/components/wallpaper_animation/wallpaper_animation_player*.c` | Storage-backed three-slot raw-frame prefetch and deadline core; no LVGL or BSP-private dependency. |
| `esp32/components/wallpaper_animation/include/eebadge/` | Public EEPA v2 and player value APIs. |
| `esp32/components/app/services/wallpaper/wallpaper_protocol.*` | Capabilities and Wallpaper Transfer v2 animation BEGIN metadata. |
| `esp32/components/app/services/wallpaper/wallpaper_io_worker.c` | Commit-time EEPA v2 validation using one full-frame work buffer. |
| `esp32/components/app/providers/storage/wallpaper/` | EEPA v2 repository metadata and one-time schema reset. |
| `esp32/components/ui/apps/wallpaper/wallpaper_runtime.*` | UI-thread descriptor wrapping, publication, retirement, and main static fallback. |
| `esp32/components/bsp_eebadge/` | Main-aligned display and static image support only; animation player files are removed. |
| `esp32/tools/wallpaper-animation/` | Standard-library EEPA v2 fixture, inspection, and transfer-trace tooling. |
| `esp32/tests/host/` | Parser, protocol, repository, player, runtime, and failure regression tests. |
| `esp32/tests/architecture/` | Main boundary, no-compression, ownership, capacity, and source-cleanliness gates. |
| `docs/protocols/` | Current EEPA v2 and Wallpaper Transfer v2 normative contracts. |

### Task 1: Replace the package leaf with strict EEPA v2 raw frames

**Files:**
- Modify: `esp32/components/wallpaper_animation/include/eebadge/wallpaper_animation.h`
- Modify: `esp32/components/wallpaper_animation/wallpaper_animation.c`
- Modify: `esp32/tests/host/wallpaper_animation_package_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`

**Interfaces:**
- Consumes: `wallpaper_animation_source_t { read_at, ctx, length }` whose bytes remain immutable for the call.
- Produces: `wallpaper_animation_read_header`, `wallpaper_animation_read_directory`, `wallpaper_animation_read_frame`, and `wallpaper_animation_validate` for EEPA v2 only.

- [ ] **Step 1: Replace package tests with failing EEPA v2 cases**

Build packages in memory with the exact 64-byte header and 16-byte directory entries. Add valid 2-frame and 12-frame cases plus 1/13 frames, version 1, bad dimensions, wrong `frame_bytes`, bad payload formula, wrong frame offset/length, duration below 100, total ticks above 12,000, nonzero reserved bytes, header/frame CRC mismatch, truncation, gaps, and trailing bytes.

```c
wallpaper_animation_source_t source = memory_source(package, package_length);
wallpaper_animation_directory_t directory = {0};
assert(wallpaper_animation_read_directory(&source, &directory) ==
       WALLPAPER_ANIMATION_OK);
assert(directory.header.version == 2U);
assert(directory.header.frame_count == 2U);
assert(directory.frames[1].offset ==
       64U + 2U * 16U + WALLPAPER_ANIMATION_FRAME_BYTES);
assert(wallpaper_animation_read_frame(
           &source, &directory, 1U, frame, sizeof(frame)) ==
       WALLPAPER_ANIMATION_OK);
package[4] = 1U;
assert(wallpaper_animation_read_header(&source, &header) ==
       WALLPAPER_ANIMATION_UNSUPPORTED_VERSION);
```

- [ ] **Step 2: Run the focused target and observe the intended failure**

From `esp32` in the locked ESP-IDF environment:

```powershell
cmake -S tests/host -B .cache/host-tests/eepa-v2 -G Ninja "-DEEBADGE_PROJECT_ROOT=$PWD"
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_animation_package_test
```

Expected: compilation fails because the v2 constants/status/API are absent, or the executable fails first on the version-2 assertion. A missing toolchain is not an acceptable RED result.

- [ ] **Step 3: Replace the public contract with v2-only values**

Use these exact public values and types:

```c
#define WALLPAPER_ANIMATION_FORMAT_VERSION 2U
#define WALLPAPER_ANIMATION_WIDTH 466U
#define WALLPAPER_ANIMATION_HEIGHT 466U
#define WALLPAPER_ANIMATION_STRIDE 932U
#define WALLPAPER_ANIMATION_FRAME_BYTES UINT32_C(434312)
#define WALLPAPER_ANIMATION_MAX_PACKAGE_BYTES UINT32_C(5242880)
#define WALLPAPER_ANIMATION_MIN_FRAMES 2U
#define WALLPAPER_ANIMATION_MAX_FRAMES 12U
#define WALLPAPER_ANIMATION_MIN_FRAME_TICKS 100U
#define WALLPAPER_ANIMATION_MAX_DURATION_TICKS UINT32_C(12000)

typedef struct {
    uint8_t version;
    uint16_t frame_count;
    uint32_t total_duration_ticks;
    uint32_t payload_offset;
    uint32_t total_length;
} wallpaper_animation_header_t;

typedef struct {
    uint32_t offset;
    uint32_t length;
    uint16_t duration_ticks;
    uint32_t crc32;
} wallpaper_animation_frame_t;

typedef struct {
    wallpaper_animation_header_t header;
    wallpaper_animation_frame_t frames[WALLPAPER_ANIMATION_MAX_FRAMES];
    uint32_t source_length;
    uint32_t seal;
} wallpaper_animation_directory_t;

wallpaper_animation_status_t wallpaper_animation_read_header(
    const wallpaper_animation_source_t *source,
    wallpaper_animation_header_t *header);
wallpaper_animation_status_t wallpaper_animation_read_directory(
    const wallpaper_animation_source_t *source,
    wallpaper_animation_directory_t *directory);
wallpaper_animation_status_t wallpaper_animation_read_frame(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_directory_t *directory,
    uint16_t frame_index, uint8_t *output, size_t output_length);
wallpaper_animation_status_t wallpaper_animation_validate(
    const wallpaper_animation_source_t *source,
    uint8_t *frame, size_t frame_length,
    uint16_t *validated_frame_count);
```

Remove tile counts, tile scratch, dense thresholds, flags, RLE statuses, decode APIs, and prefetched-record APIs. Add `WALLPAPER_ANIMATION_UNSUPPORTED_VERSION`, `WALLPAPER_ANIMATION_RESERVED_NONZERO`, and `WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH` status values.

- [ ] **Step 4: Implement canonical formula validation and direct frame reads**

Implement the parser around these checks, without allocation:

```c
static uint32_t canonical_payload_offset(uint16_t frames)
{
    return UINT32_C(64) + (uint32_t)frames * UINT32_C(16);
}

static uint32_t canonical_frame_offset(uint16_t frames, uint16_t index)
{
    return canonical_payload_offset(frames) +
           (uint32_t)index * WALLPAPER_ANIMATION_FRAME_BYTES;
}
```

`wallpaper_animation_read_frame` performs exactly one full-frame `read_at` into the caller's 434,312-byte output and verifies its directory CRC. `wallpaper_animation_validate` reads the directory once, iterates all frames through the caller's single frame buffer, and returns the validated count; it has no scratch parameter.

- [ ] **Step 5: Run the package test to green and commit**

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_animation_package_test
& .\.cache\host-tests\eepa-v2\wallpaper_animation_package_test.exe
git diff --check
git add components/wallpaper_animation/include/eebadge/wallpaper_animation.h components/wallpaper_animation/wallpaper_animation.c tests/host/wallpaper_animation_package_test.c tests/host/CMakeLists.txt
git commit -m "feat: replace EEPA with raw frame v2"
```

Expected: `WALLPAPER_ANIMATION_PACKAGE_TESTS_OK`; no PackBits, tile, delta, or v1 symbols remain in the package component.

### Task 2: Update Capabilities, BEGIN, and commit-time validation

**Files:**
- Modify: `esp32/components/app/services/wallpaper/wallpaper_protocol.h`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_protocol.c`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_transfer_service.h`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_transfer_service.c`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_io_worker.c`
- Modify: `esp32/tests/host/wallpaper_protocol_test.c`
- Modify: `esp32/tests/host/wallpaper_transfer_service_test.c`

**Interfaces:**
- Consumes: frozen Wallpaper Transfer v1 static frames and Wallpaper Transfer v2 animation frames.
- Produces: exact 32-byte Capabilities with EEPA v2/maxFrames 12 and v2 BEGIN metadata with bytes 20/21 reserved zero.

- [ ] **Step 1: Add failing byte-golden protocol tests**

Preserve all static v1 golden values. Replace animation expectations with:

```c
assert(capabilities[16] == 12U && capabilities[17] == 0U);
assert(capabilities[18] == 12U && capabilities[19] == 0U);
assert(capabilities[24] == 0U);
assert(capabilities[25] == 0U);
assert(capabilities[26] == 2U);
assert(read_u32(&capabilities[28]) == crc32(capabilities, 28U));

assert(decoded.body.begin.package_version == 2U);
assert(decoded.body.begin.frame_count == 12U);
```

Add negative BEGIN cases for package version 1, frame count 13, either former tile byte nonzero, and package length not equal to the EEPA v2 canonical formula supplied by its metadata.

- [ ] **Step 2: Run protocol and transfer targets and verify RED**

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_protocol_test wallpaper_transfer_service_test
& .\.cache\host-tests\eepa-v2\wallpaper_protocol_test.exe
```

Expected: the first new Capabilities or BEGIN assertion fails against v1/120-frame values.

- [ ] **Step 3: Replace animation constants and remove tile fields from value objects**

Use:

```c
#define WALLPAPER_ANIMATION_MAX_BYTES UINT32_C(5242880)
#define WALLPAPER_ANIMATION_MAX_FRAMES 12U
#define WALLPAPER_ANIMATION_MAX_DURATION_TICKS UINT32_C(12000)
#define WALLPAPER_ANIMATION_PACKAGE_VERSION 2U
```

The decoder must require payload bytes 20 and 21 to be zero but must not expose them as `tile_width`/`tile_height`. Remove those fields from `wallpaper_begin_frame_t` and `wallpaper_commit_metadata_t`. Capabilities keeps its 32-byte layout and writes zeros at offsets 24 and 25.

- [ ] **Step 4: Simplify commit-time media validation to one frame buffer**

Change `wallpaper_io_validate_animation` to allocate one external-RAM work buffer of `WALLPAPER_ANIMATION_FRAME_BYTES`, call the new scratch-free `wallpaper_animation_validate`, compare header metadata, release the buffer, and classify allocation as `WALLPAPER_MEDIA_RESOURCE_LIMIT` and storage reads as `WALLPAPER_MEDIA_IO`.

```c
const wallpaper_animation_status_t status = validate(
    &buffered_source, work_buffer, WALLPAPER_ANIMATION_FRAME_BYTES,
    &validated_frames);
release(allocation_ctx, work_buffer, true);
```

Delete the 768-byte scratch allocation and all assertions/counters dedicated to it.

- [ ] **Step 5: Run focused and BLE architecture tests, then commit**

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_protocol_test wallpaper_transfer_service_test
& .\.cache\host-tests\eepa-v2\wallpaper_protocol_test.exe
& .\.cache\host-tests\eepa-v2\wallpaper_transfer_service_test.exe
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/architecture/wallpaper-v2-gatt.test.ps1
git diff --check
git add components/app/services/wallpaper/wallpaper_protocol.h components/app/services/wallpaper/wallpaper_protocol.c components/app/services/wallpaper/wallpaper_transfer_service.h components/app/services/wallpaper/wallpaper_transfer_service.c components/app/services/wallpaper/wallpaper_io_worker.c tests/host/wallpaper_protocol_test.c tests/host/wallpaper_transfer_service_test.c
git commit -m "feat: negotiate raw EEPA v2 transfers"
```

Expected: protocol and transfer executables print their existing OK markers; v1 static transfer golden tests remain unchanged.

### Task 3: Reset old custom storage and persist v2-only animation metadata

**Files:**
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.h`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.c`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.h`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c`
- Modify: `esp32/tests/host/wallpaper_repository_test.c`

**Interfaces:**
- Consumes: existing KV/blob ports and repository factory-reset behavior.
- Produces: repository schema marker 3 and media validation that accepts only package version 2 with 2–12 frames.

- [ ] **Step 1: Add failing schema-transition and semantic tests**

Seed fake KV with the current manifest and blobs, omit the new schema marker, open the repository, and assert all custom blobs/manifests/staging are removed while built-ins remain. Add reopen coverage proving a current schema marker preserves newly committed v2 content. Add media rejection for package version 1 and 13 frames.

```c
fake_kv_put_u32("wp_schema", 2U);
seed_custom_blob("wp_00000001.bin", old_eepa, old_eepa_length);
assert(wallpaper_repository_open(&repository, &blobs, &kv, &config));
assert(wallpaper_repository_custom_count(&repository) == 0U);
assert(fake_blob_missing("wp_00000001.bin"));
assert(fake_kv_u32("wp_schema") == 3U);
```

- [ ] **Step 2: Run repository tests and verify RED**

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_repository_test
& .\.cache\host-tests\eepa-v2\wallpaper_repository_test.exe
```

Expected: failure because `wp_schema` is not checked and old custom entries survive.

- [ ] **Step 3: Add a fail-closed one-time repository schema reset**

Define:

```c
#define WALLPAPER_REPOSITORY_SCHEMA_KEY "wp_schema"
#define WALLPAPER_REPOSITORY_SCHEMA_VERSION UINT32_C(3)
#define WALLPAPER_REPOSITORY_ANIMATION_PACKAGE_VERSION 2U
#define WALLPAPER_REPOSITORY_ANIMATION_FRAME_BYTES UINT32_C(434312)
#define WALLPAPER_REPOSITORY_ANIMATION_MIN_BYTES UINT32_C(868720)
#define WALLPAPER_REPOSITORY_ANIMATION_MAX_FRAMES 12U
```

During `wallpaper_repository_open`, after ports/config are copied but before manifests are loaded, read `wp_schema`. If absent or not 3, use the repository-owned namespace cleanup and KV erase/commit path to remove both manifest slots, hidden built-in state, upload staging, recovery blobs, and every custom `wp_*.bin`; then write and commit schema 3. Any erase, marker write, or commit failure returns false without publishing a catalog.

Keep the current 160-byte manifest item layout unchanged: its `package_version`, `frame_count`, and `duration_ticks` fields already store EEPA v2 metadata losslessly. Delete `WALLPAPER_MANIFEST_VERSION_V1`, the 152-byte v1 record constants, and the v1 decode branch; the decoder accepts only the current 160-byte manifest version. Remove every animation-v1 normalization or migration branch; static built-ins remain compile-time entries.

Animation media semantics must also require the exact raw-package formula, not
only a broad byte range:

```c
const uint32_t expected = UINT32_C(64) +
    (uint32_t)media->frame_count * UINT32_C(16) +
    (uint32_t)media->frame_count *
        WALLPAPER_REPOSITORY_ANIMATION_FRAME_BYTES;
return byte_length == expected;
```

- [ ] **Step 4: Run repository/capacity tests and commit**

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_repository_test
& .\.cache\host-tests\eepa-v2\wallpaper_repository_test.exe
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/architecture/wallpaper-capacity-worker.test.ps1
git diff --check
git add components/app/providers/storage/wallpaper/wallpaper_manifest.h components/app/providers/storage/wallpaper/wallpaper_manifest.c components/app/providers/storage/wallpaper/wallpaper_repository.h components/app/providers/storage/wallpaper/wallpaper_repository.c tests/host/wallpaper_repository_test.c
git commit -m "feat: reset wallpaper storage for EEPA v2"
```

Expected: repository tests pass, the 7 MiB SPIFFS capacity audit remains 6,353,217 usable bytes, and a 12-frame 5,212,000-byte package is admissible when capacity permits.

### Task 4: Move raw playback out of BSP and prefetch directly into frame slots

**Files:**
- Create: `esp32/components/wallpaper_animation/include/eebadge/wallpaper_animation_player.h`
- Create: `esp32/components/wallpaper_animation/wallpaper_animation_player.c`
- Create: `esp32/components/wallpaper_animation/wallpaper_animation_player_core.h`
- Create: `esp32/components/wallpaper_animation/wallpaper_animation_player_core.c`
- Modify: `esp32/components/wallpaper_animation/CMakeLists.txt`
- Delete: `esp32/components/bsp_eebadge/include/bsp_wallpaper_animation.h`
- Delete: `esp32/components/bsp_eebadge/bsp_wallpaper_animation.c`
- Delete: `esp32/components/bsp_eebadge/bsp_wallpaper_animation_core.h`
- Delete: `esp32/components/bsp_eebadge/bsp_wallpaper_animation_core.c`
- Modify: `esp32/components/bsp_eebadge/CMakeLists.txt`
- Modify: `esp32/tests/host/wallpaper_animation_core_test.c`
- Modify: `esp32/tests/host/wallpaper_animation_player_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`

**Interfaces:**
- Consumes: committed blob key, public `eebadge_directory_blob_reader_*`, EEPA v2 directory API, heap/FreeRTOS/clock ports.
- Produces: a LVGL-free `wallpaper_animation_player_t` that loans CRC-verified raw pixel slots to UI.

- [ ] **Step 1: Change host tests to the new API and assert direct reads**

Use this public value API:

```c
typedef struct wallpaper_animation_player wallpaper_animation_player_t;

typedef struct {
    const uint8_t *pixels;
    uint32_t generation;
    uint32_t sequence;
    uint16_t duration_ticks;
    uint8_t slot;
} wallpaper_animation_player_frame_t;

typedef struct {
    uint8_t *pixels;
    size_t bytes;
} wallpaper_animation_cover_t;

typedef struct {
    uint32_t start_failures;
    uint32_t read_failures;
    uint32_t format_failures;
    uint32_t crc_failures;
    uint32_t underruns;
    uint32_t stale_frames;
    uint32_t late_frame_drops;
} wallpaper_animation_player_diagnostics_t;

esp_err_t wallpaper_animation_cover_load(
    const char *blob_key, wallpaper_animation_cover_t *cover);
void wallpaper_animation_cover_release(wallpaper_animation_cover_t *cover);

esp_err_t wallpaper_animation_player_start(
    const char *blob_key, uint32_t generation,
    wallpaper_animation_player_t **player);
bool wallpaper_animation_player_poll(
    wallpaper_animation_player_t *player, uint64_t now_us,
    wallpaper_animation_player_frame_t *frame);
void wallpaper_animation_player_release(
    wallpaper_animation_player_t *player, uint8_t slot, uint32_t sequence);
void wallpaper_animation_player_request_stop(wallpaper_animation_player_t *player);
bool wallpaper_animation_player_take_stopped(
    wallpaper_animation_player_t *player,
    wallpaper_animation_player_diagnostics_t *diagnostics);
void wallpaper_animation_player_destroy(wallpaper_animation_player_t *player);
```

Tests must assert that cover load performs one external-RAM allocation, one
434,312-byte read of frame zero, and CRC verification. Player tests assert
three external-RAM frame allocations, no record-buffer or whole-package
allocation, one sequential 434,312-byte read per prepared frame, CRC failure
never becoming READY, slot stability while DISPLAY is borrowed, wraparound,
absolute deadlines, late-frame drop/reanchor, stop/destroy, and
allocation/read failures.

- [ ] **Step 2: Run player/core targets and verify RED**

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_animation_core_test wallpaper_animation_player_test
```

Expected: compilation fails because the new player header and symbols do not exist.

- [ ] **Step 3: Move and rename the deadline core without changing behavior**

Rename `BSP_WALLPAPER_ANIMATION_SLOT_*` to `WALLPAPER_ANIMATION_PLAYER_SLOT_*` and keep exactly four states: FREE, LOADING, READY, DISPLAY. Preserve generation/sequence fencing, fractional tick remainder, absolute deadline accumulation, stale READY dropping, and reanchor after lateness. No source in the new component may include `lvgl.h`, `bsp_private.h`, or `bsp_display.h`.

- [ ] **Step 4: Implement direct raw-frame prefetch**

Open one persistent reader, read and validate the directory, allocate exactly three aligned 434,312-byte PSRAM buffers, then have the worker reserve a FREE slot and call:

```c
status = wallpaper_animation_read_frame(
    &player->source, &player->directory, player->next_frame_index,
    player->slots[slot].pixels, WALLPAPER_ANIMATION_FRAME_BYTES);
```

Publish only on `WALLPAPER_ANIMATION_OK`. Increment `next_frame_index` modulo `frame_count`. Delete record spans, `BSP_WALLPAPER_RECORD_BUFFER_COUNT`, package-cache reserve logic, dense-path diagnostics, decode scratch, and decoded-frame copies. Keep diagnostics for start/read/CRC/underrun/stale/late failures, renaming `decode_failures` to `format_failures`.

`wallpaper_animation_cover_load` uses the same parser and persistent-reader
adapter, allocates one aligned external-RAM buffer, reads frame zero directly,
verifies its CRC, closes the reader, and transfers the buffer to the caller.
`wallpaper_animation_cover_release` zeroes the value after freeing it.

- [ ] **Step 5: Remove BSP animation sources, run tests, and commit**

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_animation_core_test wallpaper_animation_player_test
& .\.cache\host-tests\eepa-v2\wallpaper_animation_core_test.exe
& .\.cache\host-tests\eepa-v2\wallpaper_animation_player_test.exe
git diff --check
git add components/wallpaper_animation components/bsp_eebadge/CMakeLists.txt tests/host/wallpaper_animation_core_test.c tests/host/wallpaper_animation_player_test.c tests/host/CMakeLists.txt
git rm components/bsp_eebadge/include/bsp_wallpaper_animation.h components/bsp_eebadge/bsp_wallpaper_animation.c components/bsp_eebadge/bsp_wallpaper_animation_core.h components/bsp_eebadge/bsp_wallpaper_animation_core.c
git commit -m "refactor: move raw animation playback above BSP"
```

Expected: both player tests print their OK markers; `bsp_eebadge` no longer depends on `wallpaper_animation` or `eebadge_storage` for animation playback.

### Task 5: Wrap raw frames on the UI thread and preserve main fallback

**Files:**
- Modify: `esp32/components/ui/CMakeLists.txt`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_surface.c`
- Modify: `esp32/components/app_bridge/include/eebadge/events/ui_command.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.c`
- Modify: `esp32/tests/host/wallpaper_runtime_test.c`
- Modify: `esp32/tests/host/wallpaper_surface_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/architecture/lvgl-ownership.test.ps1`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`

**Interfaces:**
- Consumes: `wallpaper_animation_player_frame_t.pixels` and the existing surface frame-token lifecycle.
- Produces: a main-compatible `lv_image_dsc_t` owned by each borrowed UI frame token and fallback to an existing built-in descriptor.

- [ ] **Step 1: Add failing runtime tests for descriptor shape and failure fallback**

Replace BSP player fakes with the new API. When a raw frame is polled, assert the descriptor passed to `wallpaper_surface_set_frame` has:

```c
assert(descriptor->header.cf == LV_COLOR_FORMAT_RGB565);
assert(descriptor->header.w == 466U);
assert(descriptor->header.h == 466U);
assert(descriptor->header.stride == 932U);
assert(descriptor->data_size == 434312U);
assert(descriptor->data == ready_frame.pixels);
```

Add a read/CRC failure case proving preview stops, outstanding tokens retire, the current built-in/static descriptor remains rendered, and a storage-removal command is posted rather than deleting synchronously.

Add `APP_UI_CMD_WALLPAPER_CORRUPT = 24` as a pointer-free command carrying the
custom `item_id`. A task-level test must prove it acquires the existing delete
I/O owner and enqueues the existing `TASK_WALLPAPER_WORKER_DELETE_ITEM` path
without entering the user-confirmation state. Ignore the command for built-ins,
zero IDs, stale items, active transfer/reset/rebind, or an already-owned delete.

- [ ] **Step 2: Run runtime/surface tests and verify RED**

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_runtime_test wallpaper_surface_test app_interaction_bindings_test
& .\.cache\host-tests\eepa-v2\wallpaper_runtime_test.exe
```

Expected: compile failure on the renamed player types or assertion failure because the old player returns a BSP descriptor.

- [ ] **Step 3: Make UI own the LVGL descriptors**

Add `wallpaper_animation_cover_t` plus a UI-owned descriptor to animation cache
entries. Cover materialization uses `wallpaper_animation_cover_load`; release
uses `wallpaper_animation_cover_release`. Add one descriptor per tracked
preview token or slot in `wallpaper_runtime_t`. Initialize descriptors only on
the UI thread:

```c
static void init_raw_frame_descriptor(
    lv_image_dsc_t *descriptor, const uint8_t *pixels)
{
    *descriptor = (lv_image_dsc_t){
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = LV_COLOR_FORMAT_RGB565,
            .w = 466U,
            .h = 466U,
            .stride = 932U,
        },
        .data_size = 434312U,
        .data = pixels,
    };
}
```

Publish through the existing surface, retain the matching slot/sequence until
`frame_retired`, and then call `wallpaper_animation_player_release`. Stop and
destroy through the existing nonblocking lifecycle. On a CRC or format
failure, render the already-resolved built-in/static fallback and post
`APP_UI_CMD_WALLPAPER_CORRUPT`; on a transient read failure, fall back without
deleting. `task_wallpaper` routes the corrupt command through its existing
worker-owned delete operation and catalog invalidation.

- [ ] **Step 4: Strengthen main-boundary gates and run tests**

Require the new player component to be LVGL-free and forbid animation symbols in `bsp_display.c`, `bsp_private.h`, built-in image sources, and worker call sites. Keep View free of storage keys and player calls.

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_runtime_test wallpaper_surface_test
& .\.cache\host-tests\eepa-v2\wallpaper_runtime_test.exe
& .\.cache\host-tests\eepa-v2\wallpaper_surface_test.exe
& .\.cache\host-tests\eepa-v2\app_interaction_bindings_test.exe
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/architecture/lvgl-ownership.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/architecture/launcher-wallpaper-layering.test.ps1
```

Expected: focused tests and both architecture gates pass.

- [ ] **Step 5: Commit UI integration**

```powershell
git diff --check
git add components/ui/CMakeLists.txt components/ui/apps/wallpaper/wallpaper_runtime.h components/ui/apps/wallpaper/wallpaper_runtime.c components/ui/apps/wallpaper/wallpaper_surface.c components/app_bridge/include/eebadge/events/ui_command.h components/app/tasks/task_wallpaper.c tests/host/wallpaper_runtime_test.c tests/host/wallpaper_surface_test.c tests/host/app_interaction_bindings_test.c tests/architecture/lvgl-ownership.test.ps1 tests/architecture/launcher-wallpaper-layering.test.ps1
git commit -m "feat: present raw animation frames through main display path"
```

### Task 6: Replace conformance assets, remove v1 residues, and synchronize docs

**Files:**
- Delete: `docs/protocols/wallpaper-animation-package-v1.md`
- Create: `docs/protocols/wallpaper-animation-package-v2.md`
- Modify: `docs/protocols/wallpaper-transfer-v2.md`
- Modify: `docs/architecture/firmware-architecture.md`
- Modify: `esp32/tools/wallpaper-animation/eepa_conformance.py`
- Modify: `esp32/tools/wallpaper-animation/README.md`
- Modify: `esp32/tools/wallpaper-animation/ble_upload.ps1`
- Replace: `esp32/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin`
- Delete: `esp32/tests/fixtures/wallpaper-animation/eepa-bad-rle.bin`
- Replace: `esp32/tests/fixtures/wallpaper-animation/eepa-bad-frame-crc.bin`
- Replace: `esp32/tests/fixtures/wallpaper-animation/transfer-v2-golden.json`
- Modify: `esp32/tests/host/eepa_conformance_test.py`
- Modify: `esp32/tests/porting/wallpaper-animation-conformance.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-animation-performance.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-value-contract.test.ps1`

**Interfaces:**
- Consumes: the exact v2 contract from design commit `9dbf9ed`.
- Produces: deterministic shared raw fixture and trace used by firmware and companion-app plans.

- [ ] **Step 1: Rewrite conformance tests first and observe RED**

Require inspection output to report version 2, frame bytes 434312, frames 2, ticks 200, and exact total length 868720. Assert the valid fixture payload contains two complete frames, the second frame begins at offset 434408, and no RLE/tile fields exist. Add bad header CRC, bad frame CRC, 13-frame, truncated-frame, and trailing-byte variants.

```python
info = inspect_bytes(build_fixture_bytes("valid"))
assert info["version"] == 2
assert info["frame_count"] == 2
assert info["frame_bytes"] == 434_312
assert info["total_length"] == 868_720
assert info["frames"][1]["offset"] == 434_408
```

Run:

```powershell
python tests/host/eepa_conformance_test.py -v
```

Expected: FAIL because the utility still emits EEPA v1 tile/PackBits packages.

- [ ] **Step 2: Replace the Python builder/inspector and regenerate fixtures**

The valid fixture contains a black frame followed by a frame whose first RGB565 pixel is red (`00 f8`), with all remaining pixels black. Both directory durations are 100 ticks. The builder writes no padding. `inspect` independently checks every formula and both frame CRCs. `make-trace` retains Wallpaper Transfer v2 framing but writes package version 2, max frames 12, and zero former tile bytes.

```powershell
python tools/wallpaper-animation/eepa_conformance.py build-fixture --output tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin
python tools/wallpaper-animation/eepa_conformance.py make-trace --package tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin --output tests/fixtures/wallpaper-animation/transfer-v2-golden.json --name Blink
python tools/wallpaper-animation/eepa_conformance.py verify-trace tests/fixtures/wallpaper-animation/transfer-v2-golden.json
```

- [ ] **Step 3: Remove current-code v1/compression residue and update normative docs**

Delete v1 codec text, bad-RLE fixtures, tile/dense performance assertions, and old uploader checks. The current protocol/tool/component/test trees must have no `PackBits`, `bad-rle`, `changed_tile`, `tile_scratch`, `dense_threshold`, `decode_prefetched`, or `package version 1` animation behavior. Historical dated design/report files may describe past work, but they must be clearly non-normative and must not be referenced by current README or build/test routing.

Document the exact 64-byte header, 16-byte entries, formulas, Capabilities values, and reserved-zero BEGIN bytes in the v2 protocol documents.

- [ ] **Step 4: Run conformance and architecture gates, then commit**

```powershell
python tests/host/eepa_conformance_test.py -v
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/porting/wallpaper-animation-conformance.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/architecture/wallpaper-animation-performance.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/architecture/wallpaper-value-contract.test.ps1
git diff --check
git add ../docs/protocols ../docs/architecture/firmware-architecture.md tools/wallpaper-animation tests/fixtures/wallpaper-animation tests/host/eepa_conformance_test.py tests/porting/wallpaper-animation-conformance.test.ps1 tests/architecture/wallpaper-animation-performance.test.ps1 tests/architecture/wallpaper-value-contract.test.ps1
git commit -m "test: freeze raw EEPA v2 conformance"
```

Expected: Python and PowerShell tests pass and print their existing or updated `*_OK` markers.

### Task 7: Full firmware verification and device-acceptance handoff

**Files:**
- Do not modify production code in this task. If verification exposes a regression, return to the owning Task 1–6, add a focused failing regression test there, fix it there, and rerun this task from Step 1.
- Create after real-device work: `docs/reports/2026-08-30-uncompressed-animated-wallpaper-verification.md`

**Interfaces:**
- Consumes: Tasks 1–6 and the companion app's committed EEPA v2 fixture/plan.
- Produces: current test/build evidence and a device-safe acceptance record.

- [ ] **Step 1: Run source and complete repository verification**

```powershell
git diff --check
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/run-tests.ps1 -Suite all
```

Expected: `EEBADGE_TESTS_OK suite=all ... failures=0`. External-dependency/toolchain stops must be listed separately and may not be reported as passing assertions.

- [ ] **Step 2: Build both board profiles from clean build directories**

Use the repository wrappers, which enter the locked ESP-IDF 5.5.4 environment,
select separate build directories, validate source stability, and publish
artifact manifests. Keep ccache disabled and use the documented ESP32-S3
no-RTTI include workaround only when the locked Windows toolchain requires it:

```powershell
.\tools\build.ps1 -Board eebadge_v1 -Clean
.\tools\build.ps1 -Board eebadge_s3 -Clean
```

Expected: both commands exit 0. Record app size, partition headroom, ELF/app/bootloader/partition SHA-256 values, and exact environment overrides. Do not use an older build directory as evidence.

- [ ] **Step 3: Cross-check companion output before touching a device**

Use the companion task's committed shared fixture and trace at these exact
paths:

```powershell
python tools/wallpaper-animation/eepa_conformance.py inspect C:\Users\landin\.codex\worktrees\raw-v2-app-plan\EEBadge-APP\test\fixtures\wallpaper_animation\eepa-two-frame-valid.bin
python tools/wallpaper-animation/eepa_conformance.py verify-trace C:\Users\landin\.codex\worktrees\raw-v2-app-plan\EEBadge-APP\test\fixtures\wallpaper_animation\transfer-v2-golden.json
```

Expected: v2, 2–12 frames, exact raw-frame formulas, valid frame CRCs, and matching package SHA/BEGIN metadata.

- [ ] **Step 4: Perform the explicitly authorized clean device acceptance only when the target and port are resolved**

Resolve exactly one EEBadge serial candidate, have the repository doctor verify
it, enter the locked environment, erase only the NVS and storage partition
ranges from `partitions/partitions_16mb.csv`, and flash the validated three-image
manifest. The script must stop before erasure if the candidate count is not
exactly one:

```powershell
. .\tools\common.ps1
$projectRoot = Get-EEBadgeProjectRoot
$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $projectRoot
$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $projectRoot
$candidates = @(Get-EEBadgeSerialCandidates)
if ($candidates.Count -ne 1) {
    throw "Expected exactly one EEBadge serial candidate, found $($candidates.Count)"
}
$device = Resolve-EEBadgeSerialPort -RequestedPort $candidates[0].Port -Candidates $candidates
.\tools\doctor.ps1 -Port $device.Port
Enter-EEBadgeIdfEnvironment -ProjectRoot $projectRoot -Lock $lock -Layout $layout
$python = (Get-Command python.exe -ErrorAction Stop).Source
& $python -m esptool --chip esp32s3 --port $device.Port erase-region 0x9000 0x6000
if ($LASTEXITCODE -ne 0) { throw 'NVS erase failed' }
& $python -m esptool --chip esp32s3 --port $device.Port erase-region 0x810000 0x700000
if ($LASTEXITCODE -ne 0) { throw 'SPIFFS erase failed' }
.\tools\flash.ps1 -Board eebadge_v1 -Port $device.Port
```

Then upload deterministic 2-frame and 12-frame packages. Do not issue an erase
or flash command if doctor output does not identify the intended EEBadge.

Verify COMMITTED, loop timing, CRC rejection, disconnect recovery, leaving/re-entering Wallpaper, corrupt-item fallback, static wallpapers, Launcher, buttons, display, RTC, PMIC, and reboot. Record commands and raw outputs in the verification report.

- [ ] **Step 5: Final review and report commit**

```powershell
git status --short --branch
git log --oneline --decorate -8
git diff origin/main...HEAD -- components/bsp_eebadge/bsp_display.c components/ui/images components/ui/pages/ui_page_home.c
git diff --check
```

Expected: no animation-specific change in the inspected main display/static paths, a clean worktree except intentionally excluded build/evidence files, and every claim in the report backed by current output.

```powershell
git add ../docs/reports/2026-08-30-uncompressed-animated-wallpaper-verification.md
git commit -m "docs: record raw wallpaper verification"
```
