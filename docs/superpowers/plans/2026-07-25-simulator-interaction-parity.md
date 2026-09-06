# Simulator Interaction Parity Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Restore the Simulator Launcher icons, 2,000 ms release-confirmed
long-press feedback, and direct App-to-Launcher return for Wallpaper,
Pomodoro, and Codex Usage on the ESP32-S3 target.

**Architecture:** Preserve the EEBadge `app_events -> app task/domain -> UI
controller -> UI view` boundaries. LVGL Views emit typed hold actions,
business tasks advance the existing hold state machines and publish snapshots,
Controllers update overlays or request immediate navigation, and the Page
Manager keeps animated and direct navigation as separate public operations.

**Tech Stack:** ESP-IDF 5.5.x, FreeRTOS, LVGL 9.x, PowerShell regression
tests, C host tests, Waveshare ESP32-S3-Touch-AMOLED-1.75C, COM3.

## Global Constraints

- Do not modify `C:/Users/landin/Desktop/kingham/EEPaki/simulator`.
- Use the Simulator implementations as the visual and interaction authority.
- Keep the target work in `C:/EEBadge-fw` on
  `feature/eebadge-firmware-port`.
- Do not create a branch name containing `codex`, `agent`, or `agents`.
- Do not overwrite or discard the pre-existing uncommitted candidate changes.
- Do not push any branch or commit without separate user confirmation.
- All three long-press durations are exactly `2,000 ms`.
- Reaching `100%` does not exit until `LV_EVENT_RELEASED`.
- `LV_EVENT_PRESS_LOST`, `LV_EVENT_INDEV_RESET`, and `LV_EVENT_CANCEL`
  cancel the hold.
- Completed hold returns directly to the same Launcher card without a screen
  movement animation.
- Normal Launcher card movement and App opening remain animated.
- Animation modules do not own business state or routing decisions.

---

### Task 1: Audit and prove the regression boundary

**Files:**
- Test:
  `esp32/tests/architecture/simulator-interaction-parity.test.ps1`
- Reference:
  `docs/superpowers/specs/2026-07-25-simulator-interaction-parity-design.md`

**Interfaces:**
- Consumes: the approved icon geometry, event lifecycle, and direct-exit
  contract.
- Produces: one deterministic static regression test used by later tasks.

- [ ] **Step 1: Record the existing candidate scope without changing it**

Run:

```powershell
git -C C:\EEBadge-fw status --short
git -C C:\EEBadge-fw diff --stat
git -C C:\EEBadge-fw diff --check
```

Expected: the 25 candidate files and the parity test are visible, no staged
files exist, and `diff --check` reports no whitespace errors.

- [ ] **Step 2: Verify the test is red on the clean committed baseline**

Run:

```powershell
$auditRoot = Join-Path ([IO.Path]::GetTempPath()) (
    'eebadge-parity-red-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $auditRoot | Out-Null
git -C C:\EEBadge-fw archive --format=tar `
    -o (Join-Path $auditRoot 'head.tar') HEAD
tar -xf (Join-Path $auditRoot 'head.tar') -C $auditRoot
Copy-Item `
    C:\EEBadge-fw\esp32\tests\architecture\simulator-interaction-parity.test.ps1 `
    (Join-Path $auditRoot `
        'esp32\tests\architecture\simulator-interaction-parity.test.ps1')
& (Join-Path $auditRoot `
    'esp32\tests\architecture\simulator-interaction-parity.test.ps1')
```

Expected: exit code `1` with:

```text
Wallpaper launcher icon differs from Simulator:
lv_obj_set_size(back_tile, 92, 72)
```

- [ ] **Step 3: Verify the same test is green on the candidate**

Run:

```powershell
& C:\EEBadge-fw\esp32\tests\architecture\simulator-interaction-parity.test.ps1
```

Expected:

```text
EEBADGE_SIMULATOR_PARITY_OK icons=3 hold_arc=420 direct_exit=1
```

- [ ] **Step 4: Audit the test assertions against the approved design**

The test must assert these actual source tokens:

```powershell
'lv_obj_set_size(back_tile, 92, 72)'
'lv_obj_set_size(tile, 112, 112)'
'lv_obj_set_size(ring, 58, 58)'
'lv_obj_set_size(leaf, 16, 8)'
'lv_obj_set_size(center, 42, 42)'
'LV_EVENT_PRESSED'
'LV_EVENT_RELEASED'
'LV_EVENT_PRESS_LOST'
'LV_EVENT_INDEV_RESET'
'LV_EVENT_CANCEL'
'pm_goto_direct("launcher")'
```

It must reject both simplified exit mechanisms:

```powershell
if ($entry.Text.Contains('LV_EVENT_LONG_PRESSED')) { throw }
if ($controller -match '\bpm_goto\s*\(\s*"launcher"\s*\)') { throw }
```

Do not commit yet; this test is committed with the UI implementation in
Task 4 so every committed implementation state remains green.

---

### Task 2: Separate immediate return from animated navigation

**Files:**
- Modify: `esp32/components/ui/common/lv_lib_pm.h`
- Modify: `esp32/components/ui/common/lv_lib_pm.c`
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Modify: `esp32/tests/host/page_manager_test.c`

**Interfaces:**
- Consumes: the existing `pm_goto(const char *name)` and
  `load_index(int index, bool animate)` lifecycle.
- Produces:
  `esp_err_t pm_goto_direct(const char *name)`.

- [ ] **Step 1: Verify the Page Manager test is red without production changes**

In an isolated `git archive HEAD` copy, overlay only the modified fake-LVGL
and `page_manager_test.c` files, then run:

```powershell
& .\esp32\tests\host\business-runtime-contract.test.ps1
```

Expected: compilation fails because `pm_goto_direct` is not declared or
defined. A test error caused by a missing compiler is not an acceptable red
result.

- [ ] **Step 2: Keep the animated API unchanged**

The existing public function remains:

```c
esp_err_t pm_goto(const char *name)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    return load_index(idx, s_current >= 0);
}
```

- [ ] **Step 3: Add the immediate public API**

Add to `lv_lib_pm.h`:

```c
/** Build and show a page immediately without a slide transition. */
esp_err_t pm_goto_direct(const char *name);
```

Add to `lv_lib_pm.c`:

```c
esp_err_t pm_goto_direct(const char *name)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    return load_index(idx, false);
}
```

For the non-animated path, retain the old active screen before creating the
new one and delete it only after `on_leave`, load, destination `on_enter`
preparation, and the previous page's `destroy` callback have completed:

```c
lv_obj_t *previous_screen = lv_screen_active();
/* create and load screen */
if (prev && previous_screen != NULL && previous_screen != screen) {
    lv_obj_delete(previous_screen);
}
```

- [ ] **Step 4: Assert lifecycle and absence of animation**

The host test calls:

```c
assert(pm_goto_direct("b") == ESP_OK);
assert(fake_lvgl_live_timer_count() == 0U);
assert(fake_lvgl_live_object_count() == 1U);
```

It also asserts the existing callback sequence remains:

```text
destination build -> previous on_leave -> previous destroy ->
destination on_enter
```

Use the fake `lv_screen_active()` implementation to make the active-screen
ownership assertion exercise real Page Manager code.

- [ ] **Step 5: Run the focused host suite**

Run:

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
```

Expected: all host tests pass with `failures=0`.

- [ ] **Step 6: Commit only the Page Manager unit**

Run:

```powershell
git -C C:\EEBadge-fw add -- `
  esp32/components/ui/common/lv_lib_pm.h `
  esp32/components/ui/common/lv_lib_pm.c `
  esp32/tests/host/fakes/include/lvgl.h `
  esp32/tests/host/fakes/fake_lvgl.c `
  esp32/tests/host/page_manager_test.c
git -C C:\EEBadge-fw diff --cached --check
git -C C:\EEBadge-fw commit -m "fix: add direct launcher return"
```

---

### Task 3: Wire the typed long-press state pipeline

**Files:**
- Modify:
  `esp32/components/app_events/include/eebadge/events/ui_command.h`
- Modify:
  `esp32/components/app_events/include/eebadge/events/ui_state.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.c`
- Modify: `esp32/components/app/tasks/task_pomodoro.h`
- Modify: `esp32/components/app/tasks/task_pomodoro.c`
- Modify: `esp32/components/app/tasks/task_codex_usage.h`
- Modify: `esp32/components/app/tasks/task_codex_usage.c`
- Modify: `esp32/components/app/tasks/task_runtime.c`
- Modify: `esp32/tests/host/domain_models_test.c`
- Modify: `esp32/tests/host/business-runtime-contract.test.ps1`

**Interfaces:**
- Consumes:
  `wallpaper_state_*hold*`, `pomodoro_state_hold_*`, and
  `codex_usage_state_*hold*`.
- Produces:
  `APP_UI_CMD_HOLD_BEGIN`, `APP_UI_CMD_HOLD_RELEASE`,
  `APP_UI_CMD_HOLD_CANCEL`, plus `hold_active`, `hold_percent`, and
  `exit_requested` in the three App snapshots.

- [ ] **Step 1: Verify task tests are red on the clean baseline**

Overlay only the modified event headers, task tests, and
`domain_models_test.c` into an isolated `git archive HEAD` copy. Run:

```powershell
& .\esp32\tests\run-tests.ps1 -Suite host
```

Expected: compilation fails because the typed hold commands and snapshot
fields do not exist.

- [ ] **Step 2: Add typed commands and snapshot fields**

The command enum contains:

```c
APP_UI_CMD_HOLD_BEGIN,
APP_UI_CMD_HOLD_RELEASE,
APP_UI_CMD_HOLD_CANCEL,
```

Each of `app_ui_wallpaper_state_t`, `app_ui_pomodoro_state_t`, and
`app_ui_codex_usage_state_t` contains:

```c
uint8_t hold_active;
uint8_t hold_percent;
uint8_t exit_requested;
```

Do not add LVGL types or pointers to these headers.

- [ ] **Step 3: Advance holds in the single business runtime**

`task_runtime_tick()` calls the three task tick functions with the same
monotonic `now_ms`:

```c
(void)task_wallpaper_tick(&runtime->wallpaper, now_ms);
(void)task_pomodoro_tick(&runtime->pomodoro, now_ms);
(void)task_codex_usage_tick(&runtime->codex_usage, now_ms);
```

Wallpaper stores `hold_started_ms` in its task because its imported Domain
accepts elapsed time. Pomodoro and Codex Usage use the Domain's monotonic
start time. Their task tick functions call these exact Domain APIs:

```c
wallpaper_state_update_hold(&task->state, elapsed_ms);
pomodoro_state_hold_update(&task->state, now_ms);
codex_usage_state_update_hold(&task->state, now_ms);
```

- [ ] **Step 4: Implement release-confirmed exit**

Wallpaper uses:

```c
changed = wallpaper_state_begin_hold(&task->state);
(void)wallpaper_state_update_hold(&task->state, elapsed_ms);
(void)wallpaper_state_release_hold(&task->state);
wallpaper_state_cancel_hold(&task->state);
```

Wallpaper keeps the Simulator's embedded behavior:

```c
task->exit_requested =
    ready && page == WALLPAPER_PAGE_GALLERY;
```

A completed hold in Wallpaper fullscreen returns to the gallery instead of
exiting the App.

Pomodoro uses:

```c
changed = pomodoro_state_hold_begin(&task->state, now_ms);
(void)pomodoro_state_hold_update(&task->state, now_ms);
task->exit_requested = pomodoro_state_hold_release(&task->state);
pomodoro_state_hold_cancel(&task->state);
```

Codex Usage uses:

```c
changed = codex_usage_state_begin_hold(&task->state, now_ms);
(void)codex_usage_state_update_hold(&task->state, now_ms);
task->exit_requested = codex_usage_state_release_hold(&task->state);
codex_usage_state_cancel_hold(&task->state);
```

In every task, begin clears a stale exit request, release updates progress
using the release timestamp before asking the Domain for the exit decision,
and cancel clears active progress plus `exit_requested`.

- [ ] **Step 5: Publish read-only progress and exit state**

`task_wallpaper_take_state()` copies:

```c
message->payload.wallpaper.hold_active =
    task->state.hold_active ? 1U : 0U;
message->payload.wallpaper.hold_percent =
    wallpaper_state_hold_percent(&task->state);
message->payload.wallpaper.exit_requested =
    task->exit_requested ? 1U : 0U;
```

`task_pomodoro_take_state()` copies `task->state.hold_active`,
`task->state.hold_percent`, and `task->exit_requested` to the corresponding
Pomodoro snapshot fields. `task_codex_usage_take_state()` copies
`task->state.hold_active`,
`codex_usage_state_hold_percent(&task->state)`, and
`task->exit_requested` to the corresponding Codex Usage fields.

`APP_UI_CMD_REQUEST_STATE` clears stale `exit_requested` before publishing
the current snapshot.

- [ ] **Step 6: Cover the 1,999/2,000 ms boundary**

For Wallpaper, Pomodoro, and Codex Usage, host tests construct
`app_ui_command_t` values with `APP_UI_CMD_HOLD_BEGIN`,
`APP_UI_CMD_HOLD_RELEASE`, and `APP_UI_CMD_HOLD_CANCEL`. Each test calls the
corresponding `task_*_handle_command()`, `task_*_tick()`, and
`task_*_take_state()` functions at `0`, `1,999`, and `2,000 ms`, then asserts:

```c
assert(!snapshot.exit_requested);
assert(snapshot.hold_percent == 100U);
assert(snapshot.exit_requested);
assert(!snapshot.hold_active);
assert(snapshot.hold_percent == 0U);
assert(!snapshot.exit_requested);
```

- [ ] **Step 7: Run host tests and commit the pipeline**

Run:

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
```

Expected: all host tests pass with `failures=0`.

Then stage exactly the files listed in this task, check the staged diff, and
commit:

```powershell
git -C C:\EEBadge-fw commit -m "fix: restore app hold state pipeline"
```

---

### Task 4: Restore icons, hold overlays, and Controller exit behavior

**Files:**
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_view.h`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_view.c`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_controller.c`
- Modify: `esp32/components/ui/apps/codex_usage/codex_usage_view.h`
- Modify: `esp32/components/ui/apps/codex_usage/codex_usage_view.c`
- Modify: `esp32/components/ui/apps/codex_usage/codex_usage_controller.c`
- Create:
  `esp32/tests/architecture/simulator-interaction-parity.test.ps1`

**Interfaces:**
- Consumes: typed hold commands, snapshot hold fields, and
  `pm_goto_direct`.
- Produces: Simulator-matching icons and long-press presentation.

- [ ] **Step 1: Implement the three exact icon renderers**

Wallpaper creates the two photo tiles:

```c
lv_obj_set_size(back_tile, 92, 72);
lv_obj_align(back_tile, LV_ALIGN_CENTER, -10, -10);
lv_obj_set_style_bg_color(back_tile, lv_color_hex(0x8CB9FF), 0);

lv_obj_set_size(front_tile, 92, 72);
lv_obj_align(front_tile, LV_ALIGN_CENTER, 10, 10);
lv_obj_set_style_bg_color(front_tile, lv_color_hex(0x355DA8), 0);
```

Pomodoro creates the reviewed tile, ring, and leaf:

```c
lv_obj_set_size(tile, 112, 112);
lv_obj_set_style_bg_color(tile, lv_color_hex(0x17243A), 0);
lv_obj_set_style_border_color(tile, lv_color_hex(0xFF6B4A), 0);
lv_obj_set_size(ring, 58, 58);
lv_arc_set_rotation(ring, 270);
lv_arc_set_value(ring, 76);
lv_obj_set_size(leaf, 16, 8);
lv_obj_set_style_bg_color(leaf, lv_color_hex(0x66E3A4), 0);
```

Codex Usage creates the reviewed tile and center circle:

```c
lv_obj_set_size(tile, 112, 112);
lv_obj_set_style_bg_color(tile, lv_color_hex(0x202A44), 0);
lv_obj_set_style_border_color(tile, lv_color_hex(0x74A7FF), 0);
lv_obj_set_size(center, 42, 42);
lv_obj_set_style_bg_color(center, lv_color_hex(0x74A7FF), 0);
```

- [ ] **Step 2: Replace `LV_EVENT_LONG_PRESSED` with the full lifecycle**

Each View callback table provides:

```c
void (*hold_begin)(void *context);
void (*hold_release)(void *context);
void (*hold_cancel)(void *context);
```

Each registered hold target receives:

```c
LV_EVENT_PRESSED
LV_EVENT_RELEASED
LV_EVENT_PRESS_LOST
LV_EVENT_INDEV_RESET
LV_EVENT_CANCEL
```

The event callback maps only pressed to begin and released to release; all
three interruption events map to cancel.

- [ ] **Step 3: Add the foreground hold overlay**

Each View creates:

```c
s_hold_arc = lv_arc_create(parent);
lv_obj_set_size(s_hold_arc, 420, 420);
lv_obj_center(s_hold_arc);
lv_arc_set_range(s_hold_arc, 0, 100);
lv_arc_set_rotation(s_hold_arc, 270);
lv_obj_set_style_arc_width(s_hold_arc, 10, LV_PART_INDICATOR);
lv_obj_set_style_arc_color(
    s_hold_arc, lv_color_white(), LV_PART_INDICATOR);
lv_obj_add_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
```

`*_view_set_hold_progress(bool active, uint8_t percent)` clamps percent to
`100`, updates the arc, moves it to the foreground when active, and hides it
when inactive. Codex Usage also updates its Simulator hold label.

- [ ] **Step 4: Wire Views to typed commands**

Each Controller callback posts only:

```c
APP_UI_CMD_HOLD_BEGIN
APP_UI_CMD_HOLD_RELEASE
APP_UI_CMD_HOLD_CANCEL
```

The Controller does not calculate elapsed time. On each snapshot it calls:

```c
wallpaper_view_set_hold_progress(
    s_state.hold_active != 0U, s_state.hold_percent);
pomodoro_view_set_hold_progress(
    s_state.hold_active != 0U, s_state.hold_percent);
codex_usage_view_set_hold_progress(
    s_state.hold_active != 0U, s_state.hold_percent);
```

- [ ] **Step 5: Return directly only after business confirmation**

Each Controller handles:

```c
if (next.exit_requested != 0U) {
    (void)pm_goto_direct("launcher");
    return;
}
```

Wallpaper may additionally return directly when its state reaches
`WALLPAPER_PAGE_APP_HOME`; fullscreen completion must first render the
gallery and must not exit.

- [ ] **Step 6: Run the parity and architecture suites**

Run:

```powershell
& C:\EEBadge-fw\esp32\tests\architecture\simulator-interaction-parity.test.ps1
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite architecture
```

Expected:

```text
EEBADGE_SIMULATOR_PARITY_OK icons=3 hold_arc=420 direct_exit=1
```

The following suite summary must end with `failures=0`:

```text
EEBADGE_TESTS_OK suite=architecture
```

- [ ] **Step 7: Commit the UI parity unit**

Stage exactly the ten files listed in this task and commit:

```powershell
git -C C:\EEBadge-fw commit -m "fix: restore simulator app interactions"
```

---

### Task 5: Update the permanent architecture contract

**Files:**
- Modify: `docs/architecture/firmware-architecture.md`

**Interfaces:**
- Consumes: the approved design and implemented public interfaces.
- Produces: a durable rule preventing later simplification regressions.

- [ ] **Step 1: Document the interaction authority**

Add a contract stating:

```text
Wallpaper, Pomodoro, and Codex Usage Launcher icons must retain their
Simulator object geometry and colors. Their embedded exit gesture is a
2,000 ms progress hold confirmed on release; interruption cancels it.
Completed embedded exit uses pm_goto_direct("launcher"). Ordinary page
navigation continues to use pm_goto() animation.
```

The architecture text must keep View, Controller, task/Domain, and Page
Manager ownership separate.

- [ ] **Step 2: Run architecture tests**

Run:

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite architecture
```

Expected: `failures=0`.

- [ ] **Step 3: Commit only the architecture document**

Run:

```powershell
git -C C:\EEBadge-fw add -- docs/architecture/firmware-architecture.md
git -C C:\EEBadge-fw diff --cached --check
git -C C:\EEBadge-fw commit -m "docs: preserve simulator interaction parity"
```

---

### Task 6: Full verification, firmware build, and physical-device handoff

**Files:**
- Verify only: all files changed by Tasks 1 through 5.
- Build artifacts: paths emitted by `esp32/tools/build.ps1`.

**Interfaces:**
- Consumes: the final clean local commit.
- Produces: tested firmware, build identity, COM3 flash result, and physical
  acceptance checklist.

- [ ] **Step 1: Confirm the repository and branch policy**

Run:

```powershell
git -C C:\EEBadge-fw status --short --branch
git -C C:\EEBadge-fw branch --show-current
git -C C:\EEBadge-fw log --oneline origin/main..HEAD
```

Expected: clean worktree; branch is `feature/eebadge-firmware-port`; no
branch identity words; no unrelated files committed.

- [ ] **Step 2: Run the complete test suite**

Run:

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1
```

Expected: the summary line begins with `EEBADGE_TESTS_OK suite=all` and ends
with `failures=0`.

- [ ] **Step 3: Perform a clean ESP-IDF build**

Run:

```powershell
& C:\EEBadge-fw\esp32\tools\build.ps1 -Clean
```

Expected:

Expected: one `EEBADGE_BUILD_OK` line containing the absolute
`eebadge.bin` path, its decimal byte size, and its 64-character lowercase
SHA-256 value.

Record the exact path, byte size, SHA-256, Git commit, and source digest from
the validated build manifest.

- [ ] **Step 4: Re-identify and flash the physical device**

Run:

```powershell
& C:\EEBadge-fw\esp32\tools\doctor.ps1 -Port COM3
& C:\EEBadge-fw\esp32\tools\flash.ps1 -Port COM3
```

Expected: ESP32-S3 is detected on COM3 and all three flash images are written
and verified successfully.

- [ ] **Step 5: Monitor startup diagnostics**

Run:

```powershell
& C:\EEBadge-fw\esp32\tools\monitor.ps1 -Port COM3
```

Observe at least one complete boot into Launcher. Reject completion if logs
contain brownout, watchdog, Guru Meditation, stack overflow, invalid LVGL
object access, or a reset loop.

- [ ] **Step 6: Hand off physical acceptance**

Ask the user to verify:

1. Wallpaper icon is the two-tile photo stack.
2. Pomodoro icon is the tomato ring and green leaf.
3. Codex Usage icon is the blue tile and center circle.
4. Each App displays a smooth progress arc during a 2-second hold.
5. Releasing early and dragging away cancel the hold.
6. A completed hold exits only after release.
7. Exit returns directly to the same Launcher card without a slide.
8. Launcher card swipes and App opening retain their intended animation.
9. Wallpaper fullscreen hold returns to its gallery before gallery hold exits
   the App.

- [ ] **Step 7: Report local-only completion**

Report the final local commits, tests, firmware identity, COM3 flash result,
monitor conclusion, and any physical acceptance result. Explicitly state
that no remote push occurred and request separate confirmation before any
push.
