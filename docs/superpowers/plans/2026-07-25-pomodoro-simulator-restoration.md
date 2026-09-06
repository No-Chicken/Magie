# Pomodoro Simulator Restoration Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Restore the current Simulator Pomodoro face and four-digit settings interaction exactly enough for firmware acceptance while retaining the accepted two-second release-confirmed direct exit.

**Architecture:** The existing Pomodoro Domain remains the timer source of truth. A persistent LVGL View owns one stable object tree and updates it in place; the Controller only translates typed commands and snapshots. The current Simulator revision is a read-only visual and interaction reference, recorded by the porting lock rather than copied as an architectural dependency.

**Tech Stack:** ESP-IDF 5.5.4, C11, LVGL 9, typed `app_events`, PowerShell/MinGW host tests, read-only Windows Simulator reference.

## Global Constraints

- Work only in `C:/EEBadge-fw` on `feature/eebadge-firmware-port`.
- Do not modify `C:/Users/landin/Desktop/kingham/EEPaki/simulator`.
- Do not push any remote.
- Use Simulator commit `0aa5353a5f4aba38bd76200d44fe8db16766de26` as the exact source revision.
- Keep all user-visible Pomodoro copy English.
- Do not change the accepted Launcher icon or Launcher navigation.
- Keep the accepted 2,000 ms release-confirmed direct-exit behavior.
- The View cannot include Domain, Provider, task, Bluetooth, or storage headers.
- Every task starts RED, becomes GREEN, receives an independent review, and commits only its scoped files.

---

### Task 1: Lock the current Simulator source and define parity assertions

**Files:**
- Modify: `esp32/porting/source-lock.json`
- Modify: `esp32/porting/source-map.json`
- Modify: `esp32/tests/porting/source-integrity.test.ps1`
- Modify: `esp32/tests/architecture/codex-pomodoro-ui.test.ps1`

**Reference files, read-only:**
- `C:/Users/landin/Desktop/kingham/EEPaki/simulator/apps/pomodoro/src/pomodoro_view.c`
- `C:/Users/landin/Desktop/kingham/EEPaki/simulator/apps/pomodoro/src/pomodoro_view.h`
- `C:/Users/landin/Desktop/kingham/EEPaki/simulator/apps/pomodoro/src/pomodoro_state.c`
- `C:/Users/landin/Desktop/kingham/EEPaki/simulator/apps/pomodoro/src/pomodoro_state.h`

- [ ] **Step 1: Add failing source and UI contract assertions**

Require the source lock to name the full Simulator commit above. Extend the
Pomodoro architecture gate to require:

```text
surface 464 x 464
background 0x080D18
track 0x24354F
card 0x17243A
focus accent 0xFF6B4A
break accent 0x66E3FF
main arc 258 x 258, y=92, width=16, rotation=270
title, status, timer, ordinal, task, primary, reset, four dots
settings overlay with four independent rollers
no lv_obj_clean in state rendering
no lv_async_call in state rendering
```

Require the English strings `Pomodoro`, `Ready to focus`, `Focusing`,
`Short break`, `Long break`, `Session`, `Focus task`, `Set duration`,
`Swipe digits to adjust`, `Cancel`, and `Confirm`.

- [ ] **Step 2: Run the focused tests and verify RED**

```powershell
& C:\EEBadge-fw\esp32\tests\porting\source-integrity.test.ps1
& C:\EEBadge-fw\esp32\tests\architecture\codex-pomodoro-ui.test.ps1
```

Expected: the old source lock and simplified one-roller View violate the new
contract.

- [ ] **Step 3: Update only the recorded source revision and Pomodoro mappings**

Update the source lock to the exact commit. Recalculate the complete source-set
digest using the repository's existing integrity procedure. Update Pomodoro
mapping entries to include both View header and implementation and describe
them as `adapt-required`; retain all other source responsibilities.

- [ ] **Step 4: Keep the architecture test RED for implementation**

Run the porting integrity test and confirm it is GREEN. Run the Pomodoro UI gate
and confirm it remains RED because the production View has not changed yet.

- [ ] **Step 5: Commit**

```powershell
git add -- esp32/porting/source-lock.json `
  esp32/porting/source-map.json `
  esp32/tests/porting/source-integrity.test.ps1 `
  esp32/tests/architecture/codex-pomodoro-ui.test.ps1
git commit -m "test: lock current pomodoro simulator contract"
```

---

### Task 2: Create a host-testable persistent Pomodoro View

**Files:**
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_view.h`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_view.c`
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Create: `esp32/tests/host/pomodoro_view_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`

**Interfaces:**

```c
typedef struct {
    lv_obj_t *surface;
    lv_obj_t *main_arc;
    lv_obj_t *status;
    lv_obj_t *timer;
    lv_obj_t *timer_hit;
    lv_obj_t *ordinal;
    lv_obj_t *task;
    lv_obj_t *primary;
    lv_obj_t *reset;
    lv_obj_t *hold_arc;
    lv_obj_t *dots[4];
    lv_obj_t *settings_overlay;
    lv_obj_t *settings_panel;
    lv_obj_t *rollers[4];
    lv_obj_t *settings_hint;
    lv_obj_t *cancel;
    lv_obj_t *confirm;
    pomodoro_view_callbacks_t callbacks;
    uint8_t active_phase;
    bool settings_open;
} pomodoro_view_t;

bool pomodoro_view_create(
    pomodoro_view_t *view,
    lv_obj_t *parent,
    const pomodoro_view_callbacks_t *callbacks);
void pomodoro_view_update(
    pomodoro_view_t *view,
    const app_ui_pomodoro_state_t *state);
void pomodoro_view_set_hold_progress(
    pomodoro_view_t *view, bool active, uint8_t percent);
void pomodoro_view_destroy(pomodoro_view_t *view);
```

The final header may add named widget references required by the locked
Simulator tree, but `pomodoro_view_t` remains a fixed-size owner of widget
pointers and local settings state. It contains no business timer state.

- [ ] **Step 1: Add a failing object-lifetime test**

Build once, update 120 sequential timer snapshots, change focus to short break,
and update hold progress. Assert:

```c
fake_lvgl_live_object_count() == initial_live_objects;
fake_lvgl_registered_callback_count() == initial_callbacks;
fake_lvgl_clean_call_count() == 0;
```

Also assert exact geometry, color tokens, text, four dot states, arc value, and
that every fixed text container has explicit width, height, and long mode.

- [ ] **Step 2: Run the focused host target and verify RED**

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
```

Expected: the new View interface and fake instrumentation do not exist.

- [ ] **Step 3: Expand only the deterministic fake-LVGL surface needed**

Add recorded getters for object count, callback count, clean calls, geometry,
text, long mode, arc range/value, colors, flags, and validity. Implement roller
APIs in Task 3, not here. The fake must not execute asynchronous work
synchronously as a substitute for production lifetime behavior.

- [ ] **Step 4: Build the stable face once**

Create the complete object tree with:

```text
464 x 464 circular surface
258 x 258 main arc at x=103, y=92
16 px arc width, rotation 270
title and status above/inside the arc
timer hit target and timer label
session ordinal and Focus task label
primary and reset buttons
four session dots
420 x 420 hold-progress arc above normal content
```

Register callbacks once. `pomodoro_view_update()` changes only label text,
arc value/color, button copy/style, visibility, and dot colors. Do not call
`lv_obj_clean()`, rebuild the tree, or enqueue asynchronous render work.

- [ ] **Step 5: Run the host and architecture tests**

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
& C:\EEBadge-fw\esp32\tests\architecture\codex-pomodoro-ui.test.ps1
```

Expected: persistent-object assertions pass; the architecture test may remain
RED only for the not-yet-built four-roller overlay.

- [ ] **Step 6: Commit**

```powershell
git add -- esp32/components/ui/apps/pomodoro/pomodoro_view.c `
  esp32/components/ui/apps/pomodoro/pomodoro_view.h `
  esp32/tests/host/fakes/include/lvgl.h `
  esp32/tests/host/fakes/fake_lvgl.c `
  esp32/tests/host/pomodoro_view_test.c `
  esp32/tests/host/CMakeLists.txt
git commit -m "feat: restore persistent pomodoro face"
```

---

### Task 3: Implement the four-digit inertial settings overlay

**Files:**
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_view.h`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_view.c`
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Modify: `esp32/tests/host/pomodoro_view_test.c`
- Modify: `esp32/tests/architecture/codex-pomodoro-ui.test.ps1`

- [ ] **Step 1: Add failing digit and lifecycle tests**

Open settings at `25:00` and assert selections `2,5,0,0`. Cover:

```text
M1: 0..9
M2: 0..9
S1: 0..5
S2: 0..9
00:00 -> Confirm disabled, "Set at least 1 second"
00:01 -> Confirm enabled, callback seconds=1
99:59 -> callback seconds=5999
Cancel -> no duration callback
Confirm/Cancel -> overlay hidden, base object count unchanged
```

Assert all rollers use infinite mode, momentum, elastic scrolling, and centered
snap. Assert opening the overlay invokes the settings callback before roller
interaction and the overlay cannot invoke hold-begin.

- [ ] **Step 2: Run the focused host test and verify RED**

Expected: the stable View has no four-digit modal.

- [ ] **Step 3: Add the modal to the persistent tree**

Create overlay, panel, heading, hint, four rollers, colon, validation hint,
Cancel, and Confirm once. Hide them outside settings. Convert the current
duration to four digits on every closed-to-open transition. Read selections
only on roller release or Confirm; do not commit on
`LV_EVENT_VALUE_CHANGED`.

Use:

```c
seconds = (uint32_t)(m1 * 10U + m2) * 60U +
          (uint32_t)(s1 * 10U + s2);
```

`00:00` disables Confirm. Confirm sends the active phase and seconds through
the callback, then closes. Cancel closes without a duration callback.

- [ ] **Step 4: Complete fake roller support and pass tests**

Record roller option strings, selected index, mode, scroll flags, and snap.
Exercise `RELEASED`, Cancel, Confirm, `PRESS_LOST`, and View destruction.

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
& C:\EEBadge-fw\esp32\tests\architecture\codex-pomodoro-ui.test.ps1
```

Expected: both pass, including every range edge.

- [ ] **Step 5: Commit**

```powershell
git add -- esp32/components/ui/apps/pomodoro `
  esp32/tests/host/fakes/include/lvgl.h `
  esp32/tests/host/fakes/fake_lvgl.c `
  esp32/tests/host/pomodoro_view_test.c `
  esp32/tests/architecture/codex-pomodoro-ui.test.ps1
git commit -m "feat: restore pomodoro digit settings"
```

---

### Task 4: Convert the Controller to stable in-place rendering

**Files:**
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_controller.c`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_controller.h`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_view.c`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_view.h`
- Modify: `esp32/components/ui/common/lv_lib_pm.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/page_manager_test.c`
- Modify: `esp32/tests/host/pomodoro_view_test.c`
- Modify: `esp32/tests/architecture/codex-pomodoro-ui.test.ps1`

- [ ] **Step 1: Add failing controller lifecycle tests**

Assert:

```text
build -> one pomodoro_view_create
120 state snapshots -> 120 updates, zero rebuilds
settings open -> HOLD_CANCEL then PAUSE
Confirm -> SET_DURATION for current phase
leave/destroy -> HOLD_CANCEL and one view destroy
exit_requested -> pm_goto_direct("launcher")
```

Cover destruction immediately after settings interaction and after a timer
snapshot. There must be no queued callback that can access a destroyed View.

- [ ] **Step 2: Run host tests and verify RED**

Expected: the Controller still calls `lv_obj_clean`, `pomodoro_view_stop`, and
`lv_async_call`.

- [ ] **Step 3: Hold one View instance for the page lifetime**

Remove `render_with_callbacks()`, `render_async()`, `lv_obj_clean()`, and all
render-queued state. Build the View once, pass every typed snapshot to
`pomodoro_view_update()`, and update hold progress in place.

After the Controller owns one `pomodoro_view_t`, remove the temporary Task-2
legacy View wrapper, two/three-argument hold-progress dispatch macro, and all
legacy render/stop declarations. The final firmware must expose only the
fixed-owner View API. Remove the corresponding legacy-only host-test block
from `pomodoro_view_test.c`; retain all direct owner lifetime, geometry,
settings, roller, failure-injection, and callback tests.

Because page Controllers own static View instances, Page Manager navigation to
the already-current page must return `ESP_OK` as a no-op before target build.
Cover both animated and direct same-page requests in `page_manager_test.c`;
they must not build, leave, destroy, enter, allocate an object, or add a timer.

Opening settings posts `APP_UI_CMD_HOLD_CANCEL`, posts
`APP_UI_CMD_POMODORO_PAUSE` only when running, then opens the local overlay.
Cancel does not resume automatically. Confirm posts the existing typed
duration command. Exit remains `pm_goto_direct("launcher")`.

- [ ] **Step 4: Run focused and all host tests**

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
```

Expected: stable lifetime and typed-event assertions pass.

- [ ] **Step 5: Commit**

```powershell
git add -- esp32/components/ui/apps/pomodoro/pomodoro_controller.c `
  esp32/components/ui/apps/pomodoro/pomodoro_controller.h `
  esp32/components/ui/apps/pomodoro/pomodoro_view.c `
  esp32/components/ui/apps/pomodoro/pomodoro_view.h `
  esp32/components/ui/common/lv_lib_pm.c `
  esp32/tests/host/app_interaction_bindings_test.c `
  esp32/tests/host/page_manager_test.c `
  esp32/tests/host/pomodoro_view_test.c `
  esp32/tests/architecture/codex-pomodoro-ui.test.ps1
git commit -m "fix: update pomodoro view in place"
```

---

### Task 5: Preserve Domain behavior and complete exit/settings regression

**Files:**
- Modify: `esp32/tests/host/domain_models_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`
- Modify: `docs/architecture/firmware-architecture.md`

- [ ] **Step 1: Add the full behavior matrix**

Cover focus, short break, long break, focus ordinal 1 through 4, start, pause,
reset, and durations `1`, `1500`, and `5999` seconds. Re-run the accepted hold
matrix:

```text
release at 1999 ms -> no exit
release at 2000 ms -> exit requested
progress reaches 100% without release -> no exit
PRESS_LOST / INDEV_RESET / CANCEL -> no exit
settings open / leave / destroy -> cancel
confirmed exit -> direct Launcher transition
```

- [ ] **Step 2: Verify the current Domain passes unchanged**

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
```

If a Domain change is required, stop and document the mismatch against the
approved design before changing production behavior. Visual restoration alone
must not rewrite phase logic.

Update the Simulator-interaction parity gate so it accepts the restored
Pomodoro View's named color-token chain only when it proves both
`COLOR_CARD = 0x17243A` and `lv_color_hex(COLOR_CARD)`. Do not weaken or remove
the accepted card-color requirement, and keep literal use valid for other
Apps.

- [ ] **Step 3: Document stable ownership**

Record that Domain owns phase time and hold state, Controller owns typed
mapping, and View owns persistent widgets plus temporary roller selections.
Explicitly prohibit per-tick page rebuild and View-side timer arithmetic.

- [ ] **Step 4: Run all automated tests**

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1
git diff --check
```

Expected: `EEBADGE_TESTS_OK suite=all ... failures=0`.

- [ ] **Step 5: Commit**

```powershell
git add -- esp32/tests/host/domain_models_test.c `
  esp32/tests/host/app_interaction_bindings_test.c `
  esp32/tests/architecture/simulator-interaction-parity.test.ps1 `
  docs/architecture/firmware-architecture.md
git commit -m "docs: lock restored pomodoro ownership"
```

---

### Task 6: Build, flash, and visually accept Pomodoro

**Files:**
- Verify only.
- Evidence under `esp32/artifacts/acceptance/pomodoro-restoration/`.

- [ ] **Step 1: Capture the read-only Simulator reference**

Build and launch the `466 x 466` Simulator from the locked revision without
editing it. Capture the default face, running focus, short break, long break,
settings `25:00`, settings validation `00:00`, and hold-progress screenshots.
Visually inspect disc clipping, text containers, spacing, arc geometry, dots,
button targets, and modal alignment. Record absolute screenshot paths and
`outside_disc=0` evidence.

- [ ] **Step 2: Run a clean firmware build**

```powershell
Set-Location C:\EEBadge-fw\esp32
& C:\EEBadge-fw\esp32\tools\build.ps1 -Clean
```

Record artifact path, size, SHA-256, commit, and source digest.

- [ ] **Step 3: Flash and capture bounded diagnostics**

```powershell
& C:\EEBadge-fw\esp32\tools\doctor.ps1 -Port COM3
& C:\EEBadge-fw\esp32\tools\flash.ps1 -Port COM3
```

Verify no reset loop, watchdog, Guru Meditation, stack overflow, invalid LVGL
object access, or heap exhaustion.

- [ ] **Step 4: Physical acceptance**

Compare the real device with every Simulator reference state. Exercise all
four rollers with momentum, Cancel, Confirm, `00:00`, `99:59`, start/pause,
reset, phase colors, all dots, and the full release-confirmed exit matrix.
Observe at least two minutes of per-second updates and confirm no progressive
refresh, object growth, or restart.

- [ ] **Step 5: Report without pushing**

Report commits, automated tests, screenshot evidence, framebuffer scan,
firmware identity, COM3 flash, and physical observations. Explicitly state that
no remote push occurred.
