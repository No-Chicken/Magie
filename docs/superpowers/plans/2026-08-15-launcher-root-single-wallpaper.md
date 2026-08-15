# Launcher Root and Single Wallpaper Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make Launcher the only startup/resident root, expose exactly one visit-scoped Wallpaper page from Launcher, preserve native LVGL image refresh and frame safety, and arbitrate top-edge Settings versus non-top Wallpaper delete gestures globally.

**Architecture:** Keep the existing page manager, app registry, `ui_global_settings_sheet`, settings panel, rebind modal, typed Wallpaper business task, three-slot cache, and native `wallpaper_surface`. First move residency and fallback ownership to Launcher; then make the ordinary Wallpaper app the only registered `wallpaper` page and give each entry a fresh controller/runtime visit. Finally remove the browse/root and presentation-mode compatibility layer, retain one native `lv_image` view, and reverse all active architecture and handoff contracts.

**Tech Stack:** C11, LVGL, ESP-IDF 5.5.4, FreeRTOS-backed typed app queues, CMake/MinGW host tests, PowerShell architecture/workflow gates, ESP32-S3 V1 and S3 board profiles.

## Global Constraints

- Work only in `C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev`; Task 1 starts from fixed HEAD `56145c9` and every later task starts from the reviewed commit produced by the preceding task.
- Do not edit, stage, restore, or commit `.superpowers/sdd/progress.md`; its pre-existing modification belongs to the parent workflow.
- Launcher is the only default and resident root. Startup and every `ESP_ERR_NOT_FOUND` app fallback target the exact page name `launcher`.
- The Launcher descriptor `Wallpaper` opens exactly one ordinary page named `wallpaper`; no registered or navigable `wallpaper_manage` page may remain after Task 2.
- Wallpaper UI catalog requests, three-slot cache materialization, animation player/timers, borrowed frames, and `lv_image_set_src()` refreshes are absent outside an active Wallpaper visit.
- Preserve exactly `WALLPAPER_RUNTIME_CACHE_SLOTS == 3U`, the existing typed command/state ABI, the three-entry paced materialization policy, and the 500 ms move/selection acknowledgement fence.
- Catalog posting is visit-scoped: attempt 1 is immediate after a successful page/view build and activation, retry delay is exactly 20 ms, and the maximum is exactly three total attempts. First success forbids another catalog post in that visit.
- The sole Wallpaper renderer uses real `lv_image_create()`, `lv_image_set_src()`, normal LVGL invalidation/rendering, and owner `LV_EVENT_DRAW_POST`/delete/20 ms timeout retirement. Clear an image source before releasing its descriptor storage.
- Production must contain no `bsp_display_set_rgb565_pre_submit_callback`, `copy_rect_under_nonzero`, Wallpaper RGB565 pre-submit compositor, full-frame flush byte swap, or restored `ui_page_home*` page.
- One `ui_global_settings_sheet`/`ui_settings_panel` instance lives on `lv_layer_top()`. Top-edge origin is global Settings on every page; non-top downward origin is delete only on Wallpaper.
- All eligible drags share `GESTURE_ROUTER_DIRECTION_LOCK_PX == 12`; exact diagonal equality is horizontal-first. Wallpaper delete reveal remains exactly 72 pixels and is not the ownership threshold.
- Modal/current Settings capture outranks the top-edge sensor; origin ownership is immutable through release, loss, reset, cancel, transition start, or modal preemption.
- No BLE wire format, storage/repository policy, journal, dynamic capacity, partition layout, NVS ownership, board profile, Launcher visual, unrelated app behavior, or hardware power-off change is in scope.
- Preserve the four-field `lv_lib_pm_page_t`, typed page lifecycle observer, app-registry ownership, V1 16 MB/CST820/LCD QSPI 80 MHz profile, S3 32 MB/CST9217/LCD QSPI 40 MHz profile, and 8 MiB application slot.
- Frozen historical specs, plans, evidence, and BLE/repository documents remain unchanged. Active architecture, README, and handoff documents must identify this corrective design as current.
- Each task stages only its listed production/test/document files, runs `git diff --cached --check`, commits once, and receives an independent specification review followed by a code-quality review before the next fresh worker starts.

## Task Base and Review Protocol

| Task | Required base | Reviewable boundary | Next-task handoff |
| --- | --- | --- | --- |
| 1 | `56145c9` | Launcher root/startup/fallback and selection persistence only | A resident `launcher`; Wallpaper is still temporarily named `wallpaper_manage` and dead `wallpaper_root.*` remains compiled but unregistered. |
| 2 | reviewed Task 1 commit | One registered `wallpaper`, active-only state ingress, fresh visit lifecycle, bounded catalog retry | `wallpaper_controller` owns one visit; obsolete root/presentation types still exist only as compatibility debt. |
| 3 | reviewed Task 2 commit | One native runtime/view/surface path, no compiled root or dual presentation | Exact single-page runtime/surface interfaces consumed by gesture work. |
| 4 | reviewed Task 3 commit | Global top origin versus Wallpaper non-top delete, modal/transition cancellation | Final input ownership and active-controller Settings bridge. |
| 5 | reviewed Task 4 commit | Physical deletion and contract/document cleanup | Repository-wide final topology with all focused and architecture gates green. |
| 6 | reviewed Task 5 commit | Fresh suites, serial board builds, manifest/device/physical evidence | Verification report; no source commit unless a focused defect fix is required. |

Task 1 intentionally leaves two named cleanup debts: the app page remains `wallpaper_manage`, and `wallpaper_root.*` remains in the UI component although it is not registered or navigable. Task 2 closes the page-name and inactive-runtime debt. Task 3 closes the compiled root and presentation-mode debt. Task 5 deletes the now-unreferenced files and rewrites active documentation. No other intermediate gate debt is permitted.

---

### Task 1: Make Launcher the resident root and preserve its selection

**Files:**
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/components/ui/pages/ui_page_startup.c`
- Modify: `esp32/components/ui/pages/ui_page_launcher.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/weather/weather_controller.c`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_controller.c`
- Modify: `esp32/components/ui/apps/codex_usage/codex_usage_controller.c`
- Modify: `esp32/tests/host/page_manager_test.c`
- Modify: `esp32/tests/host/home_navigation_test.c`
- Modify: `esp32/tests/architecture/home-navigation-contract.test.ps1`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/weather-ui-contract.test.ps1`

**Interfaces:**
- Consumes: `lv_lib_pm_register(const lv_lib_pm_page_t *)`, `lv_lib_pm_set_resident_root(const char *, void (*)(void))`, `lv_lib_pm_goto_root_ex(const char *, lv_lib_pm_transition_t)`, ordinary `lv_lib_pm_push_ex`/`lv_lib_pm_pop_ex`, and the stable app-registry order.
- Produces: resident/default page `launcher`; app exit fallback `launcher`; Launcher `s_selected` retained across app push/pop and clamped only when `s_selected >= app_registry_count()`.
- Known handoff debt: `wallpaper_app.page->name` is still `wallpaper_manage`, and unregistered `wallpaper_root.*` remains compiled. Task 2 renames the app; Task 3 removes the compiled compatibility source.

- [ ] **Step 1: Write the Launcher-root RED assertions**

Replace `test_launcher_returns_to_wallpaper_root` in `esp32/tests/host/home_navigation_test.c` with an executable root-stability case and add startup/page-manager assertions:

```c
static void test_launcher_is_terminal_root_and_selection_survives_app(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_fakes();
    lv_obj_t *first_screen = lv_obj_create(NULL);
    ui_page_launcher.build(first_screen);
    lv_obj_t *first_surface = fake_lvgl_child_at(first_screen, 0U);
    lv_obj_t *button = launcher_button(first_surface);
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 168, 200);
    send_pointer(button, LV_EVENT_RELEASED, 168, 200);
    assert(fake_lvgl_find_descendant_by_text(first_surface, "Two") != NULL);
    button = launcher_button(first_surface);
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_RELEASED, 180, 200);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 1U);
    assert(strcmp(s_last_page, "app-two") == 0);
    ui_page_launcher.destroy();

    lv_obj_t *second_screen = lv_obj_create(NULL);
    ui_page_launcher.build(second_screen);
    lv_obj_t *second_surface = fake_lvgl_child_at(second_screen, 0U);
    assert(fake_lvgl_find_descendant_by_text(second_surface, "Two") != NULL);
    button = launcher_button(second_surface);
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 180, 212);
    send_pointer(button, LV_EVENT_RELEASED, 180, 212);
    assert(s_pop_count == 0U);
    assert(s_root_count == 0U);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 1U);

    ui_page_launcher.destroy();
    lv_obj_delete(second_screen);
    lv_obj_delete(first_screen);
}
```

In `page_manager_test.c`, rename the existing `s_page_home` fixture page name and lifecycle page name to `launcher`, then assert one resident build across an app round trip using its existing `s_home_*` counters:

```c
static const lv_lib_pm_page_t s_page_home = {
    .name = "launcher",
    .build = build_home,
    .destroy = destroy_home,
};
static const ui_page_lifecycle_resident_t s_home_lifecycle = {
    .page_name = "launcher",
    .will_leave = leave_home,
    .did_enter = enter_home,
};

assert(lv_lib_pm_register(&s_page_home) == ESP_OK);
assert(lv_lib_pm_register(&s_page_a) == ESP_OK);
assert(lv_lib_pm_set_resident_root("launcher", NULL) == ESP_OK);
assert(lv_lib_pm_goto_root_ex(
           "launcher", LV_LIB_PM_TRANSITION_NONE) == ESP_OK);
lv_obj_t *const launcher_screen = s_home_screen;
assert(lv_lib_pm_push_ex("a", LV_LIB_PM_TRANSITION_LEFT) == ESP_OK);
fake_lvgl_fire_timers();
assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK);
fake_lvgl_fire_timers();
assert(s_home_builds == 1U);
assert(s_home_destroys == 0U);
assert(s_home_screen == launcher_screen);
```

- [ ] **Step 2: Run the focused RED gate**

Run:

```powershell
cmake -S esp32/tests/host -B esp32/.cache/host-tests/app-events -G 'MinGW Makefiles' '-DEEBADGE_PROJECT_ROOT=C:/Users/landin/Desktop/kingham/EEBadge-fw-integration-main-dev/esp32'
cmake --build esp32/.cache/host-tests/app-events --target page_manager_test_run home_navigation_test_run
```

Expected: `home_navigation_test_run` fails because a downward Launcher owner still calls `lv_lib_pm_pop_ex(...DOWN)`/fallback `wallpaper`, and the page-manager fixture still identifies Wallpaper as resident.

- [ ] **Step 3: Register Launcher and remove root-exit navigation**

Use this registration order in `ui_init()`; keep `ui_page_lifecycle_install(NULL)` so the composite observer still activates/deactivates ordinary apps:

```c
lv_lib_pm_init();
app_registry_init();
lv_lib_pm_register(&ui_page_startup);
lv_lib_pm_register(&ui_page_launcher);
ESP_ERROR_CHECK(lv_lib_pm_set_resident_root("launcher", NULL));
app_registry_register(&weather_app);
lv_lib_pm_register(weather_app.page);
app_registry_register(&wallpaper_app);
lv_lib_pm_register(wallpaper_app.page);
app_registry_register(&pomodoro_app);
lv_lib_pm_register(pomodoro_app.page);
app_registry_register(&codex_usage_app);
lv_lib_pm_register(codex_usage_app.page);
ui_page_lifecycle_install(NULL);
ui_page_lifecycle_install_global(&s_global_page_lifecycle);
```

Delete `s_wallpaper_lifecycle`, remove `lv_lib_pm_register(&wallpaper_root_page)`, and remove the Wallpaper-root include from `ui.c`. Change startup to:

```c
static void startup_done(void)
{
    (void)lv_lib_pm_goto_root_ex(
        "launcher", LV_LIB_PM_TRANSITION_NONE);
}
```

In Launcher release handling, keep consuming every locked sequence but make vertical `GESTURE_OWNER_PAGE` a no-op:

```c
if (owner == GESTURE_OWNER_WALLPAPER) {
    const size_t count = app_registry_count();
    if (count >= 2U) {
        const int32_t dx = point.x - s_press_origin.x;
        s_selected = dx < 0
            ? (s_selected + 1U) % count
            : (s_selected + count - 1U) % count;
        (void)render_selected();
    }
}
```

Do not assign `s_selected` in `build()` or `destroy()`. Retain the existing clamp only inside `render_selected()`:

```c
if (s_selected >= count) {
    s_selected = 0U;
}
```

- [ ] **Step 4: Point every empty-stack fallback to Launcher**

In Wallpaper, Weather, Pomodoro, and Codex Usage exit handlers, preserve `pop(RIGHT)` and replace only the NOT_FOUND destination:

```c
const esp_err_t pop_result =
    lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_RIGHT);
const bool navigated = pop_result == ESP_OK ||
    (pop_result == ESP_ERR_NOT_FOUND &&
     lv_lib_pm_goto_root_ex(
         "launcher", LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK);
```

Do not fall back for `ESP_ERR_INVALID_STATE`, `ESP_ERR_NO_MEM`, or a transition already in progress.

- [ ] **Step 5: Reverse the transitional architecture contracts**

Make the three listed PowerShell gates assert these exact Task 1 facts while retaining the explicitly named Task 2/3 debt:

```powershell
if ($uiSource -notmatch 'lv_lib_pm_set_resident_root\s*\(\s*"launcher"\s*,\s*NULL') {
    throw 'Launcher is not the resident root'
}
if ($startup -notmatch 'lv_lib_pm_goto_root_ex\s*\(\s*"launcher"') {
    throw 'Startup does not finish at Launcher'
}
if ($launcher -match 'lv_lib_pm_pop_ex\s*\(\s*LV_LIB_PM_TRANSITION_DOWN' -or
    $launcher -match 'goto_root_ex\s*\(\s*"wallpaper"') {
    throw 'Launcher still exits downward to a Wallpaper root'
}
foreach ($controller in $appControllers) {
    if ($controller -notmatch 'goto_root_ex\s*\(\s*"launcher"') {
        throw 'App NOT_FOUND fallback is not Launcher'
    }
}
if ($wallpaperApp -notmatch '\.name\s*=\s*"wallpaper_manage"') {
    throw 'Task 1 transitional Wallpaper page identity changed early'
}
```

- [ ] **Step 6: Run GREEN and the task review gate**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target page_manager_test_run home_navigation_test_run app_interaction_bindings_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/home-navigation-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/weather-ui-contract.test.ps1
```

Expected: all commands exit 0; output identifies `launcher` as resident/root, preserves left-push/right-pop, shows zero Launcher downward navigation, and restores the selected Wallpaper tile after return.

- [ ] **Step 7: Commit Task 1**

```powershell
git add -- esp32/components/ui/ui.c esp32/components/ui/pages/ui_page_startup.c esp32/components/ui/pages/ui_page_launcher.c esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/components/ui/apps/weather/weather_controller.c esp32/components/ui/apps/pomodoro/pomodoro_controller.c esp32/components/ui/apps/codex_usage/codex_usage_controller.c esp32/tests/host/page_manager_test.c esp32/tests/host/home_navigation_test.c esp32/tests/architecture/home-navigation-contract.test.ps1 esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/weather-ui-contract.test.ps1
git diff --cached --check
git commit -m "fix(ui): restore launcher resident root"
```

Review gate: independent spec reviewer verifies Goal lines 19, 30-31, 45-51, and 133-142; independent quality reviewer checks resident-screen reuse, no stack clearing, selection clamp, and NOT_FOUND-only fallback.

---

### Task 2: Create one active Wallpaper visit with bounded catalog retry

**Files:**
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_app.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_app.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.h`
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/architecture/home-navigation-contract.test.ps1`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`

**Interfaces:**
- Consumes: Task 1 resident Launcher; `app_registry_route_state()` active-page filter; `wallpaper_runtime_init/deinit`; existing `wallpaper_view_render_carousel`, `wallpaper_view_surface`, typed command posting, and one-shot LVGL timers.
- Produces: sole registered descriptor `.name = "wallpaper"`; `bool wallpaper_controller_visit_active(void)`; visit generation; immediate catalog attempt plus 20 ms attempts 2/3; active-only state forwarding; source-clear/view teardown before runtime deinit.
- Known handoff debt: runtime/view still carry `WALLPAPER_PRESENTATION_MANAGEMENT`, and dead `wallpaper_root.*` remains compiled but unregistered. Task 3 removes those types and build references.

- [ ] **Step 1: Add RED lifecycle and catalog-retry coverage**

Add these production-path cases to `app_interaction_bindings_test.c`. Extend the existing command-post fake with a catalog-only failure budget so unrelated commands keep their current result:

```c
static uint8_t s_catalog_post_failures_remaining;

esp_err_t app_ui_command_post(const app_ui_command_t *command)
{
    assert(command != NULL);
    ++s_command_counts[command->type];
    assert(s_command_log_count <
           sizeof(s_command_log) / sizeof(s_command_log[0]));
    s_command_log[s_command_log_count++] = *command;
    if (command->type == APP_UI_CMD_WALLPAPER_CATALOG_REQUEST &&
        s_catalog_post_failures_remaining > 0U) {
        --s_catalog_post_failures_remaining;
        return ESP_FAIL;
    }
    return s_command_post_result;
}

static void test_wallpaper_visit_is_deferred_and_retries_catalog_three_times(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_catalog_post_failures_remaining = 2U;
    assert(!wallpaper_controller_visit_active());
    app_ui_msg_t inactive = wallpaper_carousel_message(10U, 1U, 3U);
    wallpaper_controller_state(&inactive);
    assert(s_wallpaper_load_count == 0U);
    assert(s_wallpaper_animation_start_count == 0U);
    assert(wallpaper_view_surface() == NULL);

    lv_obj_t *const screen = lv_obj_create(NULL);
    wallpaper_controller_build(screen);
    wallpaper_controller_enter();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 2U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 3U);
    assert(fake_lvgl_live_timer_count() == 0U);
}
```

Reset `s_catalog_post_failures_remaining` to zero in `reset_command_counts()`. Add separate cases for first-attempt success, all-three failure, Back before retry, failed view construction, stale timer after re-entry, inactive typed state, re-entry fresh catalog, and teardown order. The fake timer's period assertion proves the 20 ms spacing; two explicit fires prove the bounded attempt count. The all-failure case must assert:

```c
assert(fake_lvgl_find_descendant_by_text(
           screen, "Catalog unavailable") != NULL);
assert(s_wallpaper_load_count == 0U);
assert(s_wallpaper_animation_start_count == 0U);
assert(s_command_counts[APP_UI_CMD_WALLPAPER_RADIO_START] == 0U);
assert(s_command_counts[APP_UI_CMD_OPEN_APP] == 0U);
```

The teardown case must assert all timers are gone, images have null sources before `release_image`, every borrowed token retires once, and a later entry obtains a new runtime/cache generation and posts a new catalog request.

- [ ] **Step 2: Run RED**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_interaction_bindings_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
```

Expected: compilation fails because `wallpaper_controller_visit_active` does not exist, then the architecture gate fails because the app is still named `wallpaper_manage` and inactive `wallpaper_app_state()` initializes the shared runtime.

- [ ] **Step 3: Make the app descriptor and state ingress singular**

Use this descriptor and remove `wallpaper_app_state()` from both app files:

```c
static const lv_lib_pm_page_t s_page = {
    .name = "wallpaper",
    .build = wallpaper_controller_build,
    .destroy = wallpaper_controller_destroy,
};

const ui_app_descriptor_t wallpaper_app = {
    .app_id = APP_ID_WALLPAPER,
    .display_name = "Wallpaper",
    .page = &s_page,
    .render_launcher_icon = wallpaper_controller_render_icon,
    .on_state = wallpaper_controller_state,
    .activate = wallpaper_controller_enter,
    .deactivate = wallpaper_controller_leave,
};
```

Change Wallpaper routing in `ui_poll_timer()` to leave authoritative inactive state in `task_wallpaper` while still feeding the independent modal:

```c
if (msg.type == APP_UI_STATE_WALLPAPER) {
    (void)app_registry_route_state(&msg);
    ui_wallpaper_rebind_modal_state(&msg);
    continue;
}
```

This block must not call `wallpaper_runtime_shared()`, `wallpaper_runtime_init()`, the controller, a loader, or an image setter when the current page is not `wallpaper`.

- [ ] **Step 4: Add visit and retry ownership to the controller**

Add exact constants/state and the public active query:

```c
#define WALLPAPER_CATALOG_RETRY_DELAY_MS 20U
#define WALLPAPER_CATALOG_MAX_ATTEMPTS 3U

static lv_timer_t *s_catalog_retry_timer;
static uint32_t s_visit_generation;
static uint8_t s_catalog_attempts;
static bool s_visit_built;
static bool s_visit_active;
static bool s_catalog_posted;
static bool s_catalog_unavailable;

bool wallpaper_controller_visit_active(void)
{
    return s_visit_active && s_visit_built && s_runtime.initialized;
}
```

Implement one-shot generation-bound retry. A successful catalog post starts the existing app/radio session once; a failed third post renders unavailable chrome and stops:

```c
static void cancel_catalog_retry(void)
{
    if (s_catalog_retry_timer != NULL) {
        lv_timer_del(s_catalog_retry_timer);
        s_catalog_retry_timer = NULL;
    }
}

static bool post_catalog_for_visit(void)
{
    if (!wallpaper_controller_visit_active() || s_catalog_posted ||
        s_catalog_attempts >= WALLPAPER_CATALOG_MAX_ATTEMPTS) {
        return false;
    }
    ++s_catalog_attempts;
    if (post_command(APP_UI_CMD_WALLPAPER_CATALOG_REQUEST, 0U)) {
        s_catalog_posted = true;
        cancel_catalog_retry();
        post_command(APP_UI_CMD_OPEN_APP, 0U);
        if (post_command(APP_UI_CMD_WALLPAPER_RADIO_START, 0U)) {
            s_radio_requested = true;
        }
        return true;
    }
    if (s_catalog_attempts == WALLPAPER_CATALOG_MAX_ATTEMPTS) {
        s_catalog_unavailable = true;
        render();
        return false;
    }
    s_catalog_retry_timer = lv_timer_create(
        catalog_retry_timer_cb, WALLPAPER_CATALOG_RETRY_DELAY_MS,
        (void *)(uintptr_t)s_visit_generation);
    if (s_catalog_retry_timer != NULL) {
        lv_timer_set_repeat_count(s_catalog_retry_timer, 1);
    } else {
        s_catalog_unavailable = true;
        render();
    }
    return false;
}

static void catalog_retry_timer_cb(lv_timer_t *timer)
{
    const uint32_t generation =
        (uint32_t)(uintptr_t)lv_timer_get_user_data(timer);
    if (timer == s_catalog_retry_timer) {
        s_catalog_retry_timer = NULL;
    }
    if (generation == s_visit_generation &&
        wallpaper_controller_visit_active()) {
        (void)post_catalog_for_visit();
    }
}
```

If timer creation fails before attempt 3, set unavailable immediately; do not perform a synchronous extra post because that would violate the fixed 20 ms spacing.

- [ ] **Step 5: Make build/enter/leave a fresh page-scoped lifecycle**

Refactor `wallpaper_controller_build()` so it first builds the face and native view shell, then initializes/attaches the runtime. The initial render data is a real complete struct:

```c
wallpaper_view_render_data_t initial = {
    .presentation = WALLPAPER_PRESENTATION_MANAGEMENT,
    .empty = true,
    .input_enabled = false,
    .mode = WALLPAPER_VIEW_MODE_GALLERY,
};
(void)snprintf(initial.title, sizeof(initial.title), "Wallpaper");
if (!wallpaper_view_render_carousel(s_face, &initial, &s_callbacks)) {
    show_wallpaper_unavailable(s_face);
    return;
}
if (!wallpaper_runtime_init(&s_runtime, NULL) ||
    !wallpaper_runtime_attach(
        &s_runtime, WALLPAPER_PRESENTATION_MANAGEMENT,
        wallpaper_view_surface())) {
    wallpaper_view_stop();
    show_wallpaper_unavailable(s_face);
    return;
}
s_visit_generation = s_visit_generation + 1U;
if (s_visit_generation == 0U) {
    s_visit_generation = 1U;
}
s_visit_built = true;
s_catalog_attempts = 0U;
s_catalog_posted = false;
s_catalog_unavailable = false;
```

`wallpaper_controller_enter()` sets `s_visit_active = s_visit_built`, installs the cache observer, applies current modal/Settings obscuration, and calls `post_catalog_for_visit()` exactly once. It must not initialize a failed build.

`wallpaper_controller_state()` starts with:

```c
if (!wallpaper_controller_visit_active() ||
    !wallpaper_app_state_valid(message)) {
    return;
}
```

On leave, use this terminal order: block input; cancel visit retry; stop business interaction/radio/preview; detach runtime callbacks; destroy the view/surface so all image owners are deleted or source-cleared; then deinitialize the runtime/cache/player.

```c
s_visit_active = false;
cancel_catalog_retry();
wallpaper_runtime_set_cache_observer(&s_runtime, NULL, NULL);
deactivate_session();
post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
preview_stop();
wallpaper_runtime_set_obscured(&s_runtime, true);
wallpaper_runtime_detach(
    &s_runtime, WALLPAPER_PRESENTATION_MANAGEMENT);
if (s_radio_requested) {
    (void)post_radio_stop();
}
post_command(APP_UI_CMD_CLOSE_APP, 0U);
clean_view();
wallpaper_runtime_deinit(&s_runtime);
s_visit_built = false;
```

`destroy()` performs only idempotent UI cleanup for its own still-built visit. It must not stop/deinit a later visit or post business commands.

- [ ] **Step 6: Render the explicit failure states**

When native view construction fails, create the exact label `Wallpaper unavailable`. When retry exhaustion occurs, preserve the built page and override the normal empty/status chrome:

```c
if (s_catalog_unavailable) {
    data.empty = true;
    data.input_enabled = false;
    data.status_visible = true;
    (void)snprintf(
        data.status, sizeof(data.status), "Catalog unavailable");
    data.detail[0] = '\0';
}
```

Settings remains available through the top-layer sensor. Typed exit/Back still pops right to Launcher.

- [ ] **Step 7: Run focused GREEN**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_interaction_bindings_test_run wallpaper_runtime_test_run wallpaper_surface_test_run home_navigation_test_run wallpaper_catalog_task_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/home-navigation-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/simulator-interaction-parity.test.ps1
```

Expected: all exit 0; one page named `wallpaper`; zero UI-side work before entry; attempt counts/times `1@0 ms`, `2@20 ms`, `3@40 ms`; first success stops retry; failure starts no radio/cache/player; leave has zero live timers and a later visit starts fresh.

- [ ] **Step 8: Commit Task 2**

```powershell
git add -- esp32/components/ui/apps/wallpaper/wallpaper_app.c esp32/components/ui/apps/wallpaper/wallpaper_app.h esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/components/ui/apps/wallpaper/wallpaper_controller.h esp32/components/ui/ui.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/CMakeLists.txt esp32/tests/architecture/home-navigation-contract.test.ps1 esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/simulator-interaction-parity.test.ps1
git diff --cached --check
git commit -m "fix(ui): scope wallpaper to launcher visits"
```

Review gate: independent spec reviewer checks Goal lines 20-22, 53-75, 144-174, and Failure/Recovery lines 309-328. Quality reviewer checks timer generation, third-attempt exhaustion, failed-build cleanup, late callback rejection, command ordering, and destroy idempotence.

---

### Task 3: Collapse runtime/view/surface to one native LVGL presentation

**Files:**
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_surface.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_surface.c`
- Modify: `esp32/components/ui/CMakeLists.txt`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/host/wallpaper_runtime_test.c`
- Modify: `esp32/tests/host/wallpaper_surface_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/architecture/component-layering.test.ps1`
- Modify: `esp32/tests/architecture/display-performance.test.ps1`
- Modify: `esp32/tests/architecture/home-navigation-contract.test.ps1`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/project-structure.test.ps1`
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-value-contract.test.ps1`

**Interfaces:**
- Consumes: Task 2 active visit and catalog retry; existing three-slot state/transaction/player logic; native view surface.
- Produces: `wallpaper_runtime_attach(wallpaper_runtime_t *, wallpaper_surface_t *)`, `wallpaper_runtime_detach(wallpaper_runtime_t *)`, `wallpaper_runtime_move(wallpaper_runtime_t *, int8_t, wallpaper_runtime_neighbor_t *)`, `wallpaper_runtime_transition(wallpaper_runtime_t *, uint32_t, bool)`; frame-only surface callback; one current/incoming/frame image owner.
- Handoff: no production compile/reference to `wallpaper_root`, `wallpaper_manage`, or `WALLPAPER_PRESENTATION_*`; Task 5 physically deletes the unreferenced root/test files and active-document text.

- [ ] **Step 1: Replace dual-presentation tests with single-visit RED tests**

Delete runtime cases named around browse/management handoff, logical management attachment, root reuse, and root-to-management transfer. Add these tests instead:

```c
static void test_single_visit_attach_move_and_detach(void)
{
    fake_runtime_t fake = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    wallpaper_runtime_t runtime = {0};
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    app_ui_msg_t message = catalog_message();
    assert(wallpaper_runtime_init(&runtime, &ports));
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(&runtime, &surface));
    wallpaper_runtime_state(&runtime, &message);
    fake_lvgl_fire_timers();

    wallpaper_runtime_neighbor_t neighbor = {0};
    assert(wallpaper_runtime_move(&runtime, 1, &neighbor));
    assert(neighbor.item_id ==
           message.payload.wallpaper.carousel.next.item.item_id);
    assert(wallpaper_runtime_transition(
        &runtime, neighbor.item_id, true));

    wallpaper_runtime_detach(&runtime);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
    assert(fake.release_calls == 3U);
    assert(fake_lvgl_live_timer_count() == 0U);
    lv_obj_delete(screen);
}
```

Add one global invalidation observable to the existing LVGL fake, reset it in `fake_lvgl_reset()`, then strengthen `wallpaper_surface_test.c` with native and release-order assertions:

```c
/* fakes/include/lvgl.h */
uint32_t fake_lvgl_invalidate_count(void);

/* fakes/fake_lvgl.c */
static uint32_t s_invalidate_count;

void lv_obj_invalidate(lv_obj_t *object)
{
    assert(object != NULL);
    assert(!object->deleted);
    ++s_invalidate_count;
}

uint32_t fake_lvgl_invalidate_count(void)
{
    return s_invalidate_count;
}

/* wallpaper_surface_test.c */
assert(fake_lvgl_image_source(surface.current_image) == current);
const uint32_t invalidations_before = fake_lvgl_invalidate_count();
assert(wallpaper_surface_set_frame(&surface, frame, 1U, 7U));
assert(fake_lvgl_invalidate_count() == invalidations_before + 1U);
wallpaper_surface_clear_sources(&surface);
assert(fake_lvgl_image_source(surface.current_image) == NULL);
assert(fake_lvgl_image_source(surface.incoming_image) == NULL);
assert(fake_lvgl_image_source(surface.frame_image) == NULL);
```

Keep and adapt tests for paced one-per-tick materialization, stale sequences, move/select/cancel ordering, 499/500 ms fences, failed neighbors, frame draw-post/delete/timeout/detach/destroy exactly-once retirement, cover restoration, and timer failure.

- [ ] **Step 2: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_runtime_test_run wallpaper_surface_test_run app_interaction_bindings_test_run
```

Expected: compilation fails because the single-presentation attach/move/transition signatures and `wallpaper_surface_clear_sources()` do not exist; old tests still observe `WALLPAPER_PRESENTATION_BROWSE/MANAGEMENT`.

- [ ] **Step 3: Remove the presentation type and rename the sole transaction API**

Delete `wallpaper_presentation_t`, the runtime `presentation`, replaced surface callback, browse slide fields, render-data `presentation`, and every mode branch. Publish these exact signatures:

```c
bool wallpaper_runtime_attach(
    wallpaper_runtime_t *runtime, wallpaper_surface_t *surface);
void wallpaper_runtime_detach(wallpaper_runtime_t *runtime);
bool wallpaper_runtime_move(
    wallpaper_runtime_t *runtime, int8_t direction,
    wallpaper_runtime_neighbor_t *neighbor);
bool wallpaper_runtime_transition(
    wallpaper_runtime_t *runtime, uint32_t item_id, bool committed);
```

Attach requires initialized runtime, non-null built surface, no existing surface, and no pre-borrowed frame. It installs only frame retirement ownership:

```c
surface->callbacks = (wallpaper_surface_callbacks_t){
    .frame_retired = surface_frame_retired,
    .context = runtime,
};
runtime->surface = surface;
wallpaper_surface_set_obscured(surface, runtime->obscured);
refresh_surface(runtime);
return true;
```

Detach retires any borrowed frame through the surface owner, obscures it, clears callbacks, nulls `runtime->surface`, cancels visit timers owned by the runtime, and leaves descriptor release to `wallpaper_runtime_deinit()` after the view clears/deletes its images.

Convert the body of `wallpaper_runtime_management_move()` to the new `wallpaper_runtime_move()` and `wallpaper_runtime_management_transition()` to `wallpaper_runtime_transition()`. Delete the old browse `wallpaper_runtime_move(runtime, direction)` that directly called `wallpaper_surface_slide()`.

- [ ] **Step 4: Reduce the surface to native binding and frame ownership**

Remove `slide_complete` from callbacks and remove `wallpaper_surface_slide()`/`wallpaper_surface_can_slide()` plus their private slide state. Keep exactly three images. Add source clearing and explicit frame invalidation:

```c
void wallpaper_surface_clear_sources(wallpaper_surface_t *surface)
{
    if (find_state(surface) == NULL) {
        return;
    }
    lv_obj_add_flag(surface->current_image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(surface->incoming_image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(surface->frame_image, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_src(surface->current_image, NULL);
    lv_image_set_src(surface->incoming_image, NULL);
    lv_image_set_src(surface->frame_image, NULL);
}
```

In frame presentation:

```c
lv_image_set_src(surface->frame_image, frame);
lv_obj_invalidate(surface->frame_image);
lv_obj_remove_flag(surface->frame_image, LV_OBJ_FLAG_HIDDEN);
```

`wallpaper_surface_destroy()` calls `retire_frame(surface, true)`, then `wallpaper_surface_clear_sources(surface)`, then deletes the root. Draw-post, image delete, timeout, explicit stop, detach, and destroy continue to clear the visual before invoking `frame_retired` exactly once.

- [ ] **Step 5: Adapt the sole controller/view to the new interfaces**

Use the actual view surface immediately after successful shell creation:

```c
if (!wallpaper_runtime_attach(
        &s_runtime, wallpaper_view_surface())) {
    wallpaper_view_stop();
    show_wallpaper_unavailable(s_face);
    return;
}
```

The swipe callbacks become:

```c
wallpaper_runtime_neighbor_t runtime_neighbor = {0};
if (!wallpaper_runtime_move(
        &s_runtime, direction, &runtime_neighbor)) {
    return false;
}
*neighbor = (wallpaper_view_neighbor_t){
    .image = runtime_neighbor.descriptor,
    .item_id = runtime_neighbor.item_id,
    .direction = runtime_neighbor.direction,
};
return true;
```

Completion/cancel call `wallpaper_runtime_transition(&s_runtime, item_id, true/false)`. Remove `.presentation` from every view render initializer. Preserve view-owned LVGL position animations, 72-pixel delete reveal, preview/status/rebind chrome, and typed semantic acknowledgements.

- [ ] **Step 6: Remove the root from compiled topology**

Remove `apps/wallpaper/wallpaper_root.c` from `esp32/components/ui/CMakeLists.txt`, remove the `wallpaper_root_test` target and `wallpaper_root.c` link from host CMake, and remove root/fake dependencies from `app_interaction_bindings_test`. Do not physically delete the three now-unreferenced files until Task 5.

Reverse the listed architecture gates to assert one app page descriptor and no compiled/runtime presentation symbols:

```powershell
if ($wallpaperApp -notmatch '\.name\s*=\s*"wallpaper"') {
    throw 'Single Wallpaper page identity missing'
}
if ($uiSource -match 'wallpaper_root' -or
    $uiCmake -match 'wallpaper_root\.c' -or
    ($runtime + $runtimeHeader + $controller + $view) -match
        'WALLPAPER_PRESENTATION_|wallpaper_manage') {
    throw 'Compiled dual Wallpaper topology remains'
}
if ([regex]::Matches($surface, 'lv_image_create\s*\(').Count -ne 3 -or
    $surface -notmatch 'lv_image_set_src\s*\(' -or
    $surface -notmatch 'lv_obj_invalidate\s*\(') {
    throw 'Wallpaper native LVGL refresh path is incomplete'
}
```

- [ ] **Step 7: Run focused and architecture GREEN**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_runtime_test_run wallpaper_surface_test_run app_interaction_bindings_test_run wallpaper_animation_player_test_run home_navigation_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/component-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/display-performance.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/home-navigation-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/project-structure.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/simulator-interaction-parity.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-value-contract.test.ps1
```

Expected: all exit 0; one active cache/surface/player; no compiled root or dual mode; three native images; static/slide/frame refresh uses LVGL; all frame tokens retire exactly once after visual source clearing.

- [ ] **Step 8: Commit Task 3**

```powershell
git add -- esp32/components/ui/apps/wallpaper/wallpaper_runtime.h esp32/components/ui/apps/wallpaper/wallpaper_runtime.c esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/components/ui/apps/wallpaper/wallpaper_view.h esp32/components/ui/apps/wallpaper/wallpaper_view.c esp32/components/ui/apps/wallpaper/wallpaper_surface.h esp32/components/ui/apps/wallpaper/wallpaper_surface.c esp32/components/ui/CMakeLists.txt esp32/tests/host/CMakeLists.txt esp32/tests/host/wallpaper_runtime_test.c esp32/tests/host/wallpaper_surface_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/fakes/fake_lvgl.c esp32/tests/host/fakes/include/lvgl.h esp32/tests/architecture/component-layering.test.ps1 esp32/tests/architecture/display-performance.test.ps1 esp32/tests/architecture/home-navigation-contract.test.ps1 esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/project-structure.test.ps1 esp32/tests/architecture/simulator-interaction-parity.test.ps1 esp32/tests/architecture/wallpaper-value-contract.test.ps1
git diff --cached --check
git commit -m "refactor(ui): unify wallpaper native presentation"
```

Review gate: independent spec reviewer checks native refresh lines 77-102, one-controller/runtime lines 144-188, teardown lines 282-305, and failure lines 329-337. Quality reviewer audits source lifetime, callback replacement removal, one-shot token retirement, timer cancellation, and the absence of a hidden second view/cache.

---

### Task 4: Enforce global top Settings and non-top Wallpaper delete ownership

**Files:**
- Modify: `esp32/components/ui/pages/ui_global_settings_bridge.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/pages/ui_global_settings_sheet.c`
- Modify: `esp32/components/ui/pages/ui_wallpaper_rebind_modal.c`
- Modify: `esp32/tests/host/gesture_arena_test.c`
- Modify: `esp32/tests/host/global_settings_sheet_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/wallpaper_rebind_modal_test.c`
- Modify: `esp32/tests/architecture/home-navigation-contract.test.ps1`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`

**Interfaces:**
- Consumes: Task 3 `wallpaper_controller_visit_active()`, single runtime/view, global sheet callbacks, modal-block API, `ui_metrics_top_edge()`, shared 12-pixel threshold.
- Produces: Settings bridge targets only the active controller; explicit Wallpaper origin owner `{NONE, RESERVED_TOP, LOCAL}`; global restoration matrix for `launcher`, `wallpaper`, `weather`, `pomodoro`, and `codex_usage`.

- [ ] **Step 1: Add the origin-boundary RED matrix**

Add table-driven host cases for origin `top_edge - 1` and `top_edge`, 11/12 pixels, exact diagonal equality, reversal after lock, crossing the band, press lost/reset/cancel, trailing click, transition start, and modal preemption. Use the existing `send_pointer()` helper in `global_settings_sheet_test.c` for the transparent global sensor, and `wallpaper_press/move/release()` in `app_interaction_bindings_test.c` for the local surface. The decisive assertions are:

```c
send_pointer(sensor, LV_EVENT_PRESSED, 180, top_edge - 1);
send_pointer(sensor, LV_EVENT_PRESSING, 180, top_edge - 1 + 12);
assert(ui_global_settings_sheet_visible());

wallpaper_surface_t *const surface = wallpaper_view_surface();
assert(surface != NULL);
reset_command_counts();
wallpaper_press(surface->root, 180, top_edge);
wallpaper_move(surface->root, 180, top_edge + 72);
assert(!ui_global_settings_sheet_visible());
assert(s_command_counts[
           APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
```

For equality:

```c
send_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
send_pointer(sensor, LV_EVENT_PRESSING, 192, 17);
assert(!ui_global_settings_sheet_visible());

reset_command_counts();
wallpaper_press(surface->root, 180, 150);
wallpaper_move(surface->root, 192, 162);
assert(s_command_counts[APP_UI_CMD_WALLPAPER_NEXT_PAGE] +
       s_command_counts[APP_UI_CMD_WALLPAPER_PREV_PAGE] == 1U);
assert(s_command_counts[
           APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
```

- [ ] **Step 2: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target gesture_arena_test_run global_settings_sheet_test_run app_interaction_bindings_test_run wallpaper_rebind_modal_test_run
```

Expected: the updated bridge/active-controller assertion fails because the bridge still names the retired root; explicit local origin-owner observability is absent.

- [ ] **Step 3: Bind Settings only to the active Wallpaper controller**

Use this complete bridge callback and remove the root include/call:

```c
static void settings_obscured_changed(bool obscured, void *context)
{
    (void)context;
    if (wallpaper_controller_visit_active()) {
        wallpaper_controller_set_settings_obscured(obscured);
    }
}
```

`wallpaper_controller_set_settings_obscured()` must also fail closed if a late callback arrives after leave:

```c
void wallpaper_controller_set_settings_obscured(bool obscured)
{
    if (!wallpaper_controller_visit_active()) {
        return;
    }
    s_settings_obscured = obscured;
    wallpaper_runtime_set_obscured(
        &s_runtime, obscured || rebind_active_for(&s_state));
    if (!obscured) {
        render();
    }
}
```

Leave resets `s_settings_obscured` only after stopping presentation. Open/close never pushes, pops, builds, destroys, activates, or deactivates the covered page.

- [ ] **Step 4: Make Wallpaper origin ownership explicit and immutable**

Add this private state to `wallpaper_view.c`:

```c
typedef enum {
    WALLPAPER_ORIGIN_NONE = 0,
    WALLPAPER_ORIGIN_RESERVED_TOP,
    WALLPAPER_ORIGIN_LOCAL,
} wallpaper_origin_owner_t;

static wallpaper_origin_owner_t s_origin_owner;
```

On `LV_EVENT_PRESSED`, classify once before any hold/delete/carousel mutation:

```c
s_origin_owner =
    point.y >= 0 && point.y < ui_metrics_top_edge()
        ? WALLPAPER_ORIGIN_RESERVED_TOP
        : WALLPAPER_ORIGIN_LOCAL;
if (s_origin_owner == WALLPAPER_ORIGIN_RESERVED_TOP) {
    s_pressed = false;
    s_interaction_active = false;
    s_consume_trailing_click = true;
    lv_indev_wait_release(lv_indev_active());
    return;
}
```

Only `WALLPAPER_ORIGIN_LOCAL` may enter `wallpaper_view_drag_begin/update`, hold, horizontal move, or vertical delete. Release/lost/reset/cancel/view stop sets `s_origin_owner = WALLPAPER_ORIGIN_NONE` exactly once and never redispatches the press.

- [ ] **Step 5: Preserve global capture and modal precedence**

Keep the Sheet sensor on `lv_layer_top()`, height `ui_metrics_top_edge()`, and axis lock `GESTURE_ROUTER_DIRECTION_LOCK_PX`. Confirm the code computes:

```c
const bool horizontal = abs(dx) >= abs(dy);
if (horizontal) {
    s_axis_cancelled = true;
} else if (dy >= GESTURE_ROUTER_DIRECTION_LOCK_PX) {
    begin_sheet_drag();
}
```

`ui_wallpaper_rebind_modal_state()` calls `ui_global_settings_sheet_set_modal_blocked(true)` before modal construction and calls `false` on invalid/terminal/reset/allocation-failure paths. Modal appearance closes/settles Sheet and cancels local Wallpaper input; no trailing press is replayed.

- [ ] **Step 6: Prove in-place restoration and animation pause/resume**

Update the global Sheet real-page matrix to exactly:

```c
static const char *const page_names[] = {
    "launcher", "wallpaper", "weather", "pomodoro", "codex_usage",
};
```

For every page record current name, stack depth, screen identity, build count, activate/deactivate count, and one page-local state value. Open/close the real Sheet and assert every value unchanged. Add Wallpaper cases for static display, in-flight slide, pending semantic acknowledgement, and live animation. The animation case must retain cover descriptor/cache generation/player identity, pause frame polling while obscured, resume after close, and retire each pre/post-close frame once.

- [ ] **Step 7: Run GREEN**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target gesture_arena_test_run global_settings_sheet_test_run app_interaction_bindings_test_run wallpaper_rebind_modal_test_run home_navigation_test_run wallpaper_runtime_test_run wallpaper_surface_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/home-navigation-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
```

Expected: all exit 0; top-edge Settings works on five current pages; top Wallpaper origin never deletes; non-top down reveals delete and never opens Settings; exact diagonal behavior is horizontal-first; modal/transition/terminal events produce one owner and one cleanup.

- [ ] **Step 8: Commit Task 4**

```powershell
git add -- esp32/components/ui/pages/ui_global_settings_bridge.c esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/components/ui/apps/wallpaper/wallpaper_controller.h esp32/components/ui/apps/wallpaper/wallpaper_view.c esp32/components/ui/pages/ui_global_settings_sheet.c esp32/components/ui/pages/ui_wallpaper_rebind_modal.c esp32/tests/host/gesture_arena_test.c esp32/tests/host/global_settings_sheet_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/wallpaper_rebind_modal_test.c esp32/tests/architecture/home-navigation-contract.test.ps1 esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
git diff --cached --check
git commit -m "fix(ui): arbitrate wallpaper settings and delete"
```

Review gate: independent spec reviewer checks lines 104-127, 190-239, 271-280, and 419-435. Quality reviewer checks top-layer event ordering, active-only obscuring, terminal cleanup, click consumption, animation cover lifetime, and modal allocation failure.

---

### Task 5: Delete superseded root artifacts and reverse active contracts

**Files:**
- Delete: `esp32/components/ui/apps/wallpaper/wallpaper_root.c`
- Delete: `esp32/components/ui/apps/wallpaper/wallpaper_root.h`
- Delete: `esp32/tests/host/wallpaper_root_test.c`
- Delete: `esp32/tests/host/fakes/fake_wallpaper_surface.c`
- Modify: `esp32/tests/architecture/component-layering.test.ps1`
- Modify: `esp32/tests/architecture/display-performance.test.ps1`
- Modify: `esp32/tests/architecture/home-navigation-contract.test.ps1`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/project-structure.test.ps1`
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`
- Modify: `esp32/tests/architecture/ui-assets.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-value-contract.test.ps1`
- Modify: `esp32/tests/architecture/weather-ui-contract.test.ps1`
- Modify: `esp32/README.md`
- Modify: `esp32/components/ui/README.md`
- Modify: `docs/architecture/firmware-architecture.md`
- Modify: `docs/handover/2026-08-11-main-dev-hybrid-integration.md`

**Interfaces:**
- Consumes: Task 4 final runtime/view/surface/gesture topology.
- Produces: repository contains no obsolete root/page/mode test artifact; active docs describe `startup -> launcher -> wallpaper`; architecture gates reject any reintroduction.
- Preserves: `docs/superpowers/specs/2026-08-15-wallpaper-root-global-settings-design.md`, its old plan, all `.superpowers/sdd` evidence, and BLE/repository protocol documents as historical/frozen material.

- [ ] **Step 1: Add final absence/mutation RED contracts**

At the beginning of `launcher-wallpaper-layering.test.ps1`, assert physical absence and one descriptor:

```powershell
foreach ($relativePath in @(
    'apps/wallpaper/wallpaper_root.c',
    'apps/wallpaper/wallpaper_root.h'
)) {
    if (Test-Path -LiteralPath (Join-Path $uiRoot $relativePath)) {
        throw "Superseded Wallpaper root remains: $relativePath"
    }
}
$production = (Get-ChildItem $uiRoot -Recurse -File -Include *.c,*.h |
    ForEach-Object { Get-Content -Raw -LiteralPath $_.FullName }) -join "`n"
foreach ($token in @(
    'wallpaper_root_page', 'wallpaper_manage',
    'WALLPAPER_PRESENTATION_BROWSE',
    'WALLPAPER_PRESENTATION_MANAGEMENT'
)) {
    if ($production.Contains($token)) {
        throw "Superseded Wallpaper topology remains: $token"
    }
}
if ([regex]::Matches(
        $wallpaperApp, 'static\s+const\s+lv_lib_pm_page_t').Count -ne 1) {
    throw 'Wallpaper must register exactly one app page descriptor'
}
```

Place the token rule in a reusable function and prove the gate is mutation-sensitive without writing repository files:

```powershell
function Assert-NoDualWallpaperTopology {
    param([Parameter(Mandatory = $true)][string]$Text)
    foreach ($token in @(
        'wallpaper_root_page', 'wallpaper_manage',
        'WALLPAPER_PRESENTATION_BROWSE',
        'WALLPAPER_PRESENTATION_MANAGEMENT'
    )) {
        if ($Text.Contains($token)) {
            throw "Superseded Wallpaper topology remains: $token"
        }
    }
}

Assert-NoDualWallpaperTopology -Text $production
foreach ($mutation in @(
    $production + "`n.name = `"wallpaper_manage`";",
    $production + "`nWALLPAPER_PRESENTATION_BROWSE"
)) {
    $rejected = $false
    try {
        Assert-NoDualWallpaperTopology -Text $mutation
    } catch {
        $rejected = $true
    }
    if (-not $rejected) {
        throw 'Dual-Wallpaper topology mutation escaped the gate'
    }
}
```

- [ ] **Step 2: Run RED**

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
```

Expected: fails because `wallpaper_root.c/.h` and their host test still exist on disk even though Task 3 removed them from compiled topology.

- [ ] **Step 3: Delete the four unreferenced artifacts**

Delete exactly the four files listed in this task. Task 3 already removed their compiled references; prove that handoff before deletion and fail instead of repairing Task 3 debt here:

```powershell
$compiled = Get-Content -Raw esp32/components/ui/CMakeLists.txt
$host = Get-Content -Raw esp32/tests/host/CMakeLists.txt
foreach ($token in @(
    'wallpaper_root.c', 'wallpaper_root_test',
    'fakes/fake_wallpaper_surface.c'
)) {
    if (($compiled + "`n" + $host).Contains($token)) {
        throw "Task 3 compiled-reference debt remains: $token"
    }
}
```

After deletion, `Test-Path -LiteralPath` must return false for each path; do not add replacement production code or a second test double. The Task 3 single-visit tests remain the coverage for native surface, visit teardown/re-entry, typed move/select/cancel, delete, preview/player/token ownership, radio/rebind state, and delayed destroy.

- [ ] **Step 4: Rewrite active architecture contracts**

Across the listed gates, require these exact final facts:

```powershell
if ($uiSource -notmatch 'lv_lib_pm_set_resident_root\s*\(\s*"launcher"\s*,\s*NULL') {
    throw 'Launcher resident root contract missing'
}
if ($startup -notmatch 'goto_root_ex\s*\(\s*"launcher"') {
    throw 'Startup Launcher contract missing'
}
if ($wallpaperApp -notmatch '\.name\s*=\s*"wallpaper"') {
    throw 'Single Wallpaper app page missing'
}
if ($uiSource -match 'wallpaper_app_state\s*\(' -or
    $wallpaperController -notmatch 'wallpaper_controller_visit_active') {
    throw 'Wallpaper inactive state can reach page runtime'
}
if ($settingsBridge -match 'wallpaper_root' -or
    $settingsBridge -notmatch 'wallpaper_controller_visit_active') {
    throw 'Settings bridge is not active-Wallpaper-only'
}
```

Retain the sole settings-panel owner mutation test, three native-image checks, shared 12-pixel constant, frame source-clear-before-release rules, no compositor tokens, no `ui_page_home*`, and NOT_FOUND-only Launcher fallbacks.

- [ ] **Step 5: Update only active documentation**

Use this topology text in all four active documents:

```text
startup -> launcher (only resident root)
launcher -> wallpaper / weather / pomodoro / codex_usage
app back -> launcher at the same selected item
top-edge down on any page -> one global Settings Sheet overlay
non-top down on wallpaper -> delete menu
```

Document that each Wallpaper entry creates one native view/runtime visit, posts a fresh catalog request, warms at most one of three slots per tick, and destroys sources/cache/player/timers/tokens on leave. Identify `wallpaper_surface` as a private native image/lifetime helper, not a page or second presentation. Cite `docs/superpowers/specs/2026-08-15-launcher-root-single-wallpaper-design.md` as the current corrective design and retain the older design as historical.

- [ ] **Step 6: Run all static/focused GREEN gates**

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite architecture
cmake --build esp32/.cache/host-tests/app-events --target home_navigation_test_run wallpaper_runtime_test_run wallpaper_surface_test_run global_settings_sheet_test_run gesture_arena_test_run app_interaction_bindings_test_run wallpaper_rebind_modal_test_run
rg -n 'wallpaper_root_page|wallpaper_manage|WALLPAPER_PRESENTATION_BROWSE|WALLPAPER_PRESENTATION_MANAGEMENT' esp32/components esp32/tests esp32/README.md docs/architecture docs/handover
```

Expected: architecture exits 0 with its full count; all focused targets pass; final `rg` exits 1 with no match. Matches inside frozen historical specs/plans/evidence are permitted because they document the superseded topology and are deliberately outside this command.

- [ ] **Step 7: Commit Task 5**

```powershell
git add -A -- esp32/components/ui/apps/wallpaper/wallpaper_root.c esp32/components/ui/apps/wallpaper/wallpaper_root.h esp32/tests/host/wallpaper_root_test.c esp32/tests/host/fakes/fake_wallpaper_surface.c esp32/tests/architecture esp32/README.md esp32/components/ui/README.md docs/architecture/firmware-architecture.md docs/handover/2026-08-11-main-dev-hybrid-integration.md
git diff --cached --check
git diff --cached --name-only | Select-String -SimpleMatch '.superpowers/sdd/progress.md' | ForEach-Object { throw 'progress.md was staged' }
git commit -m "refactor(ui): remove superseded wallpaper root"
```

Review gate: independent spec reviewer maps every Migration row (lines 346-380) and every architecture contract (lines 437-455) to the diff. Quality reviewer runs the mutation fixtures, checks deleted target coverage has a named replacement, and verifies frozen documents were not edited.

---

### Task 6: Fresh verification, serial board builds, matching flash, and physical acceptance

**Files:**
- Create (ignored evidence): `.superpowers/sdd/launcher-root-single-wallpaper-report.md`
- Modify only after a new focused failing test proves a defect: the responsible production/test file; commit that fix separately and restart every affected gate.

**Interfaces:**
- Consumes: reviewed Task 5 commit and a worktree whose only unrelated change is parent-owned `.superpowers/sdd/progress.md`.
- Produces: fresh host/architecture/BSP/workflow/porting/all evidence, clean V1/S3 manifests with seven verified artifacts each, connected-board identity/flash evidence, and explicit physical PASS/FAIL/NOT-RUN rows.

- [ ] **Step 1: Move the ignored host cache safely and run fresh focused suites**

Resolve and validate the cache path before moving it:

```powershell
$repo = (Resolve-Path 'C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev').Path
$cache = [IO.Path]::GetFullPath((Join-Path $repo 'esp32/.cache/host-tests'))
$allowed = [IO.Path]::GetFullPath((Join-Path $repo 'esp32/.cache'))
if (-not $cache.StartsWith($allowed + [IO.Path]::DirectorySeparatorChar)) {
    throw "Unsafe cache path: $cache"
}
if (Test-Path -LiteralPath $cache) {
    $backup = Join-Path $allowed (
        'host-tests-launcher-single-' + (Get-Date -Format 'yyyyMMdd-HHmmssfff'))
    Move-Item -LiteralPath $cache -Destination $backup
}
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite host
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite architecture
```

Expected: both exit 0; native runtime/surface, single-page lifecycle/retry, Launcher navigation, Settings, gesture, modal, and app interaction executables are rebuilt and run from an empty cache.

- [ ] **Step 2: Run BSP, workflow, porting, then the authoritative aggregate**

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite bsp
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite workflow
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite porting
$evidence = Join-Path $env:TEMP ('eebadge-single-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $evidence | Out-Null
$stdout = Join-Path $evidence 'all.stdout.log'
$stderr = Join-Path $evidence 'all.stderr.log'
$proc = Start-Process powershell.exe -Wait -PassThru -NoNewWindow `
    -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',
                  'esp32/tests/run-tests.ps1','-Suite','all' `
    -RedirectStandardOutput $stdout -RedirectStandardError $stderr
if ($proc.ExitCode -ne 0) { exit $proc.ExitCode }
Select-String -LiteralPath $stdout -Pattern '^EEBADGE_TESTS_OK suite=all count=[0-9]+ failures=0$'
```

Expected: every suite exits 0 and stdout contains exactly one terminal aggregate sentinel with `failures=0`.

- [ ] **Step 3: Run serial clean ESP-IDF 5.5.4 builds and validate manifests**

Run V1 to completion before S3:

```powershell
$env:PYTHONUTF8 = '1'
$env:PYTHONIOENCODING = 'utf-8'
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
Push-Location esp32
try {
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -Board eebadge_v1 -Clean
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -Board eebadge_s3 -Clean
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    . ./tools/common.ps1
    $root = Get-EEBadgeProjectRoot
    $head = Get-EEBadgeGitCommit -ProjectRoot $root
    $digest = Get-EEBadgeSourceDigest -ProjectRoot $root
    foreach ($board in @('eebadge_v1', 'eebadge_s3')) {
        $profile = Get-EEBadgeBoardProfile -ProjectRoot $root -Board $board
        $manifest = Get-ValidatedEEBadgeBuildManifest `
            -ManifestPath $profile.ManifestPath `
            -ExpectedProjectRoot $root `
            -ExpectedBuildRoot $profile.BuildRoot `
            -ExpectedGitCommit $head `
            -ExpectedSourceDigest $digest
        if (@($manifest.artifacts).Count -ne 7) {
            throw "$board manifest does not contain seven artifacts"
        }
    }
} finally {
    Pop-Location
}
```

Expected: V1 is 16 MB/CST820/LCD QSPI 80 MHz, S3 is 32 MB/CST9217/LCD QSPI 40 MHz, each application fits its 8 MiB slot, and manifest HEAD/source digest/build root/size/SHA-256 all validate.

- [ ] **Step 4: Run final static integrity checks**

```powershell
git diff --check
if (git ls-files -u) { throw 'Unmerged paths remain' }
$markers = rg -n '^(<<<<<<<|=======|>>>>>>>)' esp32 docs
if ($LASTEXITCODE -eq 0) { throw $markers }
$retired = rg -n 'wallpaper_root_page|wallpaper_manage|WALLPAPER_PRESENTATION_BROWSE|WALLPAPER_PRESENTATION_MANAGEMENT|bsp_display_set_rgb565_pre_submit_callback|copy_rect_under_nonzero' esp32/components esp32/tests esp32/README.md docs/architecture docs/handover
if ($LASTEXITCODE -eq 0) { throw $retired }
git status --short
```

Expected: no diff error, unmerged path, conflict marker, retired topology/compositor token, or unexplained change. `.superpowers/sdd/progress.md` remains modified and unstaged.

- [ ] **Step 5: Identify hardware read-only and flash only a matching validated profile**

Enumerate serial ports and run read-only chip/flash identification before any flash. Match 16 MB+CST820-compatible device to `eebadge_v1`; match 32 MB+CST9217 device to `eebadge_s3`. For a confirmed V1 on `COM4`, the mutation command is:

```powershell
Push-Location esp32
try {
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/flash.ps1 -Board eebadge_v1 -Port COM4
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} finally {
    Pop-Location
}
```

Use the actual detected port instead of assuming `COM4`. Do not erase the chip or storage/NVS. Use the manifest-selected bootloader, partition table, and application only. Run read-only `verify_flash` for those exact offsets/artifacts and capture bounded serial boot output. If only one supported board is present, flash only its matching profile and mark the other board physical rows `NOT RUN`; never infer S3 hardware success from its clean build.

- [ ] **Step 6: Perform the physical acceptance matrix**

On each available matching board:

1. Boot ten times or power-cycle sufficiently to confirm every normal boot lands visibly on Launcher without a Wallpaper frame appearing first.
2. Move Launcher selection to Wallpaper, open it, then Back; confirm Launcher returns to Wallpaper rather than index zero. Repeat after visiting Weather, Pomodoro, and Codex Usage.
3. Before Wallpaper entry, confirm no Wallpaper catalog/materialization/player diagnostics. On entry confirm one catalog visit, native static image, horizontal current/neighbor movement, animated preview, upload/radio/rebind/status chrome, and no `EEBADGE_WALLPAPER_COMPOSE` line.
4. Open/close top-edge Settings on Launcher, Wallpaper, Weather, Pomodoro, and Codex Usage. Confirm same page and local state, brightness/volume adjustment, battery/Bluetooth/power controls, and no page rebuild.
5. On Wallpaper, start at `y = top_edge - 1` and drag down: Settings opens and delete remains closed. Start at `y = top_edge` or lower and drag down past 72 pixels: delete opens and Settings remains closed.
6. Exercise 11/12-pixel boundaries, exact diagonal tie, direction reversal after lock, finger crossing the top band, lost/cancelled press, transition start, and rebind modal priority; confirm one action at most and no trailing click.
7. Open/close Settings during static display, slide, pending selection acknowledgement, and animation. Confirm stable cover, pause/resume or safe settle, no recycled frame, and the next frame displays.
8. Leave Wallpaper and observe no further UI cache warm, player poll, borrowed frame, or image refresh; re-enter and confirm a fresh catalog request.

Record each row as `PASS`, `FAIL`, or `NOT RUN` with board, port, firmware hash, timestamp, and direct observation. A missing board or unavailable human-touch step is not a pass.

- [ ] **Step 7: Write the ignored verification report and close defects correctly**

Create `.superpowers/sdd/launcher-root-single-wallpaper-report.md` containing every command, exit code, suite count, focused sentinel, image size/headroom/hash, seven manifest artifacts per board, connected-board identity, exact flash offsets, boot diagnostics, physical matrix, and explicit NOT-RUN reason. Because `.superpowers/sdd` is ignored and parent-owned workflow state lives there, do not stage the report or `progress.md`.

If any verification exposes a defect, stop the acceptance claim, add a focused failing test, implement the minimum fix, commit only the responsible source/test files with a defect-specific message, obtain both reviews, and rerun every affected focused suite plus fresh aggregate and both clean builds. If verification is green and changes no tracked source, create no empty commit.

Expected final state: the reviewed Task 5 implementation commit remains HEAD unless a proven defect fix was required; manifests match that exact HEAD and source digest; hardware claims do not exceed direct evidence.

---

## Plan Self-Review

### Spec coverage

- Launcher root, startup, app fallback, and selection restoration: Task 1.
- One registered Wallpaper page, deferred work, fresh entry/leave teardown, active-only state, and 20 ms/three-attempt visit retry: Task 2.
- One runtime/cache/player/surface; native `lv_image` binding/invalidation; typed move/select; source clearing and draw-completion retirement: Task 3.
- Top-edge global Settings, non-top delete, 12-pixel horizontal-first ownership, cancellation, modal priority, and in-place restore/pause: Task 4.
- Migration deletion table, active architecture/docs, no Home/compositor/dual mode: Task 5.
- Fresh suites, pinned serial V1/S3 builds, artifact/static gates, matching flash, both-board physical matrix, and evidence limits: Task 6.

### Interface consistency

- Task 2 alone temporarily consumes the old presentation-typed attach API.
- Task 3 publishes the final untyped `attach`, `detach`, `move`, and `transition` signatures; Tasks 4-6 use only those signatures.
- `wallpaper_controller_visit_active()` is introduced once in Task 2 and is the sole active-page predicate used by the Task 4 settings bridge and Task 5 architecture gate.
- The view owns LVGL objects/gesture positions; runtime owns descriptors/cache/player/timers/tokens; surface owns image binding and frame visual retirement. No task assigns one resource to two owners.

### Execution handoff

Use `superpowers:subagent-driven-development` for sequential execution: dispatch one fresh implementation worker for each task, then one fresh specification reviewer and one fresh code-quality reviewer before accepting that task's commit. The worker receives only this plan, the approved spec, the exact reviewed base commit, and its task boundary. Do not dispatch Task N+1 until Task N has both review gates and focused GREEN evidence.
