# Weather Session Random Provider Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace Weather's rotating demo with one coherent random current-weather snapshot per App-open session.

**Architecture:** A pure-C random provider consumes an injected `uint32_t` source and produces a `weather_snapshot_t`. The Weather task owns session lifetime and calls the provider exactly once on `OPEN_APP`; Controller and View only render the published condition. The eight existing large animation assets remain presentation choices, not carousel data.

**Tech Stack:** ESP-IDF 5.5.4, C11, `esp_random()`, FreeRTOS task runtime, typed `app_events`, LVGL 9, PowerShell/MinGW host tests.

## Global Constraints

- Work only in `C:/EEBadge-fw` on `feature/eebadge-firmware-port`.
- Do not modify `C:/Users/landin/Desktop/kingham/EEPaki/simulator`.
- Do not push any remote.
- One open session generates exactly one snapshot; only close followed by open generates again.
- Weather remains English-only and keeps the current large eight-condition artwork.
- Remove automatic rotation, dots, and left/right condition switching.
- Domain and Provider cannot include LVGL, BSP, controller, GPIO, or UI headers.
- Every task starts RED, becomes GREEN, receives an independent review, and commits only its scoped files.

---

### Task 1: Add the injectable random provider

**Files:**
- Create: `esp32/components/app/providers/random/weather/weather_service_random.h`
- Create: `esp32/components/app/providers/random/weather/weather_service_random.c`
- Create: `esp32/components/app/providers/random/weather/weather_random_esp32.c`
- Modify: `esp32/components/app/CMakeLists.txt`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/host/domain_models_test.c`

**Interfaces:**
- Produces:

```c
typedef uint32_t (*weather_random_u32_fn)(void *context);

typedef struct {
    weather_random_u32_fn next_u32;
    void *context;
} weather_random_source_t;

bool weather_random_provider_fetch(
    const weather_random_source_t *random,
    weather_snapshot_t *output);

uint32_t weather_random_esp32_next(void *context);
```

- Consumes: `weather_snapshot_t` and an injected random source. Its private
  rule table maps the eight conditions to weather codes; it does not consume
  View assets or the old demo-scene copy.

- [ ] **Step 1: Replace the old demo-provider assertions with failing random-provider tests**

Add a deterministic sequence source:

```c
typedef struct {
    const uint32_t *values;
    size_t count;
    size_t index;
} random_sequence_t;

static uint32_t sequence_next(void *context)
{
    random_sequence_t *sequence = context;
    assert(sequence->index < sequence->count);
    return sequence->values[sequence->index++];
}
```

For each condition index `0..7`, feed that index as the first value and assert
the provider emits the matching weather code/icon family and fields inside
these inclusive ranges:

| Condition | Temperature C | Humidity % | Wind level |
| --- | ---: | ---: | ---: |
| Sunny | 20..36 | 30..60 | 1..3 |
| Cloudy | 15..30 | 45..75 | 1..4 |
| Overcast | 10..26 | 55..85 | 1..4 |
| Rain | 8..24 | 70..98 | 2..5 |
| Thunder | 15..30 | 65..95 | 4..8 |
| Snow | -15..3 | 65..95 | 1..5 |
| Haze | 5..30 | 45..85 | 0..3 |
| Unknown | 0..35 | 30..90 | 0..5 |

Also assert `abs(feels_like - temperature) <= 3`, English non-empty copy, and
absence of `Offline Demo`, `Scene`, and the fixed `2026-07-25` date.

- [ ] **Step 2: Run the focused host test and verify RED**

Run:

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
```

Expected: compile failure because `weather_service_random.h` and
`weather_random_provider_fetch()` do not exist.

- [ ] **Step 3: Implement a table-driven coherent generator**

Use a private rule table containing condition index, English condition name,
weather code, and the exact ranges above.
Map bounded random values without signed modulo:

```c
static uint32_t bounded(weather_random_source_t random, uint32_t count)
{
    return count == 0U ? 0U : random.next_u32(random.context) % count;
}

static int16_t between_i16(weather_random_source_t random,
                           int16_t minimum, int16_t maximum)
{
    const uint32_t span =
        (uint32_t)((int32_t)maximum - (int32_t)minimum + 1);
    return (int16_t)((int32_t)minimum +
                     (int32_t)bounded(random, span));
}
```

Populate `weather`, `weather_code`, `temperature`, `feels_like`, `humidity`,
wind direction, wind level, and the three bounded forecast entries. Set
`province="Generated"`, `city="Current weather"`, and
`report_time="Updated now"`. Do not emit demo motion descriptions.

Implement `weather_random_esp32_next()` as the only file that includes the
ESP-IDF random header and returns `esp_random()`.

- [ ] **Step 4: Register production and host sources**

Add the two random-provider sources and include directory to the app component
without removing the still-consumed demo provider. Add only the pure provider
source to the host executable; host tests never compile the ESP-IDF adapter.
Task 2 performs the atomic consumer switch and old-provider deletion so this
Task 1 commit remains buildable.

- [ ] **Step 5: Run focused and full host tests**

Run:

```powershell
& C:\EEBadge-fw\esp32\tests\host\app-events-host.test.ps1
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
```

Expected: the random provider tests pass for all eight conditions.

- [ ] **Step 6: Commit**

```powershell
git add -- esp32/components/app/providers/random/weather `
  esp32/components/app/CMakeLists.txt `
  esp32/tests/host/CMakeLists.txt `
  esp32/tests/host/domain_models_test.c
git commit -m "feat: add random weather provider"
```

---

### Task 2: Make Weather state session-scoped

**Files:**
- Modify: `esp32/components/app/domain/weather/weather_state.h`
- Modify: `esp32/components/app/domain/weather/weather_state.c`
- Modify: `esp32/components/app/tasks/task_weather.h`
- Modify: `esp32/components/app/tasks/task_weather.c`
- Modify: `esp32/components/app/tasks/task_runtime.c`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_state.h`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_command.h`
- Delete: `esp32/components/app/providers/demo/weather/weather_service_fake.h`
- Delete: `esp32/components/app/providers/demo/weather/weather_service_fake.c`
- Modify: `esp32/components/app/CMakeLists.txt`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/porting/source-map.json`
- Modify: `esp32/tests/porting/source-integrity.test.ps1`
- Modify: `esp32/tests/host/domain_models_test.c`
- Modify: `esp32/tests/host/business-runtime-contract.test.ps1`

**Interfaces:**
- `task_weather_init(task_weather_t *, weather_random_source_t)`
- `weather_state_open(weather_state_t *, const weather_snapshot_t *)`
- `weather_state_close(weather_state_t *)`
- `weather_state_snapshot(const weather_state_t *)`
- `weather_state_is_open(const weather_state_t *)`

- [ ] **Step 1: Write the session lifecycle tests**

Use a counting fake source and assert:

```c
OPEN_APP        -> provider_calls == 1, snapshot A published
REQUEST_STATE   -> provider_calls == 1, snapshot A republished
10,000 ticks    -> provider_calls == 1, no new state
WEATHER_NEXT    -> provider_calls == 1, no state change
CLOSE_APP       -> snapshot invalidated
OPEN_APP        -> provider_calls == 2, snapshot B published
```

Assert initialization before the first open does not generate or publish a
weather snapshot.

- [ ] **Step 2: Run the host test and verify RED**

Expected: current task generates at init, rotates on tick, and handles
next/previous.

- [ ] **Step 3: Replace carousel state with session state**

`weather_state_t` stores:

```c
typedef struct {
    weather_snapshot_t snapshot;
    bool open;
    bool has_snapshot;
    bool error;
} weather_state_t;
```

Delete `WEATHER_ROTATE_INTERVAL_MS`, deadlines, next, previous, tick rotation,
and scene-index ownership.

`task_weather_t` stores the injected `weather_random_source_t`. `OPEN_APP`
fetches exactly once when transitioning closed to open. `REQUEST_STATE` marks
the existing open snapshot dirty. `CLOSE_APP` clears session validity.
`task_weather_tick()` always returns false.

Increment `APP_UI_MSG_VERSION` and add one `condition` byte whose numeric
values are the eight
`weather_icon_t` values (`UNKNOWN`, `SUN`, `CLOUD`, `OVERCAST`, `RAIN`,
`THUNDER`, `SNOW`, `FOG_HAZE_SAND`). Keep `theme`, temperature, humidity, and
bounded English strings. Add `status` with `READY` and `ERROR` values. Derive
condition from `weather_icon_from_snapshot()` and theme from a pure
icon-to-theme helper.

For source-compatible intermediate firmware, retain `scene_index`,
`scene_count`, `icon`, `APP_UI_CMD_WEATHER_NEXT`, and
`APP_UI_CMD_WEATHER_PREVIOUS` until Task 3 changes the compiled View and
Controller atomically. Publish `scene_count=8` and `icon=condition`; keep both
old command numbers as ignored no-ops in the business task. Because the
legacy scene order differs from `weather_icon_t`,
publish `scene_index` through this explicit temporary mapping:

```text
SUN->0, CLOUD->1, OVERCAST->2, RAIN->3,
THUNDER->4, SNOW->5, FOG_HAZE_SAND->6, UNKNOWN->7
```

Keep `icon=condition` because that field uses the icon enum itself. Task 3
removes these compatibility members and increments `APP_UI_COMMAND_VERSION`.
This intermediate compatibility is not permission to retain carousel
behavior. Host tests must cover all eight compatibility mappings.

- [ ] **Step 4: Bind production randomness in the runtime**

Initialize:

```c
const weather_random_source_t random = {
    .next_u32 = weather_random_esp32_next,
    .context = NULL,
};
task_weather_init(&s_weather, random);
```

Keep all provider calls inside the business runtime task.

Delete the old demo-provider header and implementation in the same change that
switches `task_weather.c` to the random provider. Remove the old source and
include directory from production and host CMake files. Remove the two deleted
demo-provider destinations from `source-map.json`, recalculate its complete
source-set SHA-256 using the existing import tool, and update the integrity
test to reject those obsolete destinations.

- [ ] **Step 5: Update architecture contract tests**

Change the static runtime test to require one open-session fetch and reject
these tokens specifically from `task_weather.c`, `weather_state.c`, and
`task_runtime.c`:

```text
WEATHER_ROTATE_INTERVAL_MS
APP_UI_CMD_WEATHER_NEXT
APP_UI_CMD_WEATHER_PREVIOUS
weather_state_next
weather_state_previous
```

The compatibility enum declarations and the Task-3-owned UI references remain
allowed in this Task 2 commit. Add a compile/build contract that rejects
removing those declarations or payload members while the current View and
Controller still consume them.

- [ ] **Step 6: Run host and architecture suites**

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite host
& C:\EEBadge-fw\esp32\tests\run-tests.ps1 -Suite architecture
& C:\EEBadge-fw\esp32\tests\porting\source-integrity.test.ps1
```

Expected: session tests pass and no carousel token remains.

- [ ] **Step 7: Commit**

```powershell
git add -- esp32/components/app/domain/weather `
  esp32/components/app/tasks/task_weather.c `
  esp32/components/app/tasks/task_weather.h `
  esp32/components/app/tasks/task_runtime.c `
  esp32/components/app/providers/demo/weather `
  esp32/components/app/CMakeLists.txt `
  esp32/components/app_events/include/eebadge/events/ui_state.h `
  esp32/components/app_events/include/eebadge/events/ui_command.h `
  esp32/tests/host/CMakeLists.txt `
  esp32/tests/host/domain_models_test.c `
  esp32/tests/host/business-runtime-contract.test.ps1 `
  esp32/porting/source-map.json `
  esp32/tests/porting/source-integrity.test.ps1
git commit -m "feat: reset weather on app open"
```

---

### Task 3: Remove Weather carousel UI and update the permanent contract

**Files:**
- Modify: `esp32/components/ui/apps/weather/weather_view.h`
- Modify: `esp32/components/ui/apps/weather/weather_view.c`
- Modify: `esp32/components/ui/apps/weather/weather_controller.c`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_state.h`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_command.h`
- Modify: `esp32/tests/host/app_events_test.c`
- Modify: `esp32/tests/architecture/weather-ui-contract.test.ps1`
- Modify: `docs/architecture/firmware-architecture.md`

**Interfaces:**
- `weather_view_callbacks_t` exposes only `close`.
- `weather_view_render()` consumes the session Weather payload and selected
  `condition`.

- [ ] **Step 1: Make the architecture test fail on carousel behavior**

Require:

```text
no gesture_router_attach
no APP_UI_CMD_WEATHER_NEXT/PREVIOUS
no loop that creates scene_count dots
no "Offline Demo" or "Scene"
OPEN_APP on enter and CLOSE_APP on leave
large artwork scales 448/416/400/288 retained
```

- [ ] **Step 2: Run the architecture test and verify RED**

```powershell
& C:\EEBadge-fw\esp32\tests\architecture\weather-ui-contract.test.ps1
```

Expected: current View still attaches gestures and renders dots.

- [ ] **Step 3: Remove gesture and dot rendering**

Delete the gesture callback and router binding. Keep `build_scene()` and
`weather_animation_start()` unchanged except for reading `state->condition`.
Render the generated name, temperature, description, and metric. On error,
render `Weather unavailable` without falling back to a demo.

The controller continues to send `OPEN_APP`, `REQUEST_STATE`, and `CLOSE_APP`;
it no longer publishes next/previous commands.

In the same change, delete the temporary `scene_index`, `scene_count`, and
`icon` payload members plus `APP_UI_CMD_WEATHER_NEXT/PREVIOUS`. Increment both
message and command versions for the final ABI and update the host ABI test.
The compiled UI and shared event headers must change atomically.

- [ ] **Step 4: Update architecture text**

Replace the old eight-scene rotation rules in sections 5, 10, 13, and 14 with:

```text
Weather opens one generated snapshot per App session. The eight visual
conditions remain presentation assets. Tick, swipe, and REQUEST_STATE do not
regenerate data; close followed by open does.
```

- [ ] **Step 5: Run all tests**

```powershell
& C:\EEBadge-fw\esp32\tests\run-tests.ps1
git diff --check
```

Expected: `EEBADGE_TESTS_OK suite=all ... failures=0`.

- [ ] **Step 6: Commit**

```powershell
git add -- esp32/components/ui/apps/weather `
  esp32/components/app_events/include/eebadge/events/ui_state.h `
  esp32/components/app_events/include/eebadge/events/ui_command.h `
  esp32/tests/host/app_events_test.c `
  esp32/tests/architecture/weather-ui-contract.test.ps1 `
  docs/architecture/firmware-architecture.md
git commit -m "feat: show one weather snapshot per session"
```

---

### Task 4: Build, flash, and physically accept Weather

**Files:**
- Verify only.
- Build artifacts under `esp32/build` and `esp32/artifacts`.

- [ ] **Step 1: Run a clean build**

```powershell
Set-Location C:\EEBadge-fw\esp32
& C:\EEBadge-fw\esp32\tools\build.ps1 -Clean
```

Record the `EEBADGE_BUILD_OK` path, size, SHA-256, commit, and source digest.

- [ ] **Step 2: Flash COM3**

```powershell
& C:\EEBadge-fw\esp32\tools\doctor.ps1 -Port COM3
& C:\EEBadge-fw\esp32\tools\flash.ps1 -Port COM3
```

- [ ] **Step 3: Capture bounded boot diagnostics**

Verify one clean boot with no brownout, watchdog, Guru Meditation, LVGL object
error, stack overflow, or reset loop.

- [ ] **Step 4: Physical acceptance**

Open Weather, record all values, remain for at least 15 seconds, and verify they
do not change. Exit and reopen; verify a new snapshot is generated. Repeat
until all eight large visual conditions have been observed or use a
deterministic device-test seed build. Confirm there are no dots, auto rotation,
or swipe switching.

- [ ] **Step 5: Report without pushing**

Report commits, tests, build identity, COM3 result, and physical observations.
Explicitly state that no remote push occurred.
