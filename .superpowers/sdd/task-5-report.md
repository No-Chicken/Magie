# Task 5 report: runtime wallpaper capacity

## Baseline

- Base: `cc11332c017918cecd37282711c9c85e81fa9ea1` (clean worktree).
- `powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite host`
  passed with `EEBADGE_TESTS_OK suite=host count=2 failures=0`.
- Frozen protocol baseline passed with
  `EEBADGE_WALLPAPER_PROTOCOL_HOST_OK vectors=2 overflow=1 errors=17`.
- Repository baseline passed with
  `WALLPAPER_REPOSITORY_TESTS_OK cases=50 interruptions=21 recovery=partial-complete probe_error=closed`.

## RED / GREEN ledger

Each entry below records the exact focused command, expected failing assertion
or compiler diagnostic, and the minimal production change used to turn it
green.

### R1: runtime geometry and reservation boundary

- RED command: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_repository_test -j 2`.
- Expected RED: compilation failed because `eebadge_blob_space_t`,
  `eebadge_blob_last_error_t`, `wallpaper_repository_space_t`,
  `wallpaper_repository_space()`, `wallpaper_repository_reserve()` and the
  64-KiB reserve contract did not exist. This is the intended missing-feature
  failure, before any production implementation.
- GREEN command: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_repository_test -j 2; wallpaper_repository_test.exe`.
- GREEN result: `WALLPAPER_REPOSITORY_TESTS_OK`; the minimal implementation
  added uint64 blob geometry, runtime space calculation, 5-MiB capping, an
  exact 64-KiB floor, single reservation state, and explicit release.

### R2: minimal FIFO victims, protected selection and count-eight deferral

- RED command: focused repository build/run.
- Expected RED: `test_minimal_fifo_reservation_skips_protected_item` failed
  because the first implementation returned `RESERVE_FULL` instead of
  publishing a victim-free manifest and reclaiming the smallest FIFO prefix.
- GREEN command: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_repository_test_run -j 2`.
- GREEN result: `WALLPAPER_REPOSITORY_TESTS_OK cases=56 interruptions=29 recovery=partial-complete probe_error=closed`; reservation now publishes and reads back the smallest eligible FIFO victim-free manifest before cleanup, skips the protected item, and defers count-eight replacement until COMMIT when byte space is already sufficient.

### R3: fixed 56-byte Storage Info codec

- RED command: focused `wallpaper_protocol_test` build.
- Expected RED: compilation failed because `WALLPAPER_STORAGE_INFO_BYTES`,
  `wallpaper_storage_info_t`, and
  `wallpaper_protocol_encode_storage_info()` were absent.
- GREEN command: focused protocol build/run.
- GREEN result: exact 56-byte little-endian golden including CRC32 passed;
  short-buffer and u32-overflow failures left the caller buffer unchanged.

### R4: SPIFFS geometry adapter

- RED command: focused `spiffs_mount_test` build/run.
- Expected RED: `mounted_store_reports_runtime_geometry` failed because the
  mounted blob store did not expose a `space` callback.
- GREEN result: focused mount test passed with runtime geometry coming from
  `esp_spiffs_info()` using the exact mounted partition label.

### R5: COMMITTED Status repository truth

- RED command: focused `wallpaper_transfer_service_test` build.
- Expected RED: compilation failed because the storage port had no typed
  `repository_count` snapshot callback; the old service could only blindly
  increment its cached count.
- Follow-on RED: a BEGIN failure after simulated durable eviction still
  reported cached count 6 instead of repository truth 3.
- GREEN result: focused transfer service passed; BEGIN success/error and
  COMMIT now snapshot repository truth, preserving the existing Status ABI.

### R6: authoritative selected item seam

- RED command: focused `domain_models_test` build.
- Expected RED: compilation failed because no thread-safe
  `task_wallpaper_selected_item_id()` seam existed; worker code would otherwise
  have to rely on the animation-only playback boolean or read task state
  unsafely.
- GREEN result: focused domain-model test passed with an acquire/release
  atomic selected-item mirror updated by repository snapshots and selection
  commands.

### R7: independent Storage Info GATT characteristic

- RED command: `wallpaper-v2-gatt.test.ps1`.
- Expected RED: `k_storage_info_uuid` suffix 06 was absent. The same source
  contract also requires an independent cache/handle/CCCD, encrypted MITM
  Read+Notify flags, protected read path, and cache-success semantics without
  subscribers.
- GREEN commands: `powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-v2-gatt.test.ps1` and `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_ble_transport_test_run -j 2`.
- GREEN result: the architecture contract passed and the executable real-transport harness reported `WALLPAPER_BLE_TRANSPORT_TESTS_OK storage_info=read+cccd+notify auth_loss=terminal-first+owner-scoped+queue-full fences=owner+security+generation`; it covers encrypted MITM Owner Read, independent Status/Storage Info CCCDs, authorized SC notification, cache success without subscribers, and notification suppression for stale generation, non-Owner, insecure and unsubscribed states.

### R8: operation-local storage error classification

- RED command: `cmake --build esp32/.cache/host-tests/app-events --target spiffs_mount_test -j 2; spiffs_mount_test.exe`.
- Expected RED: `EEBADGE_SPIFFS_MOUNT_TEST_FAILED case=directory_failure_captures_its_own_error`; the directory store did not expose a `last_error` callback.
- GREEN command: the same focused build/run command.
- GREEN result: `EEBADGE_SPIFFS_MOUNT_HOST_OK cases=14`; directory and streaming open/append/sync/adopt/remove paths capture the operation's errno before cleanup can overwrite it, classifying only `ENOSPC` as FULL and all other failures as IO.

### R9: production worker dynamic-capacity wiring

- RED command: `powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-capacity-worker.test.ps1`.
- Expected RED: `Wallpaper worker must obtain geometry through the generic blob port`; it still included `esp_spiffs.h` and called `esp_spiffs_info()` directly.
- GREEN command: the same focused architecture command.
- GREEN result: `WALLPAPER_CAPACITY_WORKER_ARCH_OK generic_geometry=1 reservation=1 storage_info=1`; BEGIN now reserves through the repository using the atomic selected item, maps operation-local FULL/IO, releases on every abort/open failure, exposes repository truth to Status, and refreshes the independent Storage Info cache at initialization and transaction state changes.

### R10: reservation interruption closure

- Test-first focused command: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_repository_test -j 2; wallpaper_repository_test.exe`.
- Result: `WALLPAPER_REPOSITORY_TESTS_OK cases=55 interruptions=25 recovery=partial-complete probe_error=closed`.
- The existing durable-manifest implementation satisfied the newly added failure matrix without further production changes: manifest write/readback/publish failures preserve the old manifest and blobs; an unlink failure after durable victim removal keeps the new manifest, reports cleanup pending, and cold-open removes the orphan without resurrecting it. Protected-only ENOSPC and reservation acquire/release exactly-once assertions also passed.

### R11: Storage Info fixed admission constants

- RED command: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_protocol_test -j 2; wallpaper_protocol_test.exe`.
- Expected RED: the encoder accepted a reserve other than exactly 64 KiB (and would also accept a custom limit other than eight).
- GREEN command: the same focused protocol build/run.
- GREEN result: exact reserve/limit validation and atomic failure for each of all eight u32 wire counters passed; compile-time assertions bind the worker's repository constants to the protocol constants.

### R12: ENOSPC is distinct at every write phase

- RED command: focused repository build/run.
- Expected RED: `test_blob_failures_capture_enospc_at_each_write_phase` failed first at staging open because the operation-local fake port did not yet inject/classify FULL.
- GREEN command: the same focused repository build/run.
- GREEN result: open, append, sync and immutable adopt each preserve FULL independently, while non-ENOSPC failures remain IO; the transfer service's existing every-phase matrix then maps FULL to `FLASH_FULL` and IO to `FLASH_IO` exactly once.

## Integration regressions found by full suites

- Architecture first run: `component-layering.test.ps1` reported `CALLBACK_FLASH_REACHABLE`. Systematic inspection showed the new enum constants used an `EEBADGE_BLOB_*` prefix in a generic storage header reachable from the BLE callback header closure. Renaming the constants to the neutral `EEBADGE_STORAGE_ERROR_*` retained the typed port while restoring callback-layer proof. `wallpaper-value-contract.test.ps1` also still asserted the retired default of three durable custom items; its repository-only contract now recognizes the manifest limit of eight without changing the Task 7 UI cache fence.
- Host first run: the new generic unmount wrapper compiled against the real ESP-IDF declaration but the host fake omitted `esp_vfs_spiffs_unregister`. Adding the matching fake declaration/implementation fixed the host-only compilation gap.
- GREEN architecture: `EEBADGE_TESTS_OK suite=architecture count=15 failures=0`.
- GREEN host: `EEBADGE_TESTS_OK suite=host count=2 failures=0`.

### R13: factory reset clears volatile reservation

- RED command: focused repository build/run after adding an active-reservation factory-reset assertion.
- Expected RED: `!fixture.repository.reservation_active` failed; Task 5's new volatile fields were not part of the existing reset routine.
- GREEN result: factory reset now clears active/expected/protected reservation fields together with manifest state; focused repository passed.

### R14: stream reads replace stale storage errors

- RED command: `cmake --build esp32/.cache/host-tests/app-events --target spiffs_mount_test_run` after seeding `context.last_error` with FULL and issuing an invalid stream read.
- Expected RED: `stream read must replace a stale error with its own failure`; the read rejected invalid input but left the previous operation's FULL classification visible.
- GREEN command: the same focused build/run command.
- GREEN result: `EEBADGE_SPIFFS_MOUNT_HOST_OK cases=14 reads_27mib_max=6912 yield_interval_kib=64 fail_closed=1`; stream read and close now clear stale state first and capture their own immediate errno as IO on failure.

## Post-review RED / GREEN ledger

### R15: typed, stamped authentication-loss transport event

- RED command: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_ble_transport_test_run -j 2`.
- Expected RED: compilation failed because `WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED` did not exist; a failed ENC_CHANGE was indistinguishable from SECURED and carried an empty peer.
- GREEN command: the same focused transport build/run.
- GREEN result: the executable transport harness passed. A failed ENC_CHANGE for the exact authorized `{epoch, generation, incarnation, handle}` now emits a typed event with the cached Owner identity while leaving authorization intact for worker-side terminal handling; an unapproved peer's failure remains non-destructive. Exact-event revocation cannot clear or disconnect a newer authorization.

### R16: identity-scoped terminal service abort

- RED command: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_transfer_service_test_run -j 2`.
- Expected RED: the old one-argument `wallpaper_transfer_service_authentication_failed()` could only invalidate staging unconditionally and could not reject another peer or a duplicate event.
- GREEN command: the same focused transfer-service build/run.
- GREEN result: `WALLPAPER_TRANSFER_SERVICE_TESTS_OK`; only the captured active transfer-owner identity can invalidate staging, while other/empty/repeated identities preserve the transaction and output snapshot. Owner authentication loss preserves v2 ABORTED identity and calls storage abort exactly once.

### R17: worker authentication-loss ordering and cleanup

- RED command: focused configure/build of `wallpaper_io_auth_loss_test_run`.
- Expected RED: CMake could not find `wallpaper_io_auth_loss.c`; no worker policy existed to order service abort, Status publication, I/O-owner release and Storage Info refresh before authorization revocation.
- GREEN commands: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_io_auth_loss_test_run -j 2` and `powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-capacity-worker.test.ps1`.
- GREEN result: `WALLPAPER_IO_AUTH_LOSS_OK abort=exactly-once order=service-before-revoke peer=identity-scoped` and `WALLPAPER_CAPACITY_WORKER_ARCH_OK generic_geometry=1 reservation=1 storage_info=1 auth_loss=identity-scoped`. The real transfer service releases staging/reservation exactly once, then the worker publishes, releases its transfer owner and refreshes Storage Info before exact transport revocation; a later DISCONNECTED or duplicate terminal event cannot abort twice.

### R18: every file operation owns its errno

- RED commands: focused `storage_adapter_test_run` and `spiffs_mount_test_run`.
- Expected REDs: after seeding ENOSPC, a zero-errno sync-close failure remained misclassified FULL; SPIFFS geometry failure likewise retained stale FULL. The same tests exercise direct/sequential/stream short reads, consumer failure, target-exists adopt and zero-errno publication write.
- GREEN command: `cmake --build esp32/.cache/host-tests/app-events --target storage_adapter_test_run spiffs_mount_test_run -j 2`.
- GREEN result: `EEBADGE_STORAGE_ADAPTER_OK cases=22 ... errno=operation-local ...` and `EEBADGE_SPIFFS_MOUNT_HOST_OK cases=15 ...`. Each libc operation now clears errno immediately before invocation, snapshots it immediately on failure, maps zero errno to EIO, preserves the first failing operation across cleanup, and treats only that operation's ENOSPC as FULL. Geometry and unmount failures also replace stale storage error state with IO.

### R19: terminal authentication loss survives callback queue saturation

- RED command: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_ble_transport_test_run -j 2` after filling all eight callback queue slots before failed ENC_CHANGE.
- Expected RED: `failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED` failed because the complete Owner identity/incarnation event was dropped and only the ordinary queued DATA event remained; a later overflow BUSY has no identity and cannot abort staging.
- GREEN command: the same focused real-transport build/run.
- GREEN result: `WALLPAPER_BLE_TRANSPORT_TESTS_OK storage_info=read+cccd+notify auth_loss=terminal-first+owner-scoped+queue-full fences=owner+security+generation`. A dedicated lock-protected stamp+Owner-identity terminal slot preserves the first complete authentication-loss identity when the ordinary queue is full, drains it before ordinary traffic, clears it across session boundaries, and consumes it once without copying the 512-byte frame buffer inside the critical section. The test saturates both failed ENC_CHANGE and subsequent DISCONNECTED delivery, then drives the real auth-loss policy and transfer service to prove reservation abort/publication/owner release/Storage Info refresh exactly once; an unapproved peer's saturated security failure never creates the terminal event.

### R20: authentication loss is always a direct terminal event

- RED command: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_ble_transport_test_run -j 2` after preloading one ordinary DATA event.
- Expected RED: `event.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED` failed at `wallpaper_ble_transport_test.c:357`; AUTH_FAILED was only latched after an ordinary queue-send failure, so a non-full queue returned DATA first and copied the large ordinary event through the queue.
- GREEN command: the same focused real-transport build/run command.
- GREEN result: `WALLPAPER_BLE_TRANSPORT_TESTS_OK storage_info=read+cccd+notify auth_loss=terminal-first+owner-scoped+queue-full fences=owner+security+generation`. An exact Owner failure now writes only the compact terminal stamp and identity, never calls the ordinary queue, and returns before ordinary security handling. Under `authorization_lock` it revalidates the active epoch/generation and exact authorization stamp, replaces a stale-generation pending slot with the current terminal, and preserves the first terminal within one generation. Executable cases cover ordinary queue depths one and seven, a full queue, stale pending replacement, a queue-send interleave hook that remains uncalled, duplicate failure, subsequent DISCONNECTED, and another peer; consumption remains terminal-first and exactly once.

### R21: Storage Info behavior uses the real registered GATT table

- RED command: `cmake --build esp32/.cache/host-tests/app-events --target wallpaper_ble_transport_test_run -j 2` after removing manual value handles and direct characteristic-number callback calls.
- Expected RED: `status_characteristic != NULL` failed at `wallpaper_ble_transport_test.c:114`; the host fake's `ble_gatts_add_svcs()` accepted the table without traversing it, assigning handles, or invoking the production registration callback.
- GREEN command: the same focused real-transport build/run command.
- GREEN result: the fake now traverses the production service/characteristic definitions, allocates distinct declaration/value and auto-CCCD handles, writes each `val_handle`, and invokes `ble_hs_cfg.gatts_register_cb`. The test discovers suffix 03 and suffix 06 from those real definitions, verifies distinct value/CCCD handles and exact Storage Info flags, and drives Owner+ENC+MITM Read, independent subscription, cache-without-subscriber, authorized SC notification, and all notification suppression cases through the registered callback/argument and registered value handle.

## Final verification

- Focused repository: `WALLPAPER_REPOSITORY_TESTS_OK cases=56 interruptions=29 recovery=partial-complete probe_error=closed`.
- Focused protocol: `EEBADGE_WALLPAPER_PROTOCOL_HOST_OK vectors=2 overflow=8 errors=17`.
- Focused storage adapter: `EEBADGE_STORAGE_ADAPTER_OK cases=22 ... errno=operation-local ...`.
- Focused SPIFFS: `EEBADGE_SPIFFS_MOUNT_HOST_OK cases=15 reads_27mib_max=6912 yield_interval_kib=64 fail_closed=1`.
- Focused BLE transport: `WALLPAPER_BLE_TRANSPORT_TESTS_OK storage_info=read+cccd+notify auth_loss=terminal-first+owner-scoped+queue-full fences=owner+security+generation`.
- Focused authentication-loss policy: `WALLPAPER_IO_AUTH_LOSS_OK abort=exactly-once order=service-before-revoke peer=identity-scoped`.
- Host: `EEBADGE_TESTS_OK suite=host count=2 failures=0`.
- Architecture: `EEBADGE_TESTS_OK suite=architecture count=15 failures=0`.
- Porting: `EEBADGE_TESTS_OK suite=porting count=4 failures=0`.
- Fresh all: `EEBADGE_TESTS_OK suite=all count=29 failures=0`.

Serial clean firmware builds used the project-pinned ESP-IDF 5.5.4 checkout at commit `735507283d5b2f9fb363a1901172dbd9e847945d`, the Task 4 explicit `EEBADGE_BOARD_PROFILE` / `SDKCONFIG` / `SDKCONFIG_DEFAULTS` contract, UTF-8 Python variables, and `powershell.exe`.

| Profile | Result | Image | App partition | Remaining | Storage partition |
| --- | --- | ---: | ---: | ---: | ---: |
| V1 / CST820 | PASS | `0x403130` (4,206,896 bytes) | `0x800000` | `0x3fced0` (4,181,712 bytes) | 7 MiB |
| S3 / CST9217 | PASS | `0x403420` (4,207,648 bytes) | `0x800000` v2 | `0x3fcbe0` (4,180,960 bytes) | 23 MiB |

The initial V1 shell cell reached its 124-second tool timeout while its child `ninja` process was still linking. Process-tree and CPU inspection showed active compilation; no second build was started. The child completed and emitted the full image, and a same-parameter follow-up build returned exit 0. After the final direct-terminal and real-GATT-registration changes, both profiles were full-cleaned and built again serially; the table records those final successful images.

Physical device flashing, BLE transfer, power-cut, and display testing: **NOT RUN** (no hardware was exercised).
