# Weather Hold-to-Exit Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace Weather's immediate animated long-press return with the accepted 2,000 ms release-confirmed hold and direct Launcher exit.

**Architecture:** Weather Domain/task owns hold timing and exit decisions; the typed state payload carries hold progress and exit requests. The View owns only stable input bindings and a `420 x 420` progress overlay, while the Controller publishes typed hold commands, updates progress in place, and performs `pm_goto_direct()` only after business confirmation.

**Tech Stack:** ESP-IDF 5.5.4, C11, FreeRTOS business runtime, typed `app_events`, LVGL 9, PowerShell/MinGW host tests.

## Global Constraints

- Work only in `C:/EEBadge-fw` on `feature/eebadge-firmware-port`.
- Do not modify `C:/Users/landin/Desktop/kingham/EEPaki/simulator`.
- Do not push any remote.
- Preserve one generated Weather snapshot per closed-to-open session.
- Hold duration is exactly 2,000 ms; reaching 100% does not exit until release.
- Early release and every cancellation/lifecycle event leave Weather open.
- Confirmed exit uses `pm_goto_direct("launcher")` with no right-slide transition.
- Hold-only updates cannot rebuild Weather content or restart its animations.
- Preserve the eight large Weather assets, scales `448U/416U/400U/288U`, English copy, and error behavior.
- Every production change starts with a failing test and every task receives an independent review.

---

### Task 1: Add Weather hold timing to Domain and task state

**Files:**
- Modify: `esp32/components/app/domain/weather/weather_state.h`
- Modify: `esp32/components/app/domain/weather/weather_state.c`
- Modify: `esp32/components/app/tasks/task_weather.h`
- Modify: `esp32/components/app/tasks/task_weather.c`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_state.h`
- Modify: `esp32/tests/host/domain_models_test.c`
- Modify: `esp32/tests/host/app_events_test.c`

**Interfaces:**

```c
#define WEATHER_HOLD_DURATION_MS UINT64_C(2000)

bool weather_state_begin_hold(weather_state_t *state, uint64_t now_ms);
bool weather_state_update_hold(weather_state_t *state, uint64_t now_ms);
bool weather_state_release_hold(weather_state_t *state);
void weather_state_cancel_hold(weather_state_t *state);
uint8_t weather_state_hold_percent(const weather_state_t *state);
```

`task_weather_t` gains `bool exit_requested`. `app_ui_weather_state_t` gains:

```c
uint8_t hold_active;
uint8_t hold_percent;
uint8_t exit_requested;
```

`APP_UI_MSG_VERSION` increments from `4U` to `5U`. The command ABI stays at
`3U` because `APP_UI_CMD_HOLD_BEGIN`, `APP_UI_CMD_HOLD_RELEASE`, and
`APP_UI_CMD_HOLD_CANCEL` already exist.

- [ ] **Step 1: Add failing Domain and task lifecycle tests**

Extend the Weather section in `domain_models_test.c` with:

```c
assert(task_weather_handle_command(&task, &open, 100U));
assert(provider.calls == 1U);

assert(task_weather_handle_command(&task, &hold_begin, 1000U));
assert(task_weather_tick(&task, 2999U));
assert(weather_state_hold_percent(&task.state) == 99U);
assert(task_weather_handle_command(&task, &hold_release, 2999U));
assert(!task.exit_requested);
assert(provider.calls == 1U);

assert(task_weather_handle_command(&task, &hold_begin, 4000U));
assert(task_weather_tick(&task, 6000U));
assert(weather_state_hold_percent(&task.state) == 100U);
assert(!task.exit_requested);
assert(task_weather_handle_command(&task, &hold_release, 6000U));
assert(task.exit_requested);
assert(provider.calls == 1U);
```

Add separate cases for:

```text
release at 2000 ms without an intermediate tick -> exit
PRESS_LOST/View cancellation expressed as HOLD_CANCEL -> no exit
REQUEST_STATE after stale exit -> exit cleared
CLOSE -> hold and exit cleared, snapshot invalidated
next OPEN -> exactly one new provider fetch
hold ticks -> snapshot bytes remain identical
```

In `app_events_test.c`, assert `APP_UI_MSG_VERSION == 5U` and construct all
three Weather hold fields.

- [ ] **Step 2: Run focused host tests and verify RED**

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
```

Expected: compile failures for the missing Weather hold functions/fields and
the message-version assertion.

- [ ] **Step 3: Implement the minimal Domain hold state**

Add to `weather_state_t`:

```c
uint64_t hold_started_ms;
uint64_t hold_elapsed_ms;
bool hold_active;
bool hold_complete;
```

`weather_state_begin_hold()` succeeds only while Weather is open and no hold
is active. `weather_state_update_hold()` uses monotonic-safe subtraction:

```c
const uint64_t elapsed =
    now_ms >= state->hold_started_ms
        ? now_ms - state->hold_started_ms
        : 0U;
state->hold_elapsed_ms =
    elapsed < WEATHER_HOLD_DURATION_MS
        ? elapsed
        : WEATHER_HOLD_DURATION_MS;
state->hold_complete = elapsed >= WEATHER_HOLD_DURATION_MS;
```

`weather_state_release_hold()` returns the completion flag, then always
cancels. Open and close both reset hold state.

- [ ] **Step 4: Bind typed hold commands in `task_weather`**

Implement:

```c
APP_UI_CMD_HOLD_BEGIN
    -> clear stale exit, begin hold
APP_UI_CMD_HOLD_RELEASE
    -> update at release timestamp, release, set exit_requested
APP_UI_CMD_HOLD_CANCEL
    -> cancel hold and clear exit_requested
```

`OPEN_APP`, `REQUEST_STATE`, and `CLOSE_APP` clear stale exit requests.
`task_weather_tick()` updates only an active hold and marks state dirty only
when the visible percentage changes. It never calls the provider.

Publish the three new hold fields in both ready and error states. Preserve
the same Weather snapshot bytes throughout the hold.

- [ ] **Step 5: Run focused, host, and full tests**

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
& C:\EEBadge-fw\esp32\tests\run-tests.ps1
git diff --check
```

Expected: all lifecycle edges pass and the complete repository suite reports
zero failures.

- [ ] **Step 6: Commit**

```powershell
git add -- esp32/components/app/domain/weather/weather_state.c `
  esp32/components/app/domain/weather/weather_state.h `
  esp32/components/app/tasks/task_weather.c `
  esp32/components/app/tasks/task_weather.h `
  esp32/components/app_events/include/eebadge/events/ui_state.h `
  esp32/tests/host/domain_models_test.c `
  esp32/tests/host/app_events_test.c
git commit -m "feat: add weather hold exit state"
```

---

### Task 2: Add stable Weather progress UI and direct exit

**Files:**
- Modify: `esp32/components/ui/apps/weather/weather_view.h`
- Modify: `esp32/components/ui/apps/weather/weather_view.c`
- Modify: `esp32/components/ui/apps/weather/weather_controller.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/architecture/weather-ui-contract.test.ps1`
- Modify: `docs/architecture/firmware-architecture.md`

**Interfaces:**

```c
typedef struct {
    void (*hold_begin)(void *context);
    void (*hold_release)(void *context);
    void (*hold_cancel)(void *context);
    void *context;
} weather_view_callbacks_t;

void weather_view_set_hold_progress(bool active, uint8_t percent);
```

- [ ] **Step 1: Add failing architecture assertions**

Update `weather-ui-contract.test.ps1` to require:

```text
LV_EVENT_PRESSED
LV_EVENT_RELEASED
LV_EVENT_PRESS_LOST
LV_EVENT_INDEV_RESET
LV_EVENT_CANCEL
APP_UI_CMD_HOLD_BEGIN
APP_UI_CMD_HOLD_RELEASE
APP_UI_CMD_HOLD_CANCEL
pm_goto_direct("launcher")
420 x 420 progress arc
Hold to exit
Release to exit
```

Reject:

```text
LV_EVENT_LONG_PRESSED
pm_goto("launcher")
View-side timers or elapsed-time arithmetic
```

Require Controller leave/destroy hold cancellation and require hold-only state
updates to call `weather_view_set_hold_progress()` without `render()`.

- [ ] **Step 2: Add a failing host interaction test**

Compile Weather View/Controller into `app_interaction_bindings_test`. Add fake
definitions for all symbols in `weather_paper_assets.h`, plus counting stubs:

```c
static uint32_t s_weather_animation_start_count;
static uint32_t s_direct_exit_count;

void weather_animation_start(
    const weather_animation_targets_t *targets, uint8_t condition)
{
    (void)targets;
    (void)condition;
    ++s_weather_animation_start_count;
}

void weather_animation_stop(
    const weather_animation_targets_t *targets)
{
    (void)targets;
}
```

Extend fake LVGL only with `LV_OBJ_FLAG_OVERFLOW_VISIBLE` and
`lv_image_set_scale()` required to compile the real Weather View.

Build Weather once, publish one content state, then publish six hold-only
states. Assert:

```c
s_weather_animation_start_count == 1U;
fake_lvgl_event_count(face, LV_EVENT_PRESSED) == 1U;
fake_lvgl_event_count(face, LV_EVENT_RELEASED) == 1U;
fake_lvgl_event_count(face, LV_EVENT_PRESS_LOST) == 1U;
fake_lvgl_event_count(face, LV_EVENT_INDEV_RESET) == 1U;
fake_lvgl_event_count(face, LV_EVENT_CANCEL) == 1U;
```

Send each event and assert exactly one matching typed hold command. Publish
`exit_requested=1` and assert one direct Launcher navigation.

- [ ] **Step 3: Run focused tests and verify RED**

```powershell
& C:\EEBadge-fw\esp32\tests\architecture\weather-ui-contract.test.ps1
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
```

Expected: the old long-pressed close shortcut, missing progress API, and
missing Weather host target coverage fail.

- [ ] **Step 4: Implement stable View input and overlay**

Remove `close_cb` and the `LV_EVENT_LONG_PRESSED` registration. Add one stable
input callback matching the accepted cancellation matrix:

```c
PRESSED     -> hold_begin
RELEASED    -> hold_release when pressed
PRESS_LOST
INDEV_RESET
CANCEL      -> hold_cancel when pressed
```

Before adding descriptors, remove the same callback/user-data pair. Store the
target and callback pointer and unregister them in `weather_view_stop()`.

Create after Weather content:

```text
420 x 420 arc, centered
range 0..100, rotation 270
10 px rounded white indicator
transparent main arc
initially hidden
260 px single-line centered label
```

`weather_view_set_hold_progress()` clamps to 100, updates the arc and bounded
English label, shows/moves both objects to foreground while active, and hides
them while inactive.

- [ ] **Step 5: Make Controller updates content-aware**

Add typed callbacks that post the existing hold commands. Remove the old
`close()` callback and every `pm_goto()` call.

Track `s_rendered`. Compare these content fields only:

```text
condition, theme, status, temperature_c, humidity_percent,
name, description, metric
```

If content changed, stop/clean/render once and then apply hold progress. If
only hold fields changed, call `weather_view_set_hold_progress()` directly.
If `exit_requested != 0`, call `pm_goto_direct("launcher")`.

On leave and destroy, post `APP_UI_CMD_HOLD_CANCEL` and stop the View.

- [ ] **Step 6: Update architecture documentation**

Record Weather alongside Wallpaper, Pomodoro, and Codex Usage in the permanent
2,000 ms release-confirmed hold contract. Explicitly record that Weather
hold-only ticks do not rebuild content or restart its animation.

- [ ] **Step 7: Run all tests and a clean firmware build**

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1
Set-Location C:\EEBadge-fw\esp32
& C:\EEBadge-fw\esp32\tools\build.ps1 -Clean
git diff --check
```

Expected: all repository tests pass and `EEBADGE_BUILD_OK` is emitted for the
complete ESP32-S3 firmware.

- [ ] **Step 8: Commit**

```powershell
git add -- esp32/components/ui/apps/weather `
  esp32/tests/host/CMakeLists.txt `
  esp32/tests/host/fakes/include/lvgl.h `
  esp32/tests/host/fakes/fake_lvgl.c `
  esp32/tests/host/app_interaction_bindings_test.c `
  esp32/tests/architecture/weather-ui-contract.test.ps1 `
  docs/architecture/firmware-architecture.md
git commit -m "fix: require hold release to exit weather"
```

---

### Task 3: Flash and physically accept Weather direct exit

**Files:**
- Verify only.
- Evidence under `C:/EEBadge-fw/.superpowers/sdd/`.

- [ ] **Step 1: Build and validate the exact artifact**

```powershell
Set-Location C:\EEBadge-fw\esp32
& .\tools\build.ps1 -Clean
& .\tools\doctor.ps1 -Port COM3
```

Persist the raw build output and manifest. Verify commit, source digest, app
size/hash, and COM3 ESP32-S3 identity before writing.

- [ ] **Step 2: Flash without erasing persistent partitions**

```powershell
& .\tools\flash.ps1 -Port COM3
```

Persist raw output showing only bootloader `0x0`, partition table `0x8000`,
and app `0x10000`, with three successful hash verifications. NVS and storage
must remain untouched.

- [ ] **Step 3: Capture bounded artifact-identical boot diagnostics**

Use the repository monitor for a bounded capture. Verify runtime commit and
ELF SHA prefix match the flashed manifest. Scan for brownout, watchdog, Guru
Meditation, stack overflow, panic, assertion, LVGL object/error, and reset
loop. Stop every monitor/helper process.

- [ ] **Step 4: User physical acceptance**

On the real device:

```text
press -> progress starts
release at 1999 ms -> Weather stays open
hold through 2000 ms -> 100%, still open
release after 2000 ms -> direct Launcher return, no right slide
cancel/press lost -> progress disappears, Weather stays open
hold progress -> Weather artwork animation continues without restart
reopen Weather -> one new snapshot
```

- [ ] **Step 5: Report without pushing**

Report commits, tests, artifact identity, flash/boot evidence, and physical
observations. Explicitly state no push was performed.
