# Wallpaper BLE Transfer and Flash Repository Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver an authenticated BLE wallpaper upload path, an atomic persistent FIFO repository, and a four-entry firmware gallery with one immutable built-in image and three current custom entries.

**Architecture:** A pure protocol codec and transfer state machine sit behind narrow transport and storage ports. NimBLE callbacks enqueue bounded messages to a Wallpaper I/O worker; the worker validates and commits through a generic storage component, then publishes value-only state to the existing business task. UI receives only typed metadata, and custom RGB565 pixels are loaded through a BSP image-buffer API backed by PSRAM.

**Tech Stack:** ESP-IDF 5.5.4, NimBLE peripheral/GATT server, NVS, SPIFFS, mbedTLS SHA-256, CRC32, FreeRTOS queues, PSRAM, LVGL 9, C11 host fakes, Dart-compatible byte golden vectors.

## Global Constraints

- Work only in `C:/EEBadge-fw` on `feature/eebadge-firmware-port`.
- Do not modify `C:/Users/landin/Desktop/kingham/EEPaki/simulator` or `apps/mobile`.
- Do not push any remote.
- The firmware protocol document is authoritative for the Flutter engineer.
- Advertise only while Wallpaper is open.
- Require LE Secure Connections, MITM, one persistent Owner, and encrypted GATT.
- Preserve owner bond and committed images across ordinary firmware upgrades.
- Use no BLE slot identifiers; repository count/capacity and item IDs are dynamic.
- Current gallery capacity is one built-in plus three custom FIFO entries.
- BLE callbacks, storage code, and worker tasks must never call LVGL.
- Do not stream image pixels through `app_events`.
- Every task starts RED, becomes GREEN, receives an independent review, and commits only its scoped files.

---

### Task 1: Freeze the byte-level Wallpaper Transfer v1 contract

**Files:**
- Create: `docs/protocols/wallpaper-transfer-v1.md`
- Create: `esp32/components/app/services/wallpaper/wallpaper_protocol.h`
- Create: `esp32/components/app/services/wallpaper/wallpaper_protocol.c`
- Create: `esp32/tests/host/wallpaper_protocol_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`

**Interfaces:**

```c
typedef enum {
    WALLPAPER_OP_BEGIN = 0x01,
    WALLPAPER_OP_QUERY = 0x02,
    WALLPAPER_OP_COMMIT = 0x03,
    WALLPAPER_OP_ABORT = 0x04,
    WALLPAPER_OP_ACCEPTED = 0x81,
    WALLPAPER_OP_PROGRESS = 0x82,
    WALLPAPER_OP_COMMITTED = 0x83,
    WALLPAPER_OP_ABORTED = 0x84,
    WALLPAPER_OP_ERROR = 0xFF
} wallpaper_opcode_t;

wallpaper_protocol_result_t wallpaper_protocol_decode_control(
    const uint8_t *bytes, size_t length, wallpaper_control_frame_t *output);
wallpaper_protocol_result_t wallpaper_protocol_decode_data(
    const uint8_t *bytes, size_t length, wallpaper_data_frame_t *output);
size_t wallpaper_protocol_encode_status(
    const wallpaper_status_frame_t *status, uint8_t *output, size_t capacity);
```

Decoded frames contain bounded values and spans into caller-owned input only;
the codec does not allocate, access BLE, or access storage.

- [ ] **Step 1: Write failing byte-vector tests**

Cover little-endian header parsing, every opcode, `BEGIN` at name lengths 0 and
63, the canonical format, DATA boundaries, invalid magic/version/length,
reserved nonzero, truncated frames, integer overflow, and output-buffer limits.

Add fixed hexadecimal vectors for:

```text
BEGIN transfer_id=0x01020304, name="A"
ACCEPTED next_offset=0
DATA offset=0, payload=01 02 03 04, CRC32 fixed by test
PROGRESS next_offset=4
QUERY, COMMIT, COMMITTED item_id=0x11223344, ABORT
each stable v1 error code
```

- [ ] **Step 2: Run the focused host test and verify RED**

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
```

Expected: protocol files and host target do not exist.

- [ ] **Step 3: Implement the allocation-free codec**

Validate all arithmetic before using offsets. Accept exactly:

```text
width 466
height 466
stride 932
pixel_format 1 (RGB565_LE)
total_length 434312
name UTF-8 byte length 0..63
```

Define numeric error values for every error in the approved design. Keep UUIDs,
frame layouts, status fields, flow-control rules, and the five-minute resume
limit in the public Markdown contract.

- [ ] **Step 4: Share golden vectors with Flutter without Dart code**

In the protocol document, include byte offsets, hexadecimal vectors, CRC32
definition, SHA-256 definition, ATT-MTU payload formula, idempotent duplicate
rule, invalid-offset response, sequence diagram, and retry table. Do not edit
the Flutter project.

- [ ] **Step 5: Run tests and commit**

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
git diff --check
git add -- docs/protocols/wallpaper-transfer-v1.md `
  esp32/components/app/services/wallpaper/wallpaper_protocol.c `
  esp32/components/app/services/wallpaper/wallpaper_protocol.h `
  esp32/tests/host/wallpaper_protocol_test.c `
  esp32/tests/host/CMakeLists.txt
git commit -m "docs: define wallpaper transfer v1"
```

---

### Task 2: Add a generic persistent storage leaf and repository ports

**Files:**
- Create: `esp32/components/eebadge_storage/CMakeLists.txt`
- Create: `esp32/components/eebadge_storage/include/eebadge/storage.h`
- Create: `esp32/components/eebadge_storage/storage_spiffs.c`
- Create: `esp32/components/eebadge_storage/storage_nvs.c`
- Create: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.h`
- Create: `esp32/components/app/providers/storage/wallpaper/wallpaper_repository.c`
- Create: `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.h`
- Create: `esp32/components/app/providers/storage/wallpaper/wallpaper_manifest.c`
- Delete: `esp32/components/app/providers/demo/wallpaper/wallpaper_repository.h`
- Delete: `esp32/components/app/providers/demo/wallpaper/wallpaper_repository.c`
- Create: `esp32/tests/host/fakes/fake_wallpaper_storage.h`
- Create: `esp32/tests/host/fakes/fake_wallpaper_storage.c`
- Create: `esp32/tests/host/wallpaper_repository_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/components/app/CMakeLists.txt`
- Modify: `esp32/porting/source-map.json`
- Modify: `esp32/tests/porting/source-integrity.test.ps1`

**Layer rule:**

```text
app repository -> eebadge_storage
bsp_eebadge    -> eebadge_storage
ui             -> bsp_eebadge
app            -X-> bsp_eebadge
```

`eebadge_storage` owns mount/read/write/sync/rename/delete/list primitives and
contains no Wallpaper, BLE, business, UI, or BSP policy.

The public leaf API exposes injectable blob and key-value operation tables:

```c
typedef struct {
    bool (*open_staging)(void *ctx, const char *key, uint32_t size);
    bool (*append)(void *ctx, const char *key, uint32_t offset,
                   const uint8_t *bytes, size_t length);
    bool (*read)(void *ctx, const char *key, uint32_t offset,
                 uint8_t *bytes, size_t length);
    bool (*sync)(void *ctx, const char *key);
    bool (*rename)(void *ctx, const char *from, const char *to);
    bool (*remove)(void *ctx, const char *key);
    void *ctx;
} eebadge_blob_store_t;

typedef struct {
    bool (*get)(void *ctx, const char *key, void *value, size_t *length);
    bool (*set)(void *ctx, const char *key,
                const void *value, size_t length);
    bool (*erase)(void *ctx, const char *key);
    bool (*commit)(void *ctx);
    void *ctx;
} eebadge_kv_store_t;
```

Production adapters use SPIFFS and NVS; host tests inject the fakes. All blob
keys are canonical leaf names. Reject `/`, `\`, `..`, drive prefixes, control
characters, and overlong keys before any filesystem call.

- [ ] **Step 1: Write failing manifest and FIFO tests**

Test an empty repository, current custom capacity 3, append ordering, dynamic
capacity, FIFO eviction, immutable built-in metadata, monotonic item IDs,
missing blob, corrupt manifest CRC, corrupt highest generation, and recovery
to the highest valid generation.

Inject failure after each commit step:

```text
staging sync
digest verification
immutable rename
manifest write
manifest read-back
publish
evicted-blob delete
```

After simulated reboot, assert either the complete old gallery or complete new
gallery is visible, never a partial item.

- [ ] **Step 2: Run the host test and verify RED**

Expected: the storage leaf, repository, and fakes do not exist.

- [ ] **Step 3: Implement alternating manifests**

Use two generation-numbered NVS manifest records with an internal CRC and fixed
maximum item metadata. Keep the current capacity in repository configuration,
not protocol constants:

```c
typedef struct {
    uint16_t custom_capacity;
    const char *blob_directory;
} wallpaper_repository_config_t;
```

Commit in the approved six-step order. On recovery, select the highest valid
manifest, remove staging files and unreferenced blobs, and mark referenced
missing blobs unavailable without dereferencing them.

- [ ] **Step 4: Implement factory reset and upgrade preservation**

Add an internal repository reset function that removes custom manifests,
staging, and custom blobs. Do not expose it in UI. Confirm the standard flash
scripts do not erase NVS or SPIFFS, and add a workflow assertion preventing
normal upgrade commands from adding `erase_flash`.

Delete the fixed demo repository and remove its two obsolete destinations from
`source-map.json`. Recalculate the canonical complete source-set SHA-256 and
make the integrity test reject reintroduction of the demo repository.

- [ ] **Step 5: Run host, architecture, and workflow tests**

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite architecture
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite workflow
```

- [ ] **Step 6: Commit**

```powershell
git add -- esp32/components/eebadge_storage `
  esp32/components/app/providers/storage/wallpaper `
  esp32/components/app/providers/demo/wallpaper `
  esp32/components/app/CMakeLists.txt `
  esp32/porting/source-map.json `
  esp32/tests/porting/source-integrity.test.ps1 `
  esp32/tests/host/fakes/fake_wallpaper_storage.c `
  esp32/tests/host/fakes/fake_wallpaper_storage.h `
  esp32/tests/host/wallpaper_repository_test.c `
  esp32/tests/host/CMakeLists.txt `
  esp32/tests/workflow
git commit -m "feat: add atomic wallpaper repository"
```

---

### Task 3: Build the pure transfer state machine

**Files:**
- Create: `esp32/components/app/services/wallpaper/wallpaper_transfer_service.h`
- Create: `esp32/components/app/services/wallpaper/wallpaper_transfer_service.c`
- Create: `esp32/tests/host/wallpaper_transfer_service_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/components/app/CMakeLists.txt`

**Ports:**

```c
typedef struct {
    bool (*begin)(void *ctx, uint32_t transfer_id, uint32_t total_length);
    bool (*append)(void *ctx, uint32_t offset,
                   const uint8_t *bytes, uint16_t length);
    bool (*sync)(void *ctx);
    bool (*read)(void *ctx, uint32_t offset, uint8_t *bytes, size_t length);
    bool (*commit)(void *ctx, const wallpaper_commit_metadata_t *metadata,
                   uint32_t *item_id);
    void (*abort)(void *ctx);
    void *ctx;
} wallpaper_transfer_storage_port_t;
```

The service receives authenticated Owner identity as a value from transport;
it never calls NimBLE.

- [ ] **Step 1: Write the full failing transaction matrix**

Cover valid upload, every format failure, invalid offset, chunk CRC mismatch,
final SHA mismatch, exact duplicate last chunk, different duplicate data,
QUERY, ABORT, busy transfer, owner mismatch, disconnect/resume, resume by
non-owner, five-minute timeout, Flash full, I/O failure, COMMIT before full
length, and repository item ID publication.

- [ ] **Step 2: Run the focused test and verify RED**

Expected: the state machine is absent.

- [ ] **Step 3: Implement backpressured sequential transfer**

Accept DATA only at `next_expected_offset`; accept the exact last acknowledged
frame idempotently. Update CRC before storage append. Maintain incremental
SHA-256 or perform bounded worker-side verification from staging at COMMIT.
Never retain pointers after a call. Produce a status value after every logical
window and every error.

- [ ] **Step 4: Implement lifecycle rules**

An authenticated disconnect starts the five-minute resume deadline only while
Wallpaper remains open. CLOSE, ABORT, timeout, authentication failure, and
factory reset invalidate staging. Committed items are never removed by a
transfer error.

- [ ] **Step 5: Run tests and commit**

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
git diff --check
git add -- esp32/components/app/services/wallpaper `
  esp32/components/app/CMakeLists.txt `
  esp32/tests/host/wallpaper_transfer_service_test.c `
  esp32/tests/host/CMakeLists.txt
git commit -m "feat: add wallpaper transfer service"
```

---

### Task 4: Add the built-in 466 x 466 wallpaper asset reproducibly

**Files:**
- Create: `esp32/components/ui/assets/wallpaper/source/eepaki_builtin.png`
- Create: `esp32/components/ui/assets/wallpaper/tools/generate_wallpaper_asset.ps1`
- Modify: `esp32/components/ui/assets/wallpaper/wallpaper_assets.h`
- Modify: `esp32/components/ui/assets/wallpaper/wallpaper_assets.c`
- Modify: `esp32/components/ui/assets/assets-lock.json`
- Modify: `esp32/tests/porting/ui-assets.test.ps1`
- Modify: `esp32/porting/source-map.json`
- Modify: `esp32/tests/porting/source-integrity.test.ps1`

**Input, read-only:**
- `C:/Users/landin/AppData/Local/Temp/codex-clipboard-595df5c4-3ef7-4e7d-ae43-2e3cae99157f.png`

- [ ] **Step 1: Add failing asset assertions**

Require exactly one built-in Wallpaper asset, dimensions `466 x 466`, RGB565
little-endian, white background preserved, deterministic source/output hashes,
and removal of Aurora/Sunset/Ocean/Bloom from the gallery contract.

- [ ] **Step 2: Run the asset test and verify RED**

```powershell
& C:\EEBadge-fw\esp32\tests\porting\ui-assets.test.ps1
```

- [ ] **Step 3: Create and inspect the normalized PNG**

Copy the user-provided source into the repository and use the image-generation
editing workflow to produce the requested exact `466 x 466` image with the
same white background and blue artwork. Visually inspect the normalized image
before conversion. The generated RGB565 output must come from the checked-in
normalized PNG, never directly from a temporary path.

- [ ] **Step 4: Add a deterministic conversion script**

The script verifies dimensions, converts each pixel to RGB565 little-endian,
emits the C asset, and updates only the declared lock metadata. Re-running it
must produce a byte-identical result. The View-facing API exposes one immutable
built-in descriptor.

Remove the obsolete Simulator wallpaper asset C/H mappings from
`source-map.json`, because the user-supplied built-in supersedes them.
Recalculate the complete source-set SHA-256 and make the integrity test reject
the obsolete mappings.

- [ ] **Step 5: Run asset and integrity tests**

```powershell
& C:\EEBadge-fw\esp32\components\ui\assets\wallpaper\tools\generate_wallpaper_asset.ps1
& C:\EEBadge-fw\esp32\tests\porting\ui-assets.test.ps1
& C:\EEBadge-fw\esp32\tests\porting\source-integrity.test.ps1
```

- [ ] **Step 6: Commit**

```powershell
git add -- esp32/components/ui/assets/wallpaper `
  esp32/components/ui/assets/assets-lock.json `
  esp32/tests/porting/ui-assets.test.ps1 `
  esp32/porting/source-map.json `
  esp32/tests/porting/source-integrity.test.ps1
git commit -m "feat: add eepaki built-in wallpaper"
```

---

### Task 5: Replace fixed wallpaper slots with dynamic typed gallery state

**Files:**
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.h`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.c`
- Modify: `esp32/components/app/tasks/task_wallpaper.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.c`
- Modify: `esp32/components/app/tasks/task_runtime.c`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_state.h`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_command.h`
- Modify: `esp32/tests/host/domain_models_test.c`
- Modify: `esp32/tests/host/app_events_test.c`

**State payload:**

```c
#define APP_UI_WALLPAPER_PAGE_ITEMS 4U
#define APP_UI_WALLPAPER_NAME_BYTES 32U
#define APP_UI_WALLPAPER_BLOB_KEY_BYTES 32U

typedef struct {
    uint32_t item_id;
    uint8_t kind;
    uint8_t available;
    char name[APP_UI_WALLPAPER_NAME_BYTES];
    char blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES];
} app_ui_wallpaper_item_t;
```

Wallpaper UI state carries `total_count`, `custom_capacity`, `page_offset`,
`item_count`, four item summaries, selected item ID, BLE lifecycle/status,
six-digit passkey text, transfer progress, and stable error code. It remains
pointer-free and fixed-size.

- [ ] **Step 1: Write failing value-contract and pagination tests**

Cover empty storage, built-in only, one to three custom items, future capacity
greater than one page, unavailable blob, selection by stable `uint32_t
item_id`, repository refresh after commit, and no slot index in command or
state APIs.

- [ ] **Step 2: Run host tests and verify RED**

Expected: current state contains fixed `selected_index` and `count`.

- [ ] **Step 3: Implement dynamic Domain and typed payloads**

Increment message and command versions. Replace
`APP_UI_CMD_WALLPAPER_SELECT` index payload with item ID and add page commands
only for UI pagination. OPEN starts the business session and requests radio
start; CLOSE cancels transfer, requests radio stop, clears transient pairing
and progress state, and retains repository content.

- [ ] **Step 4: Bind repository/transfer events in the business task**

The task consumes bounded worker result messages and publishes snapshots. It
does not perform Flash I/O, parse BLE frames, or load image pixels. One runtime
tick can drain only a configured bounded count to preserve the 20 ms business
budget.

- [ ] **Step 5: Run host tests and commit**

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
git add -- esp32/components/app/domain/wallpaper `
  esp32/components/app/tasks/task_wallpaper.c `
  esp32/components/app/tasks/task_wallpaper.h `
  esp32/components/app/tasks/task_runtime.c `
  esp32/components/app_events/include/eebadge/events/ui_state.h `
  esp32/components/app_events/include/eebadge/events/ui_command.h `
  esp32/tests/host/domain_models_test.c `
  esp32/tests/host/app_events_test.c
git commit -m "feat: expose dynamic wallpaper gallery"
```

---

### Task 6: Add NimBLE owner security and Wallpaper-only radio lifecycle

**Files:**
- Create: `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.h`
- Create: `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.c`
- Create: `esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.h`
- Create: `esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.c`
- Create: `esp32/components/app/services/wallpaper/wallpaper_io_worker.h`
- Create: `esp32/components/app/services/wallpaper/wallpaper_io_worker.c`
- Create: `esp32/tests/host/wallpaper_owner_test.c`
- Create: `esp32/tests/architecture/wallpaper-ble-layering.test.ps1`
- Modify: `esp32/components/app/CMakeLists.txt`
- Modify: `esp32/sdkconfig.defaults`
- Modify: `esp32/tests/host/CMakeLists.txt`

- [ ] **Step 1: Add failing security and layering tests**

Require:

```text
BLE-only NimBLE peripheral and GATT server
LE legacy pairing disabled
Secure Connections only, MITM level 3
Display Only passkey I/O
one connection and one bond
NVS bond persistence
Control/Data/Status encrypted + MITM
advertising only after Wallpaper OPEN
stop/disconnect on CLOSE
non-owner denied
BLE callback contains no LVGL, SPIFFS, NVS, SHA, or blocking file call
```

Host tests use fake identities to cover first Owner claim, same-owner reconnect,
non-owner denial, reboot persistence, normal-upgrade persistence, and factory
reset removal.

- [ ] **Step 2: Run focused tests and verify RED**

```powershell
& C:\EEBadge-fw\esp32\tests\architecture\wallpaper-ble-layering.test.ps1
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
```

- [ ] **Step 3: Enable the minimum NimBLE configuration**

Set the verified ESP-IDF options:

```text
CONFIG_BT_ENABLED=y
CONFIG_BT_NIMBLE_ENABLED=y
CONFIG_BT_NIMBLE_ROLE_PERIPHERAL=y
CONFIG_BT_NIMBLE_GATT_SERVER=y
CONFIG_BT_NIMBLE_SECURITY_ENABLE=y
CONFIG_BT_NIMBLE_SM_LEGACY=n
CONFIG_BT_NIMBLE_SM_SC=y
CONFIG_BT_NIMBLE_SM_LVL=3
CONFIG_BT_NIMBLE_SM_SC_ONLY=1
CONFIG_BT_NIMBLE_NVS_PERSIST=y
CONFIG_BT_NIMBLE_MAX_BONDS=1
CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1
```

Disable central, observer, and GATT-client roles. Initialize the bond store with
`ble_store_config_init()`.

- [ ] **Step 4: Implement owner and passkey lifecycle**

Generate the displayed six-digit passkey on each unowned Wallpaper-open
session, use `BLE_HS_IO_DISPLAY_ONLY`, and inject it through the NimBLE SM
callback. Persist the authenticated peer identity as Owner after successful
pairing. Require equality with that identity on every protected operation.
The internal factory-reset hook deletes the NimBLE bond and owner NVS record.

- [ ] **Step 5: Keep callbacks bounded**

GATT and GAP callbacks validate connection/security metadata, copy a bounded
frame into a fixed queue, and return. A dedicated Wallpaper I/O worker performs
codec, CRC/SHA, and repository work, then enqueues bounded result values for
`task_wallpaper`. Start advertising after OPEN; stop it and disconnect after
CLOSE. Document stack size, priority, queue depth, maximum callback copy, and
overflow-to-BUSY behavior.

- [ ] **Step 6: Run tests and commit**

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite architecture
git add -- esp32/components/app/providers/ble/wallpaper `
  esp32/components/app/services/wallpaper/wallpaper_io_worker.c `
  esp32/components/app/services/wallpaper/wallpaper_io_worker.h `
  esp32/components/app/CMakeLists.txt `
  esp32/sdkconfig.defaults `
  esp32/tests/host/wallpaper_owner_test.c `
  esp32/tests/host/CMakeLists.txt `
  esp32/tests/architecture/wallpaper-ble-layering.test.ps1
git commit -m "feat: secure wallpaper ble transport"
```

---

### Task 7: Render built-in, empty, and custom items without crossing layers

**Files:**
- Create: `esp32/components/bsp_eebadge/include/bsp_wallpaper_image.h`
- Create: `esp32/components/bsp_eebadge/bsp_wallpaper_image.c`
- Modify: `esp32/components/bsp_eebadge/CMakeLists.txt`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/components/ui/CMakeLists.txt`

**BSP interface:**

```c
typedef struct {
    void *pixels;
    size_t bytes;
    lv_image_dsc_t descriptor;
} bsp_wallpaper_image_t;

esp_err_t bsp_wallpaper_image_load_rgb565(
    const char *blob_key, bsp_wallpaper_image_t *image);
void bsp_wallpaper_image_release(bsp_wallpaper_image_t *image);
```

The BSP allocates exactly `434312` bytes from PSRAM, reads through
`eebadge_storage`, validates file size, and owns descriptor lifetime. The UI
does not include storage or app-provider headers. The BSP validates the
fixed-size `blob_key` again and rejects traversal, absolute paths, control
characters, non-terminated strings, and any name outside the repository blob
namespace.

- [ ] **Step 1: Add failing gallery and lifetime tests**

Cover one built-in card, three `Add from EEPaki` empty cards, custom metadata,
future next page, built-in fullscreen, custom fullscreen, missing blob, short
read, failed PSRAM allocation, path traversal, unterminated/overlong blob key,
leave fullscreen, View destroy, and repeated open/close without leaks.

- [ ] **Step 2: Run host and architecture tests and verify RED**

Expected: the View hard-codes four built-in assets and numeric selection.

- [ ] **Step 3: Implement safe custom-image loading**

The Controller maps item ID to typed item metadata, requests a BSP image only
when opening an available custom item, and releases it on fullscreen close,
page leave, state replacement, or destroy. Failed load marks the card missing
and never passes an invalid pointer to LVGL.

- [ ] **Step 4: Build the dynamic gallery**

Keep the accepted Wallpaper interaction and direct hold exit. Render four
current entries:

```text
item 0: immutable built-in image
items 1..3: committed custom items or disabled "Add from EEPaki"
```

Show pairing code, connection status, transfer progress, and bounded English
errors inside the physical disc. Selection uses item ID; no UI code assumes
the custom capacity is three.

- [ ] **Step 5: Run tests and commit**

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite architecture
git add -- esp32/components/bsp_eebadge `
  esp32/components/ui/apps/wallpaper `
  esp32/components/ui/CMakeLists.txt `
  esp32/tests/host/app_interaction_bindings_test.c `
  esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
git commit -m "feat: render persistent wallpaper gallery"
```

---

### Task 8: Document the permanent architecture and recovery boundaries

**Files:**
- Modify: `docs/architecture/firmware-architecture.md`
- Modify: `esp32/tests/architecture/component-layering.test.ps1`
- Modify: `esp32/tests/architecture/project-structure.test.ps1`
- Modify: `esp32/tests/workflow/device-safety.test.ps1`

- [ ] **Step 1: Make the permanent gates fail**

Require the new storage leaf, protocol/service/provider separation, one bounded
Wallpaper I/O worker, typed value-only UI state, BSP-only pixel loading,
Wallpaper-scoped advertising, and no mobile or Simulator dependency.

- [ ] **Step 2: Update the architecture document**

Add:

```text
NimBLE callback -> bounded queue -> Wallpaper I/O worker
-> protocol/transfer -> repository -> bounded result queue
-> task_wallpaper -> app_events -> Controller/View

Controller -> BSP image API -> eebadge_storage (read-only blob)
```

Document queue capacities, ownership, time budgets, NVS/SPIFFS persistence,
manifest recovery, factory-reset scope, current and future capacity behavior,
and that the worker is the only allowed long-running non-UI I/O task.

- [ ] **Step 3: Enforce dependency edges**

Reject:

```text
ui -> app/provider/service/storage
app -> bsp_eebadge
BLE callback -> LVGL or Flash
View -> protocol/NimBLE/repository
task_runtime -> raw BLE frame or image pixels
normal flash workflow -> erase_flash
```

- [ ] **Step 4: Run all automated tests**

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1
git diff --check
```

Expected: `EEBADGE_TESTS_OK suite=all ... failures=0`.

- [ ] **Step 5: Commit**

```powershell
git add -- docs/architecture/firmware-architecture.md `
  esp32/tests/architecture/component-layering.test.ps1 `
  esp32/tests/architecture/project-structure.test.ps1 `
  esp32/tests/workflow/device-safety.test.ps1
git commit -m "docs: define wallpaper transfer architecture"
```

---

### Task 9: Clean build, flash, protocol interoperability, and physical acceptance

**Files:**
- Verify only.
- Evidence under `esp32/artifacts/acceptance/wallpaper-ble-v1/`.

- [ ] **Step 1: Run a clean build and size review**

```powershell
Set-Location C:\EEBadge-fw\esp32
& C:\EEBadge-fw\esp32\tools\build.ps1 -Clean
```

Record binary path, size, SHA-256, commit, source digest, static RAM/IRAM/Flash
delta, worker stack high-water mark plan, and partition usage.

- [ ] **Step 2: Flash without erasing persistent partitions**

```powershell
& C:\EEBadge-fw\esp32\tools\doctor.ps1 -Port COM3
& C:\EEBadge-fw\esp32\tools\flash.ps1 -Port COM3
```

Capture bounded boot diagnostics and confirm SPIFFS/NVS recovery is clean.

- [ ] **Step 3: Validate protocol with an independent test client**

Before Flutter is available, use an Android-capable or scripted BLE central
that consumes the documented golden frames. Verify first pairing/passkey,
encryption/MITM enforcement, owner reconnect without passkey, non-owner denial,
MTU-derived DATA sizes, CRC failure, QUERY/resume, SHA failure, ABORT, timeout,
and successful COMMIT.

- [ ] **Step 4: Validate both Flutter source paths**

With the Flutter engineer's build, upload one generated work and one
phone-gallery image. Compare the client's encoded bytes against the v1 golden
vectors and confirm both paths produce the same canonical RGB565 transfer.

- [ ] **Step 5: Physical gallery and persistence acceptance**

Verify built-in-only boot, three custom uploads, fourth custom FIFO eviction,
fullscreen rendering, missing/error UI, progress responsiveness, leave stops
advertising, reopen restarts it, reboot persistence, owner persistence, and
normal firmware upgrade retention. Exercise factory reset separately and
confirm owner, custom index, staging, and custom blobs are removed while the
built-in remains.

- [ ] **Step 6: Performance and safety acceptance**

During a complete 434,312-byte upload, continuously interact with the View.
Confirm no full-screen progressive refresh, watchdog, brownout, stack
overflow, queue starvation, LVGL cross-thread call, invalid object access, or
heap leak. Record throughput, maximum status-notification interval, worker
stack high-water mark, free internal heap, and free PSRAM before/during/after
fullscreen.

- [ ] **Step 7: Report without pushing**

Report commits, tests, byte-vector interop, firmware identity, COM3 flash,
pairing/owner results, persistence, FIFO, rendering, and performance evidence.
Explicitly state that no remote push occurred and request confirmation before
any future push.
