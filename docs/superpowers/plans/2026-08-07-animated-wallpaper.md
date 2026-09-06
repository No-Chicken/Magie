# Animated Wallpaper Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add upload, durable storage, gallery cover rendering, and full-screen looping playback for Flutter-preprocessed GIF animations while preserving byte-for-byte Wallpaper Transfer v1 compatibility.

**Architecture:** A new dependency-leaf component parses and decodes the bounded EEPA v1 RGB565 tile-delta format. The existing Wallpaper I/O worker validates and commits v2 uploads; a public BSP animation API owns read-only playback I/O and fixed PSRAM frame slots; typed `app_events` values coordinate playback permission while LVGL remains owned by Controller/View.

**Tech Stack:** C11, PowerShell, ESP-IDF v5.5.4, FreeRTOS, LVGL 9.4.x, NimBLE, NVS, SPIFFS, ESP32-S3, CO5300 RGB565, CMake/MinGW host tests.

## Global Constraints

- Work only on `feature/animated-wallpaper`, based on `landin-dev@42b58821b3ab2f9824b03448c97286295c3a1f6a`.
- Preserve the user's uncommitted `README.md`, `docs/handover/`, and `docs/superpowers/plans/2026-08-07-firmware-development-handover.md`; never stage them accidentally.
- Keep Wallpaper Transfer v1 decoding, encoding, UUIDs, Device Info bytes, security, resume, and golden vectors unchanged.
- EEPA v1 is fixed at 466×466 RGB565_LE, 16×16 tiles, 2–120 frames, 100–12,000 ticks per frame budget, at most 12,000 total ticks, and at most 5,242,880 bytes.
- Static and animated entries share the existing three-custom-entry FIFO capacity.
- UI and business state remain pointer-free; image pixels never cross `app_events`.
- BLE callbacks never call Flash or LVGL; `task_runtime` never handles encoded animation bytes or pixels.
- Only the Controller may use the public BSP animation API; View never reads storage or interprets blob keys.
- Use repository scripts and locked ESP-IDF v5.5.4 only; do not call global `idf.py` or change system PATH.
- Normal build/flash never uses `erase_flash`; preserve NVS, SPIFFS, Owner, preferences, and user wallpapers.
- Write a failing regression test before each minimal implementation. End every task with only that task's files in its commit.
- Do not push or merge to `main`; any push requires explicit user approval after tests, build, hashes, and device results are reported.

---

## File Structure

| Path | Responsibility |
| --- | --- |
| `esp32/components/wallpaper_animation/` | Hardware-independent EEPA parsing, bounds checks, RLE, frame decoding, CRC. |
| `esp32/components/app/services/wallpaper/` | v1/v2 wire codecs, transfer state machine, staging validation, Wallpaper I/O worker. |
| `esp32/components/app/providers/storage/wallpaper/` | Manifest v1/v2 decode, mixed-media repository metadata, FIFO/recovery. |
| `esp32/components/app_events/include/eebadge/events/` | Versioned pointer-free media and playback-permission values. |
| `esp32/components/bsp_eebadge/bsp_wallpaper_animation*` | Read-only cover load, bounded playback worker, PSRAM frame ownership. |
| `esp32/components/ui/apps/wallpaper/` | Gallery-cover/full-screen state, Controller scheduling, View rendering. |
| `esp32/tests/host/` | Pure codec, storage, task, BSP core, and UI lifecycle regression tests. |
| `esp32/tests/architecture/` | Dependency, ownership, protocol compatibility, and resource-bound gates. |
| `docs/protocols/` | Frozen EEPA v1 and Wallpaper Transfer v2 byte contracts. |
| `esp32/tools/wallpaper-animation/` | Non-product fixture/trace/conformance tooling for firmware and Flutter handoff. |

### Task 1: Implement the EEPA v1 format leaf

**Files:**
- Create: `esp32/components/wallpaper_animation/CMakeLists.txt`
- Create: `esp32/components/wallpaper_animation/include/eebadge/wallpaper_animation.h`
- Create: `esp32/components/wallpaper_animation/wallpaper_animation.c`
- Create: `esp32/tests/host/wallpaper_animation_package_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/architecture/component-layering.test.ps1`

**Interfaces:**
- Consumes: caller-owned `wallpaper_animation_source_t.read_at(ctx, offset, bytes, length)` and caller-owned 434,312-byte frame/scratch buffers.
- Produces: `wallpaper_animation_read_header`, `wallpaper_animation_read_frame`, `wallpaper_animation_decode_frame`, and `wallpaper_animation_validate` with no allocation, storage, BLE, BSP, or LVGL dependency.

- [ ] **Step 1: Add a failing host target and golden/adversarial tests**

Add a `wallpaper_animation_package_test` target and tests that construct a two-frame package in memory: frame 0 contains all 900 tiles; frame 1 changes tile 0; both resultant full-frame CRCs are asserted. Include separate cases for bad header CRC, truncated directory, nonzero reserved bytes, overlapping records, zero-tile delta, duplicate/out-of-order tiles, invalid edge pixel count, RLE overrun/underrun, frame CRC mismatch, 121 frames, 12,001 total ticks, and 5,242,881 bytes.

```c
wallpaper_animation_source_t source = memory_source(package, package_length);
wallpaper_animation_header_t header;
assert(wallpaper_animation_read_header(&source, &header) ==
       WALLPAPER_ANIMATION_OK);
assert(header.frame_count == 2U);
assert(wallpaper_animation_validate(
           &source, frame, WALLPAPER_ANIMATION_FRAME_BYTES,
           scratch, sizeof(scratch), NULL) == WALLPAPER_ANIMATION_OK);
package[40] = 1U;
assert(wallpaper_animation_read_header(&source, &header) ==
       WALLPAPER_ANIMATION_RESERVED_NONZERO);
```

- [ ] **Step 2: Run the target and verify the new API is missing**

```powershell
Set-Location C:\Users\landin\Desktop\kingham\EEBadge-fw\esp32
cmake -S tests/host -B .cache/host-tests/animated-wallpaper -G 'MinGW Makefiles' "-DEEBADGE_PROJECT_ROOT=$PWD"
cmake --build .cache/host-tests/animated-wallpaper --target wallpaper_animation_package_test
```

Expected: configure or compile fails because `eebadge/wallpaper_animation.h` and the API do not exist.

- [ ] **Step 3: Add the component contract and minimal decoder**

Define the public bounds and value types exactly once:

```c
#define WALLPAPER_ANIMATION_FRAME_BYTES UINT32_C(434312)
#define WALLPAPER_ANIMATION_MAX_PACKAGE_BYTES UINT32_C(5242880)
#define WALLPAPER_ANIMATION_MAX_FRAMES 120U
#define WALLPAPER_ANIMATION_TILE_COUNT 900U
#define WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES 768U

typedef size_t (*wallpaper_animation_read_at_fn)(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length);

typedef struct {
    wallpaper_animation_read_at_fn read_at;
    void *ctx;
    uint32_t length;
} wallpaper_animation_source_t;

typedef struct {
    uint16_t frame_count;
    uint32_t total_duration_ticks;
    uint32_t payload_offset;
    uint32_t total_length;
} wallpaper_animation_header_t;

typedef struct {
    uint32_t record_offset;
    uint32_t record_length;
    uint16_t duration_ticks;
    uint16_t flags;
    uint16_t changed_tile_count;
    uint32_t decoded_crc32;
} wallpaper_animation_frame_t;
```

Implement checked little-endian reads, CRC-32/ISO-HDLC, exact reads, header/directory canonicalization, sorted tile records, edge dimensions, PackBits literal/repeat decoding, full-keyframe enforcement, delta application, and complete-frame CRC. Decode in place; the caller seeds delta output with the previous full frame.

Extend the component-layering gate so `wallpaper_animation` is a dependency leaf with no ESP-IDF, storage, app, BSP, UI, BLE, or LVGL dependency; permit `app` and `bsp_eebadge` to depend on it in later tasks and add an adversarial fixture proving a storage dependency is rejected.

- [ ] **Step 4: Run the focused test to green**

Run the Step 2 commands, then:

```powershell
& .\.cache\host-tests\animated-wallpaper\wallpaper_animation_package_test.exe
```

Expected: process exits 0 and prints `WALLPAPER_ANIMATION_PACKAGE_TESTS_OK`.

- [ ] **Step 5: Run host/architecture regression and commit**

```powershell
.\tests\run-tests.ps1 -Suite host
.\tests\run-tests.ps1 -Suite architecture
git add components/wallpaper_animation tests/host/wallpaper_animation_package_test.c tests/host/CMakeLists.txt tests/architecture/component-layering.test.ps1
git commit -m "feat: add bounded animated wallpaper format"
```

Expected: both suites report `EEBADGE_TESTS_OK`; commit contains only Task 1 files.

### Task 2: Version mixed-media manifest and repository metadata

**Files:**
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.h`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.c`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.h`
- Modify: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c`
- Modify: `esp32/tests/host/wallpaper_repository_test.c`

**Interfaces:**
- Consumes: existing v1 manifest bytes and `wallpaper_repository_media_t` supplied by a verified commit.
- Produces: dual v1/v2 manifest decode, v2 encode, media metadata on `wallpaper_entry_t`, and `wallpaper_repository_commit_verified_media_staging`.

- [ ] **Step 1: Add failing migration, mixed FIFO, and recovery tests**

Add tests that load the existing v1 golden manifest, assert its entries normalize to static media, commit one animation, reopen from the v1/v2 slots, and verify a mixed set of three custom entries still evicts only the oldest custom item. Corrupt the newer v2 slot and assert recovery selects the older valid v1 slot without deleting referenced static blobs.

```c
wallpaper_repository_media_t animation = {
    .kind = WALLPAPER_MEDIA_ANIMATION,
    .package_version = 1U,
    .frame_count = 2U,
    .duration_ticks = 200U,
};
assert(wallpaper_repository_commit_verified_media_staging(
    &repository, WALLPAPER_REPOSITORY_STAGING_KEY, "Blink",
    package_length, digest, &animation, &item_id));
const wallpaper_entry_t *entry = wallpaper_repository_custom_at(&repository, 2U);
assert(entry->media.kind == WALLPAPER_MEDIA_ANIMATION);
```

- [ ] **Step 2: Run the repository target and verify failure**

```powershell
cmake --build .cache/host-tests/animated-wallpaper --target wallpaper_repository_test
```

Expected: compile fails because `wallpaper_repository_media_t` and the media commit API are missing.

- [ ] **Step 3: Implement manifest v2 without rewriting v1 on open**

Add:

```c
typedef enum {
    WALLPAPER_MEDIA_STATIC = 1,
    WALLPAPER_MEDIA_ANIMATION = 2,
} wallpaper_media_kind_t;

typedef struct {
    uint8_t kind;
    uint8_t package_version;
    uint16_t frame_count;
    uint32_t duration_ticks;
} wallpaper_repository_media_t;
```

Extend each v2 manifest item by exactly eight bytes. Keep an explicit v1 decoder for the existing 1,240-byte serialized record and add a v2 encoder/decoder. Normalize v1 entries to `{STATIC, 0, 1, 0}` in memory. Select the newest valid slot across both versions; write v2 only after a successful repository mutation. Preserve generation ordering, two-slot CRC publication, blob digest checks, item IDs, and canonical blob keys.

- [ ] **Step 4: Add the media-aware commit and keep the static wrapper**

Implement:

```c
bool wallpaper_repository_commit_verified_media_staging(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t length, const uint8_t digest[32],
    const wallpaper_repository_media_t *media, uint32_t *item_id);
```

Retain `wallpaper_repository_commit_verified_staging` as a static-media wrapper so existing v1 call sites and tests remain source-compatible.

- [ ] **Step 5: Run tests and commit**

```powershell
cmake --build .cache/host-tests/animated-wallpaper --target wallpaper_repository_test
& .\.cache\host-tests\animated-wallpaper\wallpaper_repository_test.exe
.\tests\run-tests.ps1 -Suite host
git add components/app/providers/storage/wallpaper/wallpaper_manifest.h components/app/providers/storage/wallpaper/wallpaper_manifest.c components/app/providers/storage/wallpaper/wallpaper_repository.h components/app/providers/storage/wallpaper/wallpaper_repository.c tests/host/wallpaper_repository_test.c
git commit -m "feat: persist mixed wallpaper media metadata"
```

Expected: repository and host suites pass; the commit contains no protocol or UI changes.

### Task 3: Add Wallpaper Transfer v2 and Capabilities codecs

**Files:**
- Modify: `esp32/components/app/services/wallpaper/wallpaper_protocol.h`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_protocol.c`
- Modify: `esp32/tests/host/wallpaper_protocol_test.c`

**Interfaces:**
- Consumes: packed Control/Data bytes for protocol versions 1 and 2.
- Produces: versioned value objects, v1/v2 Status encoding, and exact 32-byte Capabilities encoding.

- [ ] **Step 1: Freeze v1 and add failing v2 golden tests**

Keep every existing v1 golden array unchanged. Add tests for exact Capabilities bytes, v2 QUERY, the 68+name-byte v2 BEGIN frame, v2 Status, wrong version/opcode/characteristic, malformed UTF-8, reserved bytes, and resource-bound metadata.

```c
wallpaper_control_frame_t control = {0};
assert(wallpaper_protocol_decode_control(v2_begin, sizeof(v2_begin), &control) ==
       WALLPAPER_PROTOCOL_OK);
assert(control.version == WALLPAPER_PROTOCOL_VERSION_V2);
assert(control.body.begin.media_kind == WALLPAPER_PROTOCOL_MEDIA_ANIMATION);
assert(control.body.begin.frame_count == 2U);
assert(control.body.begin.total_duration_ticks == 200U);
assert(wallpaper_protocol_encode_capabilities(bytes, sizeof(bytes)) == 32U);
```

- [ ] **Step 2: Run the protocol target and verify failure**

```powershell
cmake --build .cache/host-tests/animated-wallpaper --target wallpaper_protocol_test
```

Expected: compile fails on the missing v2 constants, fields, and Capabilities encoder.

- [ ] **Step 3: Implement version-dispatched codecs**

Replace the single version constant with explicit `WALLPAPER_PROTOCOL_VERSION_V1` and `_V2`. Define the wire-local enum `WALLPAPER_PROTOCOL_MEDIA_STATIC=1` and `WALLPAPER_PROTOCOL_MEDIA_ANIMATION=2`; do not include repository headers from the codec. Add `version` and animation metadata to decoded values and `wallpaper_status_frame_t`; use that field during Status encoding. Parse v1 through the unchanged validation path. Parse v2 BEGIN exactly as the approved 56-byte fixed payload plus name. Keep DATA payload bytes and CRC behavior identical across versions.

Expose:

```c
#define WALLPAPER_CAPABILITIES_BYTES 32U
size_t wallpaper_protocol_encode_capabilities(
    uint8_t *output, size_t capacity);
```

Add stable errors `UNSUPPORTED_MEDIA=0x000F`, `INVALID_ANIMATION=0x0010`, and `RESOURCE_LIMIT=0x0011`. Encoding failure must leave output unchanged.

- [ ] **Step 4: Run focused and full host tests**

```powershell
cmake --build .cache/host-tests/animated-wallpaper --target wallpaper_protocol_test
& .\.cache\host-tests\animated-wallpaper\wallpaper_protocol_test.exe
.\tests\run-tests.ps1 -Suite host
```

Expected: v1 and v2 golden vectors pass; host suite stays green.

- [ ] **Step 5: Commit**

```powershell
git add components/app/services/wallpaper/wallpaper_protocol.h components/app/services/wallpaper/wallpaper_protocol.c tests/host/wallpaper_protocol_test.c
git commit -m "feat: define animated wallpaper transfer v2"
```

### Task 4: Extend the transfer state machine with media validation and playback BUSY

**Files:**
- Modify: `esp32/components/app/services/wallpaper/wallpaper_transfer_service.h`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_transfer_service.c`
- Modify: `esp32/tests/host/wallpaper_transfer_service_test.c`

**Interfaces:**
- Consumes: versioned `wallpaper_begin_frame_t`, a media validator port, and a playback-active gate.
- Produces: v1 static and v2 animation transfers through the same window/resume state machine.

- [ ] **Step 1: Add failing state-machine tests**

Cover v1 regression, v2 begin/data/query/commit, validator result mapping, metadata mismatch, exact duplicate DATA, five-minute resume, v2 Status version, playback-active BEGIN returning BUSY, and QUERY/ABORT remaining legal during playback.

```c
wallpaper_transfer_service_set_playback_active(&service, true);
wallpaper_transfer_result_t busy = wallpaper_transfer_service_begin(
    &service, owner, transfer_id, &animation_begin, now);
assert(busy.status.error_code == WALLPAPER_ERROR_BUSY);
assert(storage.begin_calls == 0U);
assert(wallpaper_transfer_service_query(
           &service, owner, transfer_id, now).status_ready);
```

- [ ] **Step 2: Run and verify failure**

```powershell
cmake --build .cache/host-tests/animated-wallpaper --target wallpaper_transfer_service_test
```

Expected: compile fails because the validator contract and playback setter do not exist.

- [ ] **Step 3: Add bounded validation and metadata contracts**

Add media fields to `wallpaper_commit_metadata_t` and add this port callback:

```c
typedef enum {
    WALLPAPER_MEDIA_VALID = 0,
    WALLPAPER_MEDIA_INVALID,
    WALLPAPER_MEDIA_RESOURCE_LIMIT,
    WALLPAPER_MEDIA_IO,
    WALLPAPER_MEDIA_INTERNAL,
} wallpaper_media_validation_result_t;

wallpaper_media_validation_result_t (*validate_media)(
    void *ctx, const wallpaper_commit_metadata_t *metadata);
```

For v1, require the existing exact static fields and skip EEPA validation. For v2, require EEPA metadata and invoke `validate_media` only after full-length SHA-256 succeeds and before storage commit. Map results to the stable v2 errors without deleting existing entries.

- [ ] **Step 4: Add the playback gate without changing resume state**

Implement `wallpaper_transfer_service_set_playback_active(service, active)`. When active, only new BEGIN is BUSY. Do not abort an existing staging transfer, change QUERY/ABORT, consume window credits, or reset the five-minute disconnect timer.

- [ ] **Step 5: Run tests and commit**

```powershell
cmake --build .cache/host-tests/animated-wallpaper --target wallpaper_transfer_service_test
& .\.cache\host-tests\animated-wallpaper\wallpaper_transfer_service_test.exe
.\tests\run-tests.ps1 -Suite host
git add components/app/services/wallpaper/wallpaper_transfer_service.h components/app/services/wallpaper/wallpaper_transfer_service.c tests/host/wallpaper_transfer_service_test.c
git commit -m "feat: validate animated wallpaper transfers"
```

### Task 5: Carry media metadata and playback permission through worker/task/app_events

**Files:**
- Modify: `esp32/components/app_events/include/eebadge/events/ui_state.h`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_command.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.c`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_io_worker.c`
- Modify: `esp32/components/app/CMakeLists.txt`
- Modify: `esp32/tests/host/app_events_test.c`
- Modify: `esp32/tests/host/domain_models_test.c`
- Modify: `esp32/tests/host/wallpaper_transfer_service_test.c`
- Modify: `esp32/tests/architecture/wallpaper-value-contract.test.ps1`

**Interfaces:**
- Consumes: repository media metadata, UI playback request/stop commands, EEPA validator, transfer playback gate.
- Produces: pointer-free item media values and sequence-matched playback permission state.

- [ ] **Step 1: Add failing value and task-handshake tests**

Raise `APP_UI_MSG_VERSION` and `APP_UI_COMMAND_VERSION`. Add tests asserting exact media values survive queue copies, an animation request during idle yields one permission result, an active transfer denies it, duplicate request sequence is idempotent, STOP and CLOSE clear the gate, and late permission from an old session is ignored.

```c
command.type = APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST;
command.sequence = 41U;
command.payload.wallpaper_item.item_id = animation_id;
assert(task_wallpaper_handle_command(&task, &command, now));
assert(take_command(&task).type == TASK_WALLPAPER_WORKER_PLAYBACK_START);
assert(state.playback_request_sequence == 41U);
assert(state.playback_permission == APP_UI_WALLPAPER_PLAYBACK_ALLOWED);
```

- [ ] **Step 2: Run event/domain/architecture tests and verify failure**

```powershell
.\tests\host\app-events-host.test.ps1
.\tests\architecture\wallpaper-value-contract.test.ps1
```

Expected: compile or contract failure on missing media/playback fields and command IDs.

- [ ] **Step 3: Add pointer-free media and permission values**

Add `media_kind`, `package_version`, `frame_count`, and `duration_ticks` to `app_ui_wallpaper_item_t`. Add `playback_item_id`, `playback_request_sequence`, and a small `app_ui_wallpaper_playback_permission_t` enum to Wallpaper state. Add `APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST` and `_STOP`; reuse the existing value-owned `wallpaper_item.item_id` payload. Move the UI-only `APP_UI_WALLPAPER_ERROR_DELETE_FAILED` from `0x000F` to `0x8001`, add `APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE=0x8002`, and reserve `0x000F..0x0011` for unambiguous v2 wire-error mapping.

- [ ] **Step 4: Implement the worker handshake and validator adapter**

Add worker commands `PLAYBACK_START`/`PLAYBACK_STOP` and result `PLAYBACK_GATE`. The I/O worker sets `wallpaper_transfer_service_set_playback_active(true)` only after confirming no staging transfer and the item is an available animation. It returns `{item_id, request_sequence, allowed}`. STOP, RADIO_STOP, CLOSE_APP, session epoch replacement, and worker teardown always clear the gate.

Implement `validate_media` by allocating one 434,312-byte PSRAM work frame plus a 768-byte bounded scratch buffer, adapting staging reads to `wallpaper_animation_source_t`, calling `wallpaper_animation_validate`, releasing both buffers on every path, and mapping its result. Commit animation metadata through `wallpaper_repository_commit_verified_media_staging`.

- [ ] **Step 5: Run tests and commit**

```powershell
.\tests\host\app-events-host.test.ps1
.\tests\architecture\wallpaper-value-contract.test.ps1
.\tests\architecture\wallpaper-ble-layering.test.ps1
git add components/app_events/include/eebadge/events/ui_state.h components/app_events/include/eebadge/events/ui_command.h components/app/tasks/task_wallpaper.h components/app/tasks/task_wallpaper.c components/app/services/wallpaper/wallpaper_io_worker.c components/app/CMakeLists.txt tests/host/app_events_test.c tests/host/domain_models_test.c tests/host/wallpaper_transfer_service_test.c tests/architecture/wallpaper-value-contract.test.ps1
git commit -m "feat: coordinate animated wallpaper playback"
```

Expected: value, task, worker, and layering tests pass; no pointer or pixel is added to `app_events`.

### Task 6: Publish v2 Capabilities without changing v1 Device Info

**Files:**
- Modify: `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.h`
- Modify: `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.c`
- Create: `esp32/tests/architecture/wallpaper-v2-gatt.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-ble-review.test.ps1`

**Interfaces:**
- Consumes: `wallpaper_protocol_encode_capabilities` and versioned 32-byte Status frames.
- Produces: encrypted+MITM read-only `A7E50005-...-E001` Capabilities and unchanged v1 GATT surface.

- [ ] **Step 1: Add a failing GATT source contract**

The test must assert all five original UUID byte arrays are unchanged, `k_device_info` remains exactly `EEPaki Wallpaper Transfer v1`, the new UUID is present once, its value is generated through the production codec, and its access callback requires authenticated Owner access like Device Info.

```powershell
Assert-Contains $source 'static const char k_device_info[] = "EEPaki Wallpaper Transfer v1";'
Assert-Contains $source 'wallpaper_protocol_encode_capabilities('
Assert-Contains $source 'k_capabilities_uuid'
```

- [ ] **Step 2: Run the new test and verify failure**

```powershell
.\tests\architecture\wallpaper-v2-gatt.test.ps1
```

Expected: FAIL because Capabilities UUID/characteristic is absent.

- [ ] **Step 3: Add the characteristic and version-aware Status publication**

Add `capabilities_value_handle` and a fixed 32-byte value. Encode it during transport initialization and fail startup if encoding is not exactly 32. Add the read-only characteristic after Device Info. Keep advertising payload, service UUID, security callbacks, owner fencing, Status length, notification behavior, and Device Info string unchanged. Publish the Status bytes exactly as supplied by the versioned production encoder.

- [ ] **Step 4: Run BLE and architecture suites, then commit**

```powershell
.\tests\architecture\wallpaper-v2-gatt.test.ps1
.\tests\architecture\wallpaper-ble-review.test.ps1
.\tests\run-tests.ps1 -Suite architecture
git add components/app/providers/ble/wallpaper/wallpaper_ble_transport.h components/app/providers/ble/wallpaper/wallpaper_ble_transport.c tests/architecture/wallpaper-v2-gatt.test.ps1 tests/architecture/wallpaper-ble-review.test.ps1
git commit -m "feat: advertise animated wallpaper capability"
```

### Task 7: Implement the bounded BSP animation player

**Files:**
- Create: `esp32/components/bsp_eebadge/include/bsp_wallpaper_animation.h`
- Create: `esp32/components/bsp_eebadge/bsp_wallpaper_animation_core.h`
- Create: `esp32/components/bsp_eebadge/bsp_wallpaper_animation_core.c`
- Create: `esp32/components/bsp_eebadge/bsp_wallpaper_animation.c`
- Modify: `esp32/components/bsp_eebadge/CMakeLists.txt`
- Create: `esp32/tests/host/wallpaper_animation_player_test.c`
- Modify: `esp32/tests/host/fakes/fake_runtime.c`
- Modify: `esp32/tests/host/fakes/include/fake_runtime.h`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/bsp/display-performance.test.ps1`
- Modify: `esp32/tests/architecture/project-structure.test.ps1`
- Modify: `docs/architecture/firmware-architecture.md`

**Interfaces:**
- Consumes: canonical animation blob key and the public EEPA decoder.
- Produces: asynchronous cover load/start/poll/release/stop API with three fixed PSRAM frame slots and no LVGL calls from the worker.

- [ ] **Step 1: Add failing slot, generation, timing, and cleanup tests**

Test three-slot ownership, first-frame cover decode, ready-frame polling, release-before-reuse, generation fencing, loop reset, underrun hold, read/CRC failure, allocation failure at each slot, task-create failure, repeated stop, and stop during an active read. Fake runtime must count allocations, frees, task creation/deletion, reads, and live slots.

```c
bsp_wallpaper_animation_player_t *player = NULL;
assert(bsp_wallpaper_animation_start("wp_00000001.bin", 7U, &player) == ESP_OK);
assert(!bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
fake_runtime_complete_decode();
assert(bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
assert(frame.generation == 7U && frame.sequence == 1U);
bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);
bsp_wallpaper_animation_request_stop(player);
assert(fake_runtime_live_allocations() == 0U);
```

- [ ] **Step 2: Run the BSP player target and verify failure**

```powershell
cmake -S tests/host -B .cache/host-tests/animated-wallpaper -G 'MinGW Makefiles' "-DEEBADGE_PROJECT_ROOT=$PWD"
cmake --build .cache/host-tests/animated-wallpaper --target wallpaper_animation_player_test
```

Expected: compile fails because the BSP animation API/core do not exist.

- [ ] **Step 3: Implement the pure slot/timeline core**

Expose public values without exposing task or storage internals:

```c
typedef struct bsp_wallpaper_animation_player bsp_wallpaper_animation_player_t;

typedef struct {
    const lv_image_dsc_t *descriptor;
    uint32_t generation;
    uint32_t sequence;
    uint16_t duration_ticks;
    uint8_t slot;
} bsp_wallpaper_animation_frame_t;

esp_err_t bsp_wallpaper_animation_cover_load(
    const char *blob_key, bsp_wallpaper_image_t *cover);
esp_err_t bsp_wallpaper_animation_start(
    const char *blob_key, uint32_t generation,
    bsp_wallpaper_animation_player_t **player);
bool bsp_wallpaper_animation_poll_frame(
    bsp_wallpaper_animation_player_t *player, uint64_t now_us,
    bsp_wallpaper_animation_frame_t *frame);
void bsp_wallpaper_animation_release_frame(
    bsp_wallpaper_animation_player_t *player,
    uint8_t slot, uint32_t sequence);
void bsp_wallpaper_animation_request_stop(
    bsp_wallpaper_animation_player_t *player);
bool bsp_wallpaper_animation_take_stopped(
    bsp_wallpaper_animation_player_t *player,
    bsp_wallpaper_animation_diagnostics_t *diagnostics);
void bsp_wallpaper_animation_destroy(
    bsp_wallpaper_animation_player_t *player);
```

The core owns slot state and tick-to-microsecond remainder accumulation. It never reads storage or calls LVGL. Update the permanent architecture contract and project-structure gate to distinguish the existing read/write Wallpaper I/O worker from the read-only, full-screen-scoped BSP decode worker; the latter may exist only behind the public BSP animation API and must terminate on preview stop.

- [ ] **Step 4: Implement the platform wrapper and resource cleanup**

Validate canonical blob keys, open read-only storage, parse the directory, allocate exactly three PSRAM frames plus bounded metadata/scratch, and create one worker only while playing. Decode sequentially; copy the current complete frame into the decode slot before applying a delta. The worker may publish only READY slots and diagnostics. All errors request stop and preserve the last displayed descriptor. Do not call `lv_*` in the worker.

- [ ] **Step 5: Run BSP/host tests and commit**

```powershell
cmake --build .cache/host-tests/animated-wallpaper --target wallpaper_animation_player_test
& .\.cache\host-tests\animated-wallpaper\wallpaper_animation_player_test.exe
.\tests\run-tests.ps1 -Suite bsp
.\tests\run-tests.ps1 -Suite host
git add components/bsp_eebadge/include/bsp_wallpaper_animation.h components/bsp_eebadge/bsp_wallpaper_animation_core.h components/bsp_eebadge/bsp_wallpaper_animation_core.c components/bsp_eebadge/bsp_wallpaper_animation.c components/bsp_eebadge/CMakeLists.txt tests/host/wallpaper_animation_player_test.c tests/host/fakes/fake_runtime.c tests/host/fakes/include/fake_runtime.h tests/host/CMakeLists.txt tests/bsp/display-performance.test.ps1 tests/architecture/project-structure.test.ps1 ../docs/architecture/firmware-architecture.md
git commit -m "feat: add bounded wallpaper animation player"
```

### Task 8: Add gallery-cover and full-screen animation UI lifecycle

**Files:**
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/lvgl-ownership.test.ps1`
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`

**Interfaces:**
- Consumes: pointer-free item media metadata, sequence-matched playback permission, public BSP player frames.
- Produces: static gallery cover, tap-to-preview playback, tap/confirmed-hold return to gallery, and deterministic cancellation.

- [ ] **Step 1: Add failing UI interaction and lifetime tests**

Test that animation items use the cover API during cache warmup; static items keep the existing image API; gallery timers do not poll animation frames; a clean click requests playback; permission for the wrong item/sequence is ignored; matched permission starts once; frame replacement releases the previous slot only after draw completion; click or confirmed hold in preview returns to gallery; leave/destroy/direct exit stop playback; late frames cannot recreate View; failure shows the cover and error text; five open/close cycles have balanced allocations/timers.

```c
send_animation_state(animation_id, APP_UI_WALLPAPER_PLAYBACK_NONE, 0U);
click_current_wallpaper();
assert(command_count(APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) == 1U);
send_playback_permission(animation_id, request_sequence,
                         APP_UI_WALLPAPER_PLAYBACK_ALLOWED);
assert(fake_bsp_animation_start_count() == 1U);
complete_frame_draw();
assert(fake_bsp_released_sequence() == previous_sequence);
```

- [ ] **Step 2: Run UI/architecture tests and verify failure**

```powershell
.\tests\host\app-events-host.test.ps1
.\tests\architecture\launcher-wallpaper-layering.test.ps1
.\tests\architecture\lvgl-ownership.test.ps1
```

Expected: compile or contract failure because media-aware cache, preview mode, and BSP player fakes are absent.

- [ ] **Step 3: Make cache warmup media-aware**

Add media metadata to `wallpaper_cache_entry_t`. For animation entries call `bsp_wallpaper_animation_cover_load`; keep the existing immutable built-in and static custom load path unchanged. Retain stable item IDs, generation cancellation, one-at-a-time async warmup, and borrowed descriptor replacement ordering.

- [ ] **Step 4: Add explicit gallery/preview View modes**

Add `WALLPAPER_VIEW_MODE_GALLERY` and `WALLPAPER_VIEW_MODE_PREVIEW`. A clean CLICKED event in gallery invokes `preview_request`; preview hides gallery labels/delete affordances and disables horizontal/delete gestures. A clean click in preview invokes `preview_close`. A completed long hold in preview closes preview first; only a completed hold from gallery returns to Launcher, matching the architecture contract.

- [ ] **Step 5: Add Controller playback scheduling and teardown**

On preview request post `APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST` with item ID and command sequence. Start BSP only after a matching permission snapshot. Poll frames from an LVGL timer, bind ready descriptors, and release the prior slot from the View's draw-complete callback. On close/leave/destroy/identity replacement, cancel the timer, advance generation, request BSP stop, post `PLAYBACK_STOP`, detach the View, and asynchronously destroy the player after `take_stopped` succeeds. Failed start/decode retains the cover and renders `Animation unavailable`.

- [ ] **Step 6: Run tests and commit**

```powershell
.\tests\host\app-events-host.test.ps1
.\tests\run-tests.ps1 -Suite architecture
.\tests\run-tests.ps1 -Suite host
git add components/ui/apps/wallpaper/wallpaper_controller.h components/ui/apps/wallpaper/wallpaper_controller.c components/ui/apps/wallpaper/wallpaper_view.h components/ui/apps/wallpaper/wallpaper_view.c tests/host/fakes/include/lvgl.h tests/host/fakes/fake_lvgl.c tests/host/app_interaction_bindings_test.c tests/architecture/launcher-wallpaper-layering.test.ps1 tests/architecture/lvgl-ownership.test.ps1 tests/architecture/simulator-interaction-parity.test.ps1
git commit -m "feat: play animated wallpapers in fullscreen"
```

Expected: no gallery playback, exactly one start per permission, deterministic stop/release, and all existing static interactions remain green.

### Task 9: Freeze protocol docs, fixtures, and Flutter handoff tooling

**Files:**
- Create: `docs/protocols/wallpaper-animation-package-v1.md`
- Create: `docs/protocols/wallpaper-transfer-v2.md`
- Create: `docs/handover/2026-08-07-animated-wallpaper-flutter-handoff.md`
- Create: `esp32/tools/wallpaper-animation/README.md`
- Create: `esp32/tools/wallpaper-animation/eepa_conformance.py`
- Create: `esp32/tools/wallpaper-animation/ble_upload.ps1`
- Create: `esp32/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin`
- Create: `esp32/tests/fixtures/wallpaper-animation/eepa-bad-frame-crc.bin`
- Create: `esp32/tests/fixtures/wallpaper-animation/eepa-bad-rle.bin`
- Create: `esp32/tests/fixtures/wallpaper-animation/transfer-v2-golden.json`
- Modify: `esp32/tools/README.md`
- Modify: `esp32/tests/porting/source-integrity.test.ps1`

**Interfaces:**
- Consumes: production format/protocol constants and golden vectors from Tasks 1 and 3.
- Produces: byte-exact Flutter implementation contract plus deterministic package/trace verification without Flutter product UI.

- [ ] **Step 1: Add a failing documentation/fixture consistency gate**

Extend source-integrity checks to require all documents and fixtures, verify their SHA-256 values recorded in the handoff, run `eepa_conformance.py inspect` on each fixture, and compare generated v2 frames against `transfer-v2-golden.json`.

```powershell
python tools/wallpaper-animation/eepa_conformance.py inspect tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin
python tools/wallpaper-animation/eepa_conformance.py verify-trace tests/fixtures/wallpaper-animation/transfer-v2-golden.json
```

Expected before files exist: source-integrity test fails with a missing required path.

- [ ] **Step 2: Write the two frozen byte contracts**

Copy every approved offset, size, little-endian rule, CRC-32/ISO-HDLC parameter, SHA input, timebase, resource limit, state transition, retry rule, error code, and golden vector from the design and production tests. State that v1 remains frozen and Device Info remains exactly `EEPaki Wallpaper Transfer v1`.

- [ ] **Step 3: Implement deterministic conformance commands**

The standard-library-only Python tool must expose:

```text
eepa_conformance.py build-fixture --output <path>
eepa_conformance.py inspect <path>
eepa_conformance.py make-trace --package <path> --output <json>
eepa_conformance.py verify-trace <json>
```

`inspect` must independently parse bounds/RLE/CRCs and exit nonzero for invalid fixtures. `make-trace` emits Capabilities, QUERY, BEGIN, DATA, QUERY, and COMMIT hex frames with deterministic transfer ID/chunk size; it does not implement Flutter UI or silently relax firmware limits.

Implement `ble_upload.ps1` as a non-product Windows WinRT GATT client with this exact entrypoint:

```powershell
.\tools\wallpaper-animation\ble_upload.ps1 -DeviceName EEPaki -Package .\tests\fixtures\wallpaper-animation\eepa-two-frame-valid.bin -WallpaperName Blink
```

It discovers the frozen service and Capabilities UUID, relies on the operating-system MITM pairing UI, verifies Capabilities CRC and limits, derives payload size from the negotiated GATT session PDU, follows logical-window Status notifications, performs QUERY resume, sends exact v2 BEGIN/DATA/COMMIT frames, and fails nonzero on every stable error. A `-DryRunTrace <path>` mode must emit the same deterministic frame JSON used by `verify-trace`, allowing automated testing without a radio.

- [ ] **Step 4: Write the Flutter interaction handoff**

Specify GIF disposal/compositing, black transparency, center-crop/resize, 1200 Hz resampling, unchanged-frame merging, RGB565 conversion, tile/RLE canonicalization, 5 MiB preflight, capability discovery, pairing, MTU/window flow, progress, resume, BUSY behavior, stable-error copy, and acceptance cases. Include fixture hashes and exact commands for the Flutter engineer.

- [ ] **Step 5: Run gates and commit**

```powershell
Set-Location C:\Users\landin\Desktop\kingham\EEBadge-fw\esp32
.\tests\porting\source-integrity.test.ps1
.\tests\run-tests.ps1 -Suite porting
.\tools\wallpaper-animation\ble_upload.ps1 -DeviceName EEPaki -Package .\tests\fixtures\wallpaper-animation\eepa-two-frame-valid.bin -WallpaperName Blink -DryRunTrace .\.cache\wallpaper-animation-trace.json
git diff --check
Set-Location ..
git add docs/protocols/wallpaper-animation-package-v1.md docs/protocols/wallpaper-transfer-v2.md docs/handover/2026-08-07-animated-wallpaper-flutter-handoff.md esp32/tools/wallpaper-animation esp32/tools/README.md esp32/tests/fixtures/wallpaper-animation esp32/tests/porting/source-integrity.test.ps1
git commit -m "docs: hand off animated wallpaper protocol"
```

Expected: fixture hashes, production vectors, documentation, and conformance output agree.

### Task 10: Run full verification, clean build, and non-erasing device acceptance

**Files:**
- Modify only if evidence reveals a scoped defect: files from Tasks 1–9 and their direct tests.
- Record evidence locally: `esp32/artifacts/build-manifest.json` and monitor logs produced by repository scripts; do not commit generated artifacts unless existing policy requires it.

**Interfaces:**
- Consumes: the complete animated-wallpaper implementation and connected target on the verified COM port.
- Produces: current test/build hashes, non-erasing flash evidence, device behavior results, and known-risk report.

- [ ] **Step 1: Verify branch and diff hygiene**

```powershell
Set-Location C:\Users\landin\Desktop\kingham\EEBadge-fw
git branch --show-current
git diff --check
git status --short --branch
```

Expected: branch is `feature/animated-wallpaper`; only intentional task files plus preserved handover/README changes are present.

- [ ] **Step 2: Run the entire automated suite**

```powershell
Set-Location C:\Users\landin\Desktop\kingham\EEBadge-fw\esp32
.\tools\bootstrap.ps1
.\tools\doctor.ps1 -Port COM3
.\tests\run-tests.ps1 -Suite all
```

Expected: `EEBADGE_TESTS_OK suite=all` with the new count and zero failures; doctor identifies the expected ESP32-S3 target.

- [ ] **Step 3: Run a locked clean build and record manifest hashes**

```powershell
.\tools\build.ps1 -Clean
Get-Content -LiteralPath .\artifacts\build-manifest.json -Raw
```

Expected: clean ESP-IDF v5.5.4 build succeeds; manifest source commit matches the current branch and binds every flash artifact by size and SHA-256.

- [ ] **Step 4: Flash without erasing and capture boot evidence**

```powershell
.\tools\flash.ps1 -Port COM3
.\tools\monitor.ps1 -Port COM3
```

Expected: no `erase_flash`; boot reason is recorded; existing Owner/static wallpapers survive; no blue screen, reset loop, PSRAM allocation failure, or storage format occurs.

- [ ] **Step 5: Execute physical static and animated acceptance**

Verify in order:

1. Existing Flutter v1 uploads a static wallpaper; display, delete, reboot recovery, and protocol bytes remain valid.
2. A representative valid EEPA trace/package is transferred through the v2 conformance path; gallery shows only its first frame.
3. Click enters preview; animation runs for at least two loops at representative 12 FPS with no sustained underrun.
4. Click/confirmed hold returns to gallery first frame; five enter/exit cycles show balanced task/timer/PSRAM diagnostics.
5. Upload-active preview request is denied without blanking; playback-active BEGIN returns BUSY; QUERY/ABORT remain usable.
6. Disconnect and resume within five minutes; cold reboot and physical power cycle preserve and replay the committed animation.
7. Left/right gallery gestures, delete, empty gallery, long-hold exit, 466×466 round boundary, touch, labels, and static neighbors remain correct.

- [ ] **Step 6: Fix only evidence-backed defects with a red regression**

For each defect, first add the smallest failing automated test in the owning Task's test file, run it to observe failure, patch the owning component only, rerun the focused test, then rerun `run-tests.ps1 -Suite all` and `build.ps1 -Clean`. Do not erase Flash or weaken an assertion to obtain green.

- [ ] **Step 7: Final verification commit and handoff report**

```powershell
Set-Location C:\Users\landin\Desktop\kingham\EEBadge-fw
git diff --check
git status --short --branch
git log --oneline landin-dev..HEAD
```

If Task 10 required source/test fixes, commit only those fixes with a behavior-specific message. Report commit list, changed-file scope, all-suite count, build manifest SHA-256 values, firmware SHA-256, COM port/device identity, physical results, preserved user data, underrun/resource diagnostics, and known risks. Do not push until the user explicitly authorizes it.

## Plan Self-Review

- Tasks 1–4 cover the EEPA and v2 byte contracts, bounds, golden vectors, transfer compatibility, resume, errors, and playback BUSY semantics.
- Tasks 2 and 5 cover manifest v1/v2 migration, mixed-media FIFO, recovery, value-only metadata, and sequence-matched permission.
- Tasks 7–8 cover first-frame gallery behavior, full-screen-only looping, fixed PSRAM ownership, LVGL context, errors, retries, and deterministic teardown.
- Task 9 covers all required Flutter handoff documents, fixtures, hashes, canonical preprocessing, interaction, and retry behavior without changing Flutter product code.
- Task 10 covers full regression, locked clean build, manifest-bound non-erasing flash, static v1 compatibility, live animation behavior, cold/power restart, gestures, leaks, and reporting.
- Completeness scan target: this plan contains no deferred marker, unnamed path, unresolved field, or unspecified command argument.
- Type consistency target: `wallpaper_repository_media_t`, versioned protocol fields, playback request sequence, BSP frame slot/sequence, and EEPA tick units have one spelling and one owner throughout.
