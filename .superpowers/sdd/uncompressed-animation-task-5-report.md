# Task 5 report: raw animation frames through the main display path

## Baseline and scope

- Baseline: `ce29b0c24f80b50b17bbac39f1964dd5838a58de`.
- Implemented only the Task 5 UI/runtime, command/task routing, Host-test, and
  architecture-gate work needed to consume the Task 4 raw player API.
- Kept main's existing `wallpaper_surface` publication, frame-token retirement,
  navigation, and nonblocking stop/destroy lifecycle unchanged.
- No device was flashed or erased.

## TDD evidence

### RED

After changing the focused runtime test to include the new public player API,
the production runtime still depended on the removed BSP API.

Command:

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_runtime_test
```

Intended failure:

```text
wallpaper_runtime.h:7:10: fatal error: bsp_wallpaper_animation.h: No such file or directory
```

This was a missing-production-adapter failure, not a missing compiler/toolchain
failure.

### GREEN

Focused build and execution:

```powershell
cmake --build .cache/host-tests/eepa-v2 --target wallpaper_runtime_test wallpaper_surface_test app_interaction_bindings_test app_bridge_test
& .cache/host-tests/eepa-v2/wallpaper_runtime_test.exe
& .cache/host-tests/eepa-v2/wallpaper_surface_test.exe
& .cache/host-tests/eepa-v2/app_interaction_bindings_test.exe
& .cache/host-tests/eepa-v2/app_bridge_test.exe
```

Result: all four executables exited 0. Markers included:

```text
EEBADGE_APP_INTERACTION_BINDINGS_OK apps=4 wallpaper_peak=3 wallpaper_alloc=872 wallpaper_free=872 gesture=12px/220ms
EEBADGE_APP_BRIDGE_HOST_OK fifo=1 snapshots=latest reinit=1 command=1
```

Architecture gates:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/architecture/component-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/architecture/lvgl-ownership.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/architecture/launcher-wallpaper-layering.test.ps1
```

Result:

```text
EEBADGE_COMPONENT_LAYERING_OK adversarial=1 storage_policy=generic
EEBADGE_LVGL_OWNERSHIP_OK adapter_worker=1 device_timer_calls=0 animation_player_lvgl=0
EEBADGE_LAUNCHER_WALLPAPER_OK root=launcher page=wallpaper runtime=typed-3-slot+pure-lookup surface=lv_image view=local-presentation+tuple-token-fenced compatibility=removed settings=global+sole+mutation launcher=integration legacy=absent
```

Full Host build:

```powershell
cmake --build .cache/host-tests/eepa-v2
```

Result: exit 0; all configured `*_run` targets passed, including the raw EEPA
package, player/core, repository, protocol, transfer, storage, runtime, and
surface tests. `git diff --check` also exited 0; Git emitted only line-ending
conversion warnings for the Windows worktree.

## Implemented behavior

- The UI thread wraps a borrowed raw slot in an LVGL RGB565 descriptor with
  466 x 466 dimensions, 932-byte stride, 434,312-byte data size, and the slot's
  pixel pointer. One descriptor is retained per player slot.
- The existing surface frame token owns the borrow. Replacing or retiring the
  frame releases the matching player slot and sequence exactly once.
- Covers use `wallpaper_animation_cover_load/release`; playback uses the public
  `wallpaper_animation_player_*` API. BSP display and built-in image paths were
  not changed.
- CRC/format terminal failures switch to a distinct main built-in/static
  fallback and
  post pointer-free `APP_UI_CMD_WALLPAPER_CORRUPT` with the custom item ID.
  Transient read failures restore the fallback without requesting deletion.
- The wallpaper task routes corrupt custom items through its existing I/O-owner
  and `TASK_WALLPAPER_WORKER_DELETE_ITEM` path without user confirmation. Zero,
  built-in, stale, transfer/reset/rebind, and delete-owned cases are ignored.
- Command ABI assertions cover `CORRUPT=24`, navigation session `28/29`, and all
  subsequent shifted values through `APP_UI_CMD_COUNT=33`.

## Approved minimal scope extensions

- `esp32/tests/host/CMakeLists.txt`: added the public player include directory
  to the three Host targets that include `wallpaper_runtime.h`.
- `esp32/tests/host/fakes/include/lvgl.h`: added only the LVGL 9 descriptor
  header shape and constants required to assert the raw descriptor contract.
- `esp32/tests/architecture/architecture-gate.psm1`: added only
  `wallpaper_animation` to the UI component dependency allowlist.
- `esp32/tests/host/app_bridge_test.c`: updated the frozen numeric assertions
  for the new pointer-free command and the deliberately shifted later commands.

## Remaining risk / next task boundary

- Task 6 still owns removal of v1/compression documentation, tools, fixtures,
  and remaining value-contract expectations. Those files were intentionally not
  changed here.
- Hardware display, flash erase, and BLE/device acceptance were not run in this
  task.

## Independent-review fixes (`26a0142`)

### RED

- Public failure classification: `wallpaper_animation_player_test` failed to
  compile on the missing `wallpaper_animation_failure_t` and the old two/three
  argument cover/start APIs.
- Runtime fallback: the new interaction assertions rejected the animation
  cover being restored after start/terminal failure; the expected source is a
  different built-in descriptor.
- Value contract: the existing gate failed first on the stale navigation value
  for `APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN`.

### GREEN

- `WALLPAPER_ANIMATION_PLAYER_TESTS_OK cases=10`: real Host package reads
  classify cover READ/FORMAT/frame-zero CRC and start READ/FORMAT/header CRC.
- Runtime and interaction tests pass cover/start/terminal READ, CRC, and FORMAT
  fallback behavior. Only CRC/FORMAT post CORRUPT. The integration marker
  reports `wallpaper_alloc=874 wallpaper_free=874`.
- The per-cache-entry test fails items 22 and 11 independently, posts CORRUPT
  only for item 22's CRC, renders a built-in, then clears both injected faults
  and proves both entries retry to READY with one successful cover release each.
- Value-contract, component-layering, LVGL ownership, and launcher-layering
  gates all pass. The value gate covers CORRUPT 24, navigation 28 through 31,
  REBIND 32, COUNT 33, symbol existence, and adversarial mutation rejection.
- Full configured Host build and every `*_run` target pass.
- `tests/run-tests.ps1 -Suite all` completed with only two Task 6 residue
  failures: the performance gate still names the removed BSP animation source,
  and the BLE review gate still expects the pre-CORRUPT navigation ABI.

## Final review fix: serialized corrupt deletion retry

### RED

- `wallpaper_runtime_test` failed when current CRC and neighbor FORMAT posted
  two CORRUPT commands in one state instead of serializing one item.
- `app_interaction_bindings_test` rejected a still-visible non-selected custom
  neighbor, proving the task path was incorrectly selected-only for CORRUPT.
- Added follow-up RED coverage for ordinary DELETE neighbor rejection,
  DELETE_FAILED pause, and bounded recovery when `post_command` returns false.

### GREEN

- Corruption pending state is per cache entry (maximum three visible items),
  while one runtime item is attempted at a time. Successful retry or catalog
  removal clears that entry; catalog removal advances to the next pending item.
- A queued command is retried only on a new state sequence. Bridge post failure
  is not treated as accepted and uses at most three 20 ms one-shot attempts per
  state before waiting for a later state change. DELETE_PENDING and
  DELETE_FAILED pause automatic attempts.
- The task allows CORRUPT to delete any still-visible custom item through the
  existing task-owned DELETE_ITEM worker and catalog normalization. Ordinary
  confirmed DELETE remains selected-only. Duplicate commands while delete owns
  I/O create no second worker command.
- The runtime-to-task test covers a neighbor CRC ignored under transfer owner,
  retry after owner release, exactly one worker deletion, duplicate-state
  suppression, and pending cleanup after catalog removal.

### Verification

- Focused runtime, surface, app interaction, catalog task, and app bridge Host
  targets passed.
- Full configured Host build passed all `*_run` targets.
- component-layering, LVGL ownership, launcher-layering, wallpaper value
  contract, and wallpaper BLE review gates passed.
- `git diff --check` passed with only Windows line-ending conversion warnings.
