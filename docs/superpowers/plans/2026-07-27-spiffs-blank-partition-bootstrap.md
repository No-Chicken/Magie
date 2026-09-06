# SPIFFS Blank Partition Bootstrap Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Allow `eebadge_storage` to initialize a completely erased SPIFFS partition once while refusing to format any partition containing data or any partition that cannot be read completely.

**Architecture:** `eebadge_spiffs_mount` remains the only owner of ESP-IDF SPIFFS and partition APIs. It first mounts without formatting, then scans the selected data/SPIFFS partition in a bounded stack buffer; only an entirely `0xFF` partition may be retried once with formatting enabled. Wallpaper workers and business code continue to consume only the generic storage API.

**Tech Stack:** ESP-IDF 5.5.4 C APIs, C11 host fakes, CMake/MinGW host tests, PowerShell repository test runner.

## Global Constraints

- Do not modify Simulator or `apps/mobile`.
- Do not flash a device or push a remote branch.
- A read failure or any non-`0xFF` byte must fail closed without formatting.
- A null or empty partition label must preserve ESP-IDF's default first-SPIFFS-partition semantics.
- The scan buffer is bounded and each read remains within the partition size.
- Produce one local commit on the existing branch.

---

### Task 1: Behavioral host RED

**Files:**
- Create: `esp32/tests/host/fakes/include/esp_spiffs.h`
- Create: `esp32/tests/host/fakes/include/esp_partition.h`
- Create: `esp32/tests/host/spiffs_mount_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`

**Interfaces:**
- Consumes: `bool eebadge_spiffs_mount(eebadge_spiffs_context_t *, const char *, const char *)`.
- Produces: fake `esp_vfs_spiffs_register`, `esp_partition_find_first`, and `esp_partition_read` observations.

- [ ] **Step 1: Add fake ESP-IDF headers and a host executable**

The fake headers define only `esp_vfs_spiffs_conf_t`, `esp_partition_t`,
`ESP_PARTITION_TYPE_DATA`, `ESP_PARTITION_SUBTYPE_DATA_SPIFFS`, and the three
functions called by production storage code. Build `storage_spiffs.c` with
`ESP_PLATFORM=1`.

- [ ] **Step 2: Add five required behavior cases plus label semantics**

The test asserts:

```text
direct mount success -> one non-format mount, no scan
blank mount failure -> complete bounded scan, one format retry
nonblank mount failure -> no format retry
scan read failure -> no format retry
format retry failure -> false after exactly two mount calls
empty label -> NULL for both SPIFFS registration and partition lookup
```

- [ ] **Step 3: Run the focused target and record RED**

Run:

```powershell
cmake -S esp32/tests/host -B esp32/.cache/host-tests/app-events -G "MinGW Makefiles" -DEEBADGE_PROJECT_ROOT=C:/EEBadge-fw/esp32
cmake --build esp32/.cache/host-tests/app-events --target spiffs_mount_test_run
```

Expected: the blank-partition case fails because the current implementation
returns after the first failed non-formatting mount.

### Task 2: Minimal storage-owned implementation

**Files:**
- Modify: `esp32/components/eebadge_storage/storage_spiffs.c`

**Interfaces:**
- Consumes: `esp_partition_find_first` and `esp_partition_read`.
- Produces: unchanged public `eebadge_spiffs_mount` signature and fail-closed bootstrap behavior.

- [ ] **Step 1: Normalize the optional label**

Use `NULL` whenever `partition_label` is null or points to an empty string,
matching ESP-IDF's first-SPIFFS-partition selection.

- [ ] **Step 2: Scan only after the first mount fails**

Find exactly a data/SPIFFS partition using the normalized label. Reject a
missing or zero-sized partition. Read at most 256 bytes per call into a local
buffer; calculate `remaining = partition->size - offset` before every read and
advance by the selected chunk only after `ESP_OK`.

- [ ] **Step 3: Retry formatting exactly once only for all-`0xFF` data**

Any read error or non-`0xFF` byte returns false. If all bytes are erased,
set `format_if_mount_failed=true`, call `esp_vfs_spiffs_register` once more,
and return whether that call succeeds.

- [ ] **Step 4: Run focused GREEN**

Run the `spiffs_mount_test_run` target. Expected output:

```text
EEBADGE_SPIFFS_MOUNT_HOST_OK cases=6 blank_scan=bounded fail_closed=1
```

### Task 3: Documentation, full verification, and local commit

**Files:**
- Modify: `docs/architecture/firmware-architecture.md`

**Interfaces:**
- Consumes: the verified storage bootstrap policy.
- Produces: permanent ownership and fault-protection contract.

- [ ] **Step 1: Document initialization and failure protection**

State that `eebadge_storage` alone owns mount/scan/format decisions; initial
mount never formats; only a completely readable all-`0xFF` selected
data/SPIFFS partition receives one formatting retry; any data or read error is
preserved and fails closed.

- [ ] **Step 2: Run focused and full verification**

Run:

```powershell
& esp32/tests/host/app-events-host.test.ps1
& esp32/tests/run-tests.ps1 -Suite all
& esp32/tools/build.ps1 -Clean
```

Require all tests to pass, generated `sdkconfig` to contain exactly
`CONFIG_SPIFFS_PAGE_SIZE=512`, and the build manifest to match HEAD and all
seven artifact sizes and SHA-256 values.

- [ ] **Step 3: Review scope and commit**

Run `git diff --check`, inspect every changed path, and commit once with a
single semantic message describing safe first-boot SPIFFS initialization.
