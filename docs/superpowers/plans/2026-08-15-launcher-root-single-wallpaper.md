# Launcher Root and Single Wallpaper Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make Launcher the only startup/resident root, expose exactly one visit-scoped Wallpaper page from Launcher, preserve native LVGL image refresh and frame safety, and arbitrate top-edge Settings versus non-top Wallpaper delete gestures globally.

**Architecture:** Keep the existing page manager, app registry, `ui_global_settings_sheet`, settings panel, rebind modal, typed Wallpaper business task, three-slot cache, and native `wallpaper_surface`. First move residency and fallback ownership to Launcher; then make the ordinary Wallpaper app the only registered `wallpaper` page and give each entry a fresh controller/runtime visit. Finally remove the browse/root and presentation-mode compatibility layer, retain one native `lv_image` view, and reverse all active architecture and handoff contracts.

**Tech Stack:** C11, LVGL, ESP-IDF 5.5.4, FreeRTOS-backed typed app queues, CMake/MinGW host tests, PowerShell architecture/workflow gates, ESP32-S3 V1 and S3 board profiles.

## Global Constraints

- Work only in `C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev`. The execution base is the commit that contains the final reviewed version of this plan: before Task 1, require `git rev-parse HEAD` to equal `git log -1 --format=%H -- docs/superpowers/plans/2026-08-15-launcher-root-single-wallpaper.md`. Every later task starts from the reviewed commit produced by the preceding task.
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
| 1 | final reviewed plan commit verified by the command above | Launcher root/startup/fallback and selection persistence only | A resident `launcher`; Wallpaper is still temporarily named `wallpaper_manage` and dead `wallpaper_root.*` remains compiled but unregistered. |
| 2 | reviewed Task 1 commit | One registered `wallpaper`, active-only production state ingress, fresh visit lifecycle, bounded catalog retry | `wallpaper_controller` owns one visit; `wallpaper_app_state()` remains as an uncalled compatibility adapter only for the still-built `wallpaper_root_test`; obsolete root/presentation types remain Task 3 debt. |
| 3 | reviewed Task 2 commit | One native runtime/view/surface path, no compiled root or dual presentation | Exact single-page runtime/surface interfaces consumed by gesture work. |
| 4 | reviewed Task 3 commit | Global top origin versus Wallpaper non-top delete, modal/transition cancellation | Final input ownership and active-controller Settings bridge. |
| 5 | reviewed Task 4 commit | Physical deletion and contract/document cleanup | Repository-wide final topology with all focused and architecture gates green. |
| 6 | reviewed Task 5 commit | Fresh suites, serial board builds, manifest/device/physical evidence | Verification report; no source commit unless a focused defect fix is required. |

Task 1 intentionally leaves two named cleanup debts: the app page remains `wallpaper_manage`, and `wallpaper_root.*` remains in the UI component although it is not registered or navigable. Task 2 closes the page-name and production inactive-runtime debt but keeps `wallpaper_app_state()` reachable only from `wallpaper_root_test` so that the intermediate host tree links and stays green. Task 3 removes that adapter, its root-test target, every compiled root reference, the bridge's root dependency, and presentation modes in one linkable commit. Task 5 deletes the now-unreferenced files and rewrites active documentation. No other intermediate gate debt is permitted.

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

Replace `test_launcher_returns_to_wallpaper_root` in `esp32/tests/host/home_navigation_test.c` with this executable root-stability case:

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

Replace the old call in `main()` and update its exact sentinel:

```c
test_launcher_is_terminal_root_and_selection_survives_app();
puts("EEBADGE_HOME_NAVIGATION_OK root=launcher "
     "fallback=not-found-only transition=fenced single=stable "
     "vertical=consumed release=once geometry=runtime");
```

- [ ] **Step 2: Write the resident-screen RED assertion**

In `page_manager_test.c`, rename the existing `s_page_home` fixture page name and lifecycle page name to `launcher`. Replace the entire resident fixture block currently spanning lines 255-303, not only the later directional block:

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

fake_lvgl_reset();
s_event_count = 0U;
reset_lifecycle_counters();
lv_lib_pm_init();
app_registry_init();
assert(lv_lib_pm_register(&s_page_home) == ESP_OK);
assert(lv_lib_pm_register(&s_page_a) == ESP_OK);
assert(lv_lib_pm_set_resident_root(
           "missing", home_did_hide) == ESP_ERR_NOT_FOUND);
assert(lv_lib_pm_set_resident_root(
           "launcher", home_did_hide) == ESP_OK);
assert(app_registry_register(&s_app_a) == ESP_OK);
ui_page_lifecycle_install(&s_home_lifecycle);

assert(lv_lib_pm_goto("launcher") == ESP_OK);
lv_obj_t *const resident_launcher_screen = s_home_screen;
assert(resident_launcher_screen != NULL);
assert(s_home_builds == 1U && s_home_destroys == 0U);
assert(s_event_count == 2U);
assert(s_events[0] == 20 && s_events[1] == 21);
assert(lv_lib_pm_goto("a") == ESP_OK);
assert(s_event_count == 5U);
assert(s_events[2] == 1 && s_events[3] == 22 && s_events[4] == 2);
fake_lvgl_fire_timers_before_screen_transition();
assert(s_home_hidden == 0U);
assert(lv_lib_pm_transition_active());
fake_lvgl_complete_screen_transition();
assert(!lv_lib_pm_transition_active());
assert(s_home_builds == 1U && s_home_destroys == 0U);
assert(s_home_hidden == 1U);
assert(fake_lvgl_live_object_count() == 2U);

assert(lv_lib_pm_goto("launcher") == ESP_OK);
assert(s_events[5] == 4 && s_events[6] == 21);
assert(lv_display_get_screen_loading(NULL) == resident_launcher_screen);
fake_lvgl_fire_timers();
assert(s_event_count == 8U && s_events[7] == 7);
assert(s_home_builds == 1U && s_home_destroys == 0U);
assert(lv_screen_active() == resident_launcher_screen);
assert(fake_lvgl_live_object_count() == 1U);
```

Then migrate the lines 305-end directional block mechanically: every root/current literal `"wallpaper"` becomes `"launcher"`, the comment becomes `launcher -> app -> launcher`, and the final `puts` is exactly:

```c
puts("EEBADGE_PAGE_MANAGER_OK lifecycle=composite launcher=root "
     "transition=directional pending-destroy=flushed");
```

This code remains in the existing `page_manager_test.c::main()` and `page_manager_test_run` CMake target.

- [ ] **Step 3: Run the focused RED gate**

Run:

```powershell
cmake -S esp32/tests/host -B esp32/.cache/host-tests/app-events -G 'MinGW Makefiles' '-DEEBADGE_PROJECT_ROOT=C:/Users/landin/Desktop/kingham/EEBadge-fw-integration-main-dev/esp32'
cmake --build esp32/.cache/host-tests/app-events --target page_manager_test_run home_navigation_test_run
```

Expected: `page_manager_test_run` passes with the migrated Launcher fixture; `home_navigation_test_run` fails because production still routes a downward Launcher owner through `lv_lib_pm_pop_ex(...DOWN)` and still falls back to `wallpaper` instead of `launcher`.

- [ ] **Step 4: Register Launcher and remove root-exit navigation**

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

- [ ] **Step 5: Point every empty-stack fallback to Launcher**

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

- [ ] **Step 6: Reverse the transitional architecture contracts**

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

- [ ] **Step 7: Run GREEN and the task review gate**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target page_manager_test_run home_navigation_test_run app_interaction_bindings_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/home-navigation-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/weather-ui-contract.test.ps1
```

Expected: all commands exit 0; output identifies `launcher` as resident/root, preserves left-push/right-pop, shows zero Launcher downward navigation, and restores the selected Wallpaper tile after return.

- [ ] **Step 8: Commit Task 1**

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
- Modify: `esp32/tests/host/wallpaper_root_test.c`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/architecture/home-navigation-contract.test.ps1`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`

**Interfaces:**
- Consumes: Task 1 resident Launcher; `app_registry_route_state()` active-page filter; `wallpaper_runtime_init/deinit`; existing `wallpaper_view_render_carousel`, `wallpaper_view_surface`, typed command posting, and one-shot LVGL timers.
- Produces: sole registered descriptor `.name = "wallpaper"`; `bool wallpaper_controller_visit_active(void)`; visit generation; immediate catalog attempt plus 20 ms attempts 2/3; active-only state forwarding; source-clear/view teardown before runtime deinit.
- Known handoff debt: runtime/view still carry `WALLPAPER_PRESENTATION_MANAGEMENT`; dead `wallpaper_root.*` remains compiled but unregistered; `wallpaper_app_state()` remains defined and is called only by `wallpaper_root_test`. Production `ui.c` no longer calls that adapter. Task 3 removes the adapter, root target/build references, bridge dependency, and presentation types together.

- [ ] **Step 1: Add the catalog-post failure control**

First add the one controller setup helper used by every successful-build test:

```c
static void build_and_enter_wallpaper_controller(lv_obj_t *screen)
{
    assert(screen != NULL);
    wallpaper_controller_build(screen);
    wallpaper_controller_enter();
    assert(wallpaper_controller_visit_active());
}
```

Mechanically migrate all 79 pre-existing `wallpaper_controller_build(...)` call sites in `app_interaction_bindings_test.c`: 77 successful-build sites become one helper call and any adjacent explicit `wallpaper_controller_enter()` is removed. Keep raw calls only in `test_failed_build_after_preview_has_no_runtime_access()`, `test_failed_build_allows_fresh_visit_only()`, and `test_failed_build_posts_nothing_and_reentry_is_fresh()`; after each failed call, assertions are limited to controller/activity, command-count, timer-count, and teardown observables until a separate successful build+enter. Every successful new Task 2 test uses the helper.

The old controller tests encode the retired reusable-management session. Replace these functions and their same-position `main()` calls one-for-one:

| Remove old function and runner call | Add visit-scoped function and runner call |
|---|---|
| `test_wallpaper_reentry_collision_is_fail_closed()` | `test_leave_requires_fresh_build_and_enter()` |
| `test_wallpaper_reentry_reclaims_management_for_swipe()` | `test_new_visit_build_reclaims_swipe()` |
| `test_wallpaper_leave_fences_stale_state_until_newer_reentry()` | `test_leave_rejects_state_until_fresh_visit()` |
| `test_wallpaper_carousel_delete_refresh_empty_leave_destroy()` | `test_carousel_release_and_fresh_visit_are_balanced()` |
| `test_failed_rebuild_cannot_strand_runtime_preview()` | `test_failed_build_after_preview_has_no_runtime_access()` |
| `test_failed_management_build_cannot_block_direct_browse_warm()` | `test_failed_build_allows_fresh_visit_only()` |
| `test_wallpaper_destroy_rejects_all_late_state()` | `test_destroy_deinits_and_rejects_all_late_state()` |
| `test_wallpaper_direct_exit_requires_strictly_newer_reentry()` | `test_direct_exit_reentry_requires_fresh_build_and_enter()` |

Use these complete replacements; there is no direct Browse attach and every leave is followed by destroy plus a new screen/build/enter before state is accepted:

```c
static void test_leave_requires_fresh_build_and_enter(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    assert(wallpaper_controller_visit_active());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    wallpaper_controller_leave();
    assert(!wallpaper_controller_visit_active());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    wallpaper_controller_destroy();
    lv_obj_delete(first);

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 2U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(second);
}

static void test_new_visit_build_reclaims_swipe(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(first);

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 3U);
    state.sequence = 461U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    assert(surface != NULL);
    reset_command_counts();
    wallpaper_press(surface->root, 200, 200);
    wallpaper_move(surface->root, 120, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    wallpaper_release(surface->root, 120, 200);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(second);
}

static void test_leave_rejects_state_until_fresh_visit(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    state.sequence = 500U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_controller_leave();
    ++state.sequence;
    wallpaper_controller_state(&state);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(!wallpaper_controller_visit_active());
    wallpaper_controller_destroy();
    lv_obj_delete(first);

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    ++state.sequence;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &snapshot));
    assert(snapshot.state_sequence == 502U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(second);
}

static void test_carousel_release_and_fresh_visit_are_balanced(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    app_ui_msg_t state = wallpaper_carousel_message(100U, 0U, 3U);
    state.sequence = 510U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_live_images == 3U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(first);

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    state = wallpaper_carousel_message(200U, 0U, 1U);
    state.sequence = 511U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_live_images == 1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(second);
}

static void test_failed_build_after_preview_has_no_runtime_access(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const active = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(active);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 520U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(active);

    lv_obj_t *const failed = lv_obj_create(NULL);
    fake_lvgl_fail_create_after(0U);
    wallpaper_controller_build(failed);
    assert(!wallpaper_controller_visit_active());
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_destroy();
    lv_obj_delete(failed);
}

static void test_failed_build_allows_fresh_visit_only(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const failed = lv_obj_create(NULL);
    fake_lvgl_fail_create_after(0U);
    wallpaper_controller_build(failed);
    assert(!wallpaper_controller_visit_active());
    assert(s_command_log_count == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_destroy();
    lv_obj_delete(failed);

    lv_obj_t *const fresh = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(fresh);
    app_ui_msg_t state = wallpaper_carousel_message(300U, 0U, 3U);
    state.sequence = 530U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &snapshot));
    assert(snapshot.state_sequence == 530U);
    assert(snapshot.selected_item_id == 300U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(fresh);
}

test_leave_requires_fresh_build_and_enter();
test_new_visit_build_reclaims_swipe();
test_leave_rejects_state_until_fresh_visit();
test_carousel_release_and_fresh_visit_are_balanced();
test_failed_build_after_preview_has_no_runtime_access();
test_failed_build_allows_fresh_visit_only();
```

Replace the final two retired reusable-session tests with these complete lifecycle cases. Destroy owns deinit and release; no test may read a runtime snapshot after destroy. Direct exit is completed with leave/destroy, and reentry is a different screen plus a fresh build/enter:

```c
static void test_destroy_deinits_and_rejects_all_late_state(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    state.sequence = 400U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_live_images == 1U);

    wallpaper_controller_destroy();
    assert(!wallpaper_controller_visit_active());
    assert(!wallpaper_runtime_shared()->initialized);
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    assert(fake_lvgl_live_timer_count() == 0U);
    const size_t loads = s_wallpaper_load_count;
    const size_t releases = s_wallpaper_release_count;
    const size_t commands = s_command_log_count;

    state.sequence = 401U;
    wallpaper_controller_state(&state);
    assert(s_wallpaper_load_count == loads);
    assert(s_wallpaper_release_count == releases);
    assert(s_command_log_count == commands);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(!wallpaper_runtime_shared()->initialized);
    lv_obj_delete(screen);
}

static void test_direct_exit_reentry_requires_fresh_build_and_enter(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_pop_exit_count = 0U;
    s_pop_exit_result = ESP_OK;
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    state.sequence = 500U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    app_ui_msg_t exit_state = state;
    exit_state.sequence = 501U;
    exit_state.payload.wallpaper.page = 0U;
    wallpaper_controller_state(&exit_state);
    assert(s_pop_exit_count == 1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(!wallpaper_controller_visit_active());
    assert(!wallpaper_runtime_shared()->initialized);
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(first);

    const size_t commands_after_destroy = s_command_log_count;
    state.sequence = 502U;
    wallpaper_controller_state(&state);
    assert(s_command_log_count == commands_after_destroy);
    assert(fake_lvgl_pending_async_count() == 0U);

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    state.sequence = 503U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &snapshot));
    assert(snapshot.state_sequence == 503U);
    assert(snapshot.selected_item_id == 10U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(second);
}

test_destroy_deinits_and_rejects_all_late_state();
test_direct_exit_reentry_requires_fresh_build_and_enter();
```

Delete both old function bodies and both old `main()` calls; do not retain `test_wallpaper_destroy_rejects_all_late_state` or `test_wallpaper_direct_exit_requires_strictly_newer_reentry` as aliases.

The full `rg` audit also finds six later root/direct-Browse handoff functions in the same target. Delete these complete functions in Task 2, together with their six consecutive `main()` calls; do not defer them to Task 3 and do not attach a runtime after controller leave/destroy/deinit:

```text
test_wallpaper_controller_handoff_retains_shared_runtime
test_root_to_management_handoff_reopens_typed_move
test_management_native_surface_reuses_root_cache_and_delete_reveal
test_deferred_management_state_reaches_runtime_before_destroy
test_shared_runtime_owns_production_frame_retirement
test_management_delayed_destroy_cannot_mutate_new_presentation
```

`test_old_destroy_cannot_release_successor_visit()` below is the visit-scoped replacement for the delayed-destroy case: it performs a new `build_and_enter_wallpaper_controller(second)`, never directly attaches a surface, and proves the old destroy callback cannot mutate the new visit. The new swipe, frame-retirement, state-routing, and fresh-visit tests above replace the other five. Add this exact Task 2 audit to `launcher-wallpaper-layering.test.ps1`:

```powershell
$bindings = Get-Content -Raw `
    (Join-Path $projectRoot 'tests/host/app_interaction_bindings_test.c')
foreach ($retiredTestToken in @(
    'wallpaper_root_',
    'WALLPAPER_PRESENTATION_BROWSE',
    'test_wallpaper_controller_handoff_retains_shared_runtime',
    'test_management_delayed_destroy_cannot_mutate_new_presentation',
    'test_wallpaper_destroy_rejects_all_late_state',
    'test_wallpaper_direct_exit_requires_strictly_newer_reentry'
)) {
    if ($bindings.Contains($retiredTestToken)) {
        throw "Task 2 app test retains root/direct-Browse handoff: $retiredTestToken"
    }
}
if ($bindings -match '\bwallpaper_runtime_attach\s*\(') {
    throw 'App test directly attaches a runtime instead of a fresh visit'
}
```

Add this executable audit to `launcher-wallpaper-layering.test.ps1`:

```powershell
$bindings = Get-Content -Raw `
    (Join-Path $projectRoot 'tests/host/app_interaction_bindings_test.c')
if ([regex]::Matches(
        $bindings, '\bbuild_and_enter_wallpaper_controller\s*\(').Count -lt 78) {
    throw 'Successful Wallpaper controller builds did not migrate to enter helper'
}
if ([regex]::Matches(
        $bindings, '\bwallpaper_controller_build\s*\(').Count -ne 4) {
    throw 'Only helper body and three failed-build injections may call raw build'
}
```

Then extend the existing command-post fake with a catalog-only failure budget so unrelated commands keep their current result:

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
```

Add `s_catalog_post_failures_remaining = 0U;` to `reset_command_counts()` so every test owns its failure sequence.

- [ ] **Step 2: Add the inactive/three-attempt RED test**

Add this complete production-path case to `app_interaction_bindings_test.c`:

```c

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
    build_and_enter_wallpaper_controller(screen);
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
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}
```

- [ ] **Step 3: Add the exhausted-visit RED test**

Add this complete failure case; it proves the shell remains usable while cache/player/radio/open stay absent:

```c
static void test_wallpaper_catalog_exhaustion_keeps_shell_inert(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_catalog_post_failures_remaining = 3U;
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 3U);
    assert(fake_lvgl_find_descendant_by_text(
               screen, "Catalog unavailable") != NULL);
    assert(s_wallpaper_load_count == 0U);
    assert(s_wallpaper_animation_start_count == 0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_RADIO_START] == 0U);
    assert(s_command_counts[APP_UI_CMD_OPEN_APP] == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}
```

- [ ] **Step 4: Add stale-callback and runner registration RED coverage**

Extend the LVGL fake with an armed first-deletion snapshot. The helper temporarily substitutes the captured old user data into the only live timer and invokes the captured callback. This drives the controller's generation guard with a pointer equal to the new owner:

```c
/* fakes/include/lvgl.h */
void fake_lvgl_capture_next_deleted_timer(void);
void fake_lvgl_replay_last_deleted_timer_on_only_live_timer(void);

/* fakes/fake_lvgl.c: additions to lv_timer_del and the new helper */
static bool s_capture_next_deleted_timer;
static lv_timer_cb_t s_last_deleted_timer_cb;
static void *s_last_deleted_timer_user_data;

void fake_lvgl_capture_next_deleted_timer(void)
{
    s_capture_next_deleted_timer = true;
}

/* inside lv_timer_del(), before timer->deleted = true */
if (s_capture_next_deleted_timer) {
    s_capture_next_deleted_timer = false;
    s_last_deleted_timer_cb = timer->callback;
    s_last_deleted_timer_user_data = timer->user_data;
}

static lv_timer_t *only_live_timer(void)
{
    lv_timer_t *result = NULL;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        if (s_timers[index] != NULL && !s_timers[index]->deleted) {
            assert(result == NULL);
            result = s_timers[index];
        }
    }
    return result;
}

void fake_lvgl_replay_last_deleted_timer_on_only_live_timer(void)
{
    lv_timer_t *live = only_live_timer();
    assert(live != NULL);
    assert(s_last_deleted_timer_cb != NULL);
    void *const current = live->user_data;
    live->user_data = s_last_deleted_timer_user_data;
    s_last_deleted_timer_cb(live);
    if (!live->deleted) {
        live->user_data = current;
    }
}
```

Add this complete stale-generation test. It captures the first deletion because `cancel_catalog_retry()` is the first timer cleanup in the required leave order:

```c
static void test_wallpaper_old_catalog_callback_cannot_mutate_new_visit(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_catalog_post_failures_remaining = 1U;
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_capture_next_deleted_timer();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(first);

    reset_command_counts();
    s_catalog_post_failures_remaining = 1U;
    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 2U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(second);
}
```

Add these executable first-success/failed-build/re-entry cases in the same file:

```c
static void test_catalog_first_success_has_no_duplicate_after_back(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_leave();
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_failed_build_posts_nothing_and_reentry_is_fresh(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    fake_lvgl_fail_create_after(1U);
    lv_obj_t *const failed = lv_obj_create(NULL);
    wallpaper_controller_build(failed);
    assert(!wallpaper_controller_visit_active());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_destroy();

    lv_obj_t *const fresh = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(fresh);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(s_wallpaper_release_count == s_wallpaper_load_count);
    lv_obj_delete(fresh);
    lv_obj_delete(failed);
}

test_wallpaper_visit_is_deferred_and_retries_catalog_three_times();
test_wallpaper_catalog_exhaustion_keeps_shell_inert();
test_wallpaper_old_catalog_callback_cannot_mutate_new_visit();
test_catalog_first_success_has_no_duplicate_after_back();
test_failed_build_posts_nothing_and_reentry_is_fresh();
```

Replace `test_management_radio_stop_retries_synchronous_post_failure()` with the terminal-boundary assertion below and register the new name in `main()`:

```c
static void test_wallpaper_leave_never_keeps_radio_stop_timer(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_RADIO_START] == 1U);
    s_command_post_result = ESP_FAIL;
    wallpaper_controller_leave();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_RADIO_STOP] == 1U);
    assert(fake_lvgl_live_timer_count() == 0U);
    s_command_post_result = ESP_OK;
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_RADIO_STOP] == 1U);
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

test_wallpaper_leave_never_keeps_radio_stop_timer();
```

Keep the tests in the existing `app_interaction_bindings_test_run` CMake target; its existing sources already include both `app_interaction_bindings_test.c` and `fakes/fake_lvgl.c`, so Task 2 does not edit host CMake or create a second executable.

Source-clear-before-release and borrowed-token retirement are executed by `test_native_sources_invalidate_and_clear_before_release()` plus the owner draw/delete/timeout functions in Task 3; Task 2's complete re-entry test above owns catalog/timer/runtime teardown.

- [ ] **Step 5: Run RED**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_interaction_bindings_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
```

Expected: compilation fails because `wallpaper_controller_visit_active` does not exist, then the architecture gate fails because the app is still named `wallpaper_manage` and inactive `wallpaper_app_state()` initializes the shared runtime.

- [ ] **Step 6: Make the production descriptor and state ingress singular**

Use this descriptor for the only registered page:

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

Do not delete `wallpaper_app_state()` yet. Keep its current declaration/body unchanged as a compatibility adapter for `wallpaper_root_test.c` only, and add an architecture assertion that `ui.c` contains no call to it:

```powershell
$wallpaperRootTest = Get-Content -Raw `
    (Join-Path $projectRoot 'tests/host/wallpaper_root_test.c')
if ($uiSource -match '\bwallpaper_app_state\s*\(') {
    throw 'Production state pump still bypasses active app routing'
}
if ($wallpaperRootTest -notmatch '\bwallpaper_app_state\s*\(') {
    throw 'Task 2 compatibility adapter lost its only caller early'
}
```

Rename the compatibility test and update its descriptor assertion so the Task 2 page rename does not make `wallpaper_root_test_run` fail:

```c
static void test_app_descriptor_is_wallpaper_and_state_feeds_compat_runtime(void)
{
    reset_fixture();
    assert(strcmp(wallpaper_app.page->name, "wallpaper") == 0);
    const app_ui_msg_t message = catalog();
    wallpaper_app_state(&message);
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &snapshot));
    assert(snapshot.state_sequence == message.sequence);
    wallpaper_runtime_deinit(wallpaper_runtime_shared());
}

test_app_descriptor_is_wallpaper_and_state_feeds_compat_runtime();
```

- [ ] **Step 7: Add visit and retry ownership to the controller**

Add exact constants/state and the public active query:

```c
#define WALLPAPER_CATALOG_RETRY_DELAY_MS 20U
#define WALLPAPER_CATALOG_MAX_ATTEMPTS 3U

static lv_timer_t *s_catalog_retry_timer;
static uint32_t s_visit_generation;
static uint8_t s_catalog_attempts;
static uint32_t s_owned_visit_generation;
static uint32_t s_stale_destroy_callbacks;
static bool s_visit_built;
static bool s_visit_active;
static bool s_visit_owned;
static bool s_destroy_callback_due;
static bool s_catalog_posted;
static bool s_catalog_unavailable;

static void catalog_retry_timer_cb(lv_timer_t *timer);
static void show_catalog_unavailable(void);
static void show_wallpaper_unavailable(lv_obj_t *face);
static void teardown_owned_visit(
    uint32_t generation, bool terminal_commands);

bool wallpaper_controller_visit_active(void)
{
    return s_visit_owned && s_visit_active && s_visit_built &&
        s_owned_visit_generation == s_visit_generation &&
        s_runtime.initialized;
}
```

Publish the predicate in `wallpaper_controller.h` in the same Task 2 edit:

```c
bool wallpaper_controller_visit_active(void);
```

Implement one-shot generation-bound retry. A successful catalog post starts the existing app/radio session once; a failed third post renders unavailable chrome and stops:

```c
static void cancel_catalog_retry(void)
{
    if (s_catalog_retry_timer != NULL) {
        lv_timer_t *const timer = s_catalog_retry_timer;
        s_catalog_retry_timer = NULL;
        lv_timer_del(timer);
    }
}

static bool post_catalog_for_visit(void)
{
    if (!wallpaper_controller_visit_active() || s_catalog_posted ||
        s_catalog_attempts >= WALLPAPER_CATALOG_MAX_ATTEMPTS ||
        s_catalog_retry_timer != NULL) {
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
        show_catalog_unavailable();
        return false;
    }
    s_catalog_retry_timer = lv_timer_create(
        catalog_retry_timer_cb, WALLPAPER_CATALOG_RETRY_DELAY_MS,
        (void *)(uintptr_t)s_visit_generation);
    if (s_catalog_retry_timer == NULL) {
        show_catalog_unavailable();
    }
    return false;
}

static void catalog_retry_timer_cb(lv_timer_t *timer)
{
    if (timer == NULL || timer != s_catalog_retry_timer) {
        return;
    }
    const uint32_t generation =
        (uint32_t)(uintptr_t)lv_timer_get_user_data(timer);
    if (generation != s_visit_generation ||
        !wallpaper_controller_visit_active()) {
        return;
    }
    s_catalog_retry_timer = NULL;
    lv_timer_del(timer);
    (void)post_catalog_for_visit();
}
```

The callback validates both owner identity and visit generation before clearing the owner pointer and explicitly deleting the timer. It does not use `lv_timer_set_repeat_count()` or fake behavior for one-shot semantics. If timer creation fails before attempt 3, show unavailable immediately; do not perform a synchronous extra post because that would violate the fixed 20 ms spacing.

Delete `WALLPAPER_RADIO_STOP_RETRY_DELAY_MS`, `s_radio_stop_retry_timer`, `radio_stop_retry_timer_cb()`, `cancel_radio_stop_retry()`, and `post_radio_stop()` from the controller. They have no valid active-visit entry after the lifecycle correction. Leave performs one terminal best-effort `APP_UI_CMD_WALLPAPER_RADIO_STOP` post and allocates no timer; authoritative radio ownership remains in `task_wallpaper`.

- [ ] **Step 8: Make build/enter/leave a fresh page-scoped lifecycle**

At the beginning of `wallpaper_controller_build()`, retire any preceding page instance whose asynchronous destroy callback is still due, then allocate a new ownership generation before the first fallible operation:

```c
if (s_destroy_callback_due) {
    teardown_owned_visit(s_owned_visit_generation, false);
    ++s_stale_destroy_callbacks;
    s_destroy_callback_due = false;
}
s_visit_generation = s_visit_generation + 1U;
if (s_visit_generation == 0U) {
    s_visit_generation = 1U;
}
s_owned_visit_generation = s_visit_generation;
s_visit_owned = true;
s_destroy_callback_due = true;
```

Then build the face/native shell and initialize/attach the runtime. The initial render data is a real complete struct:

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
s_visit_built = true;
s_catalog_attempts = 0U;
s_catalog_posted = false;
s_catalog_unavailable = false;
```

`wallpaper_controller_enter()` sets `s_visit_active = s_visit_owned && s_visit_built && s_owned_visit_generation == s_visit_generation`, installs the cache observer, applies current modal/Settings obscuration, and calls `post_catalog_for_visit()` exactly once. It must not initialize a failed build.

`wallpaper_controller_state()` starts with:

```c
if (!wallpaper_controller_visit_active() ||
    !wallpaper_app_state_valid(message)) {
    return;
}
```

Implement `teardown_owned_visit(generation, terminal_commands)` as the only resource release path. It returns immediately unless `s_visit_owned && generation == s_owned_visit_generation`; it first clears `s_visit_owned/s_visit_active/s_visit_built`, then cancels retry, stops/detaches the exact owned runtime/view, clears sources, deinitializes, and finally zeros `s_owned_visit_generation`. On leave, call it with the captured current generation and `terminal_commands=true` in this order:

```c
static void teardown_owned_visit(
    uint32_t generation, bool terminal_commands)
{
    if (!s_visit_owned || generation == 0U ||
        generation != s_owned_visit_generation) {
        return;
    }
    s_visit_owned = false;
    s_visit_active = false;
    s_visit_built = false;
    cancel_catalog_retry();
    wallpaper_runtime_set_cache_observer(&s_runtime, NULL, NULL);
    deactivate_session();
    if (terminal_commands) {
        (void)post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
    }
    preview_stop();
    wallpaper_runtime_set_obscured(&s_runtime, true);
    wallpaper_runtime_detach(
        &s_runtime, WALLPAPER_PRESENTATION_MANAGEMENT);
    if (terminal_commands && s_radio_requested) {
        (void)post_command(APP_UI_CMD_WALLPAPER_RADIO_STOP, 0U);
    }
    s_radio_requested = false;
    if (terminal_commands) {
        (void)post_command(APP_UI_CMD_CLOSE_APP, 0U);
    }
    clean_view();
    wallpaper_runtime_deinit(&s_runtime);
    s_catalog_unavailable = false;
    s_owned_visit_generation = 0U;
}

void wallpaper_controller_leave(void)
{
    const uint32_t generation = s_owned_visit_generation;
    teardown_owned_visit(generation, true);
}
```

`wallpaper_controller_leave()` calls `teardown_owned_visit(generation, true)` and leaves `s_destroy_callback_due=true` for its page-manager callback. Repeated leave sees `s_visit_owned=false` and is a no-op. `destroy()` consumes an older callback before considering current ownership:

```c
void wallpaper_controller_destroy(void)
{
    if (s_stale_destroy_callbacks > 0U) {
        --s_stale_destroy_callbacks;
        return;
    }
    if (!s_destroy_callback_due) {
        return;
    }
    s_destroy_callback_due = false;
    teardown_owned_visit(s_owned_visit_generation, false);
}
```

Thus failed/partial build is owned and released by its matching destroy; leave/destroy are idempotent and converge to inactive; a delayed old destroy consumes only `s_stale_destroy_callbacks` and cannot clear a successor visit.

Add and register this complete ownership test in `app_interaction_bindings_test.c`:

```c
static void test_old_destroy_cannot_release_successor_visit(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    wallpaper_controller_leave();

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    wallpaper_surface_t *const successor = wallpaper_view_surface();
    assert(successor != NULL);
    assert(wallpaper_controller_visit_active());
    wallpaper_controller_destroy();
    assert(wallpaper_controller_visit_active());
    assert(wallpaper_view_surface() == successor);

    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    wallpaper_controller_destroy();
    assert(!wallpaper_controller_visit_active());
    assert(wallpaper_view_surface() == NULL);
    assert(fake_lvgl_live_timer_count() == 0U);
    lv_obj_delete(second);
    lv_obj_delete(first);
}

test_old_destroy_cannot_release_successor_visit();
```

- [ ] **Step 9: Render the explicit failure states**

Define both helpers declared in Step 7. Build failure owns only the partially created face; catalog failure mutates only the active built visit through the normal render path:

```c
static void show_wallpaper_unavailable(lv_obj_t *face)
{
    if (face == NULL || !lv_obj_is_valid(face)) {
        return;
    }
    lv_obj_clean(face);
    lv_obj_t *const label = lv_label_create(face);
    if (label != NULL) {
        lv_label_set_text(label, "Wallpaper unavailable");
        lv_obj_center(label);
    }
}

static void show_catalog_unavailable(void)
{
    if (!wallpaper_controller_visit_active()) {
        return;
    }
    s_catalog_unavailable = true;
    render();
}
```

Clear `s_catalog_unavailable = false` when a new generation is initialized and again during idempotent leave cleanup. When native view construction fails, create the exact label `Wallpaper unavailable`. When retry exhaustion occurs, preserve the built page and override the normal empty/status chrome:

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

- [ ] **Step 10: Run focused GREEN**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_interaction_bindings_test_run wallpaper_root_test_run wallpaper_runtime_test_run wallpaper_surface_test_run home_navigation_test_run wallpaper_catalog_task_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/home-navigation-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/simulator-interaction-parity.test.ps1
```

Expected: all exit 0; one page named `wallpaper`; zero UI-side work before entry; attempt counts/times `1@0 ms`, `2@20 ms`, `3@40 ms`; first success stops retry; failure starts no radio/cache/player; leave has zero live timers and a later visit starts fresh.

- [ ] **Step 11: Commit Task 2**

```powershell
git add -- esp32/components/ui/apps/wallpaper/wallpaper_app.c esp32/components/ui/apps/wallpaper/wallpaper_app.h esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/components/ui/apps/wallpaper/wallpaper_controller.h esp32/components/ui/ui.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/wallpaper_root_test.c esp32/tests/host/fakes/fake_lvgl.c esp32/tests/host/fakes/include/lvgl.h esp32/tests/architecture/home-navigation-contract.test.ps1 esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/simulator-interaction-parity.test.ps1
git diff --cached --check
git commit -m "fix(ui): scope wallpaper to launcher visits"
```

Review gate: independent spec reviewer checks Goal lines 20-22, 53-75, 144-174, and Failure/Recovery lines 309-328. Quality reviewer checks timer generation, third-attempt exhaustion, failed-build cleanup, late callback rejection, command ordering, and destroy idempotence.

---

### Task 3: Collapse runtime/view/surface to one native LVGL presentation

**Files:**
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_app.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_app.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_surface.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_surface.c`
- Modify: `esp32/components/ui/pages/ui_global_settings_bridge.c`
- Modify: `esp32/components/ui/pages/ui_global_settings_bridge.h`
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
- Handoff: `wallpaper_app_state()` compatibility adapter and `wallpaper_root_test` target are removed; the bridge includes/calls only the active controller; no production compile/reference remains to `wallpaper_root`, `wallpaper_manage`, or `WALLPAPER_PRESENTATION_*`. Task 5 physically deletes the four unreferenced source/test/fake files and active-document text.

- [ ] **Step 1: Add the single-visit RED test before compatibility migration**

Keep `test_presentation_handoff_keeps_shared_cache_identity()`, `test_surface_attach_collision_is_fail_closed()`, and `test_logical_management_attachment_enforces_exclusive_owner()` and their `main()` calls through the compatibility checkpoint in Step 5. Add this final-API test now; Step 5 temporarily maps only this new function to the compatibility names, proves the old suite green, then deletes the three dual-presentation functions explicitly:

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

Append this call to `wallpaper_runtime_test.c::main()` while retaining the three compatibility cases until Step 5:

```c
test_single_visit_attach_move_and_detach();
```

- [ ] **Step 2: Add native invalidation/source-clear RED coverage**

Add one global invalidation observable to the existing LVGL fake and reset `s_invalidate_count = 0U;` in `fake_lvgl_reset()`:

```c
/* fakes/include/lvgl.h */
uint32_t fake_lvgl_invalidate_count(void);
void lv_obj_invalidate(lv_obj_t *object);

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

```

Delete `test_slide_commits_only_on_completion()` and its `main()` call. Add this complete test and register its call in the same position in `wallpaper_surface_test.c::main()`:

```c
static void test_native_sources_invalidate_and_clear_before_release(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    reset_and_build(&surface, &retired, &screen);
    const lv_image_dsc_t current = {.reserved = 1U};
    const lv_image_dsc_t incoming = {.reserved = 2U};
    const lv_image_dsc_t frame = {.reserved = 3U};
    const wallpaper_surface_render_t render = {
        .current = &current,
        .incoming = &incoming,
        .incoming_direction = 1,
    };
    assert(wallpaper_surface_render(&surface, &render));
    assert(fake_lvgl_image_source(surface.current_image) == &current);
    const uint32_t before = fake_lvgl_invalidate_count();
    assert(wallpaper_surface_set_frame(&surface, &frame, 1U, 7U));
    assert(fake_lvgl_invalidate_count() == before + 1U);
    wallpaper_surface_clear_sources(&surface);
    assert(fake_lvgl_image_source(surface.current_image) == NULL);
    assert(fake_lvgl_image_source(surface.incoming_image) == NULL);
    assert(fake_lvgl_image_source(surface.frame_image) == NULL);
    wallpaper_surface_destroy(&surface);
    assert(retired.count == 1U);
    lv_obj_delete(screen);
}

test_native_sources_invalidate_and_clear_before_release();
```

Publish source clearing in `wallpaper_surface.h` before the test is compiled:

```c
void wallpaper_surface_clear_sources(wallpaper_surface_t *surface);
```

At the same RED-test edit boundary, remove the obsolete slide callback fixture from `wallpaper_surface_test.c`: delete `#include "lv_lib_animation.h"`, `retire_log_t.slide_count`, `retire_log_t.slide_direction`, `slide_complete()`, `slide_x()`, and the local `lv_lib_anim_slide_swap()` stub. Replace the callback initializer in `reset_and_build()` with this complete native/frame-only fixture:

```c
typedef struct {
    unsigned count;
    uint8_t slot;
    uint32_t sequence;
} retire_log_t;

static void retire(uint8_t slot, uint32_t sequence, void *context)
{
    retire_log_t *log = context;
    ++log->count;
    log->slot = slot;
    log->sequence = sequence;
}

static void reset_and_build(
    wallpaper_surface_t *surface, retire_log_t *retired,
    lv_obj_t **screen)
{
    fake_lvgl_reset();
    *screen = lv_obj_create(NULL);
    assert(*screen != NULL);
    *surface = (wallpaper_surface_t){0};
    *retired = (retire_log_t){0};
    const wallpaper_surface_callbacks_t callbacks = {
        .frame_retired = retire,
        .context = retired,
    };
    assert(wallpaper_surface_build(surface, *screen, &callbacks));
}
```

- [ ] **Step 3: Adapt the frame-safety RED matrix**

Keep `test_frame_retires_only_from_its_owner_draw()` and `test_frame_owner_delete_retires_once()` unchanged. Replace the old destroy/timeout function with this complete source-clear/once assertion:

```c
static void test_frame_destroy_and_timeout_each_retire_once(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    const lv_image_dsc_t frame = {.reserved = 6U};

    reset_and_build(&surface, &retired, &screen);
    assert(wallpaper_surface_set_frame(&surface, &frame, 1U, 23U));
    wallpaper_surface_destroy(&surface);
    assert(retired.count == 1U);

    reset_and_build(&surface, &retired, &screen);
    assert(wallpaper_surface_set_frame(&surface, &frame, 0U, 24U));
    fake_lvgl_fire_timers();
    assert(retired.count == 1U);
    assert(fake_lvgl_image_source(surface.frame_image) == NULL);
    wallpaper_surface_destroy(&surface);
    assert(retired.count == 1U);
}

test_frame_retires_only_from_its_owner_draw();
test_frame_owner_delete_retires_once();
test_frame_destroy_and_timeout_each_retire_once();
```

Delete `test_obscured_cancels_animation_without_clearing_sources()` and its `main()` call before deleting `wallpaper_surface_slide()`. Replace it with this native-source case and register the new call in the same position:

```c
static void test_obscured_preserves_native_sources_and_resets_position(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    reset_and_build(&surface, &retired, &screen);
    const lv_image_dsc_t current = {.reserved = 7U};
    const lv_image_dsc_t incoming = {.reserved = 8U};
    const wallpaper_surface_render_t render = {
        .current = &current,
        .incoming = &incoming,
        .incoming_direction = -1,
    };
    assert(wallpaper_surface_render(&surface, &render));
    lv_obj_set_x(surface.current_image, -137);
    lv_obj_set_x(surface.incoming_image, 211);

    wallpaper_surface_set_obscured(&surface, true);
    assert(wallpaper_surface_obscured(&surface));
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(fake_lvgl_image_source(surface.current_image) == &current);
    assert(fake_lvgl_image_source(surface.incoming_image) == &incoming);
    assert(fake_lvgl_align_x(surface.current_image) == 0);
    assert(fake_lvgl_align_x(surface.incoming_image) ==
           -lv_display_get_horizontal_resolution(NULL));

    wallpaper_surface_set_obscured(&surface, false);
    assert(wallpaper_surface_render(&surface, &render));
    assert(fake_lvgl_image_source(surface.current_image) == &current);
    assert(fake_lvgl_image_source(surface.incoming_image) == &incoming);
    wallpaper_surface_destroy(&surface);
    lv_obj_delete(screen);
}

test_obscured_preserves_native_sources_and_resets_position();
```

In `wallpaper_runtime_test.c`, delete `test_attach_restores_callbacks_and_rejects_borrowed_surface()` and its runner call, then replace its callback log and attach-restore coverage rather than leaving slide-only fields behind:

```c
typedef struct {
    unsigned retired;
    uint8_t slot;
    uint32_t sequence;
} surface_callback_log_t;

static void original_frame_retired(
    uint8_t slot, uint32_t sequence, void *context)
{
    surface_callback_log_t *log = context;
    ++log->retired;
    log->slot = slot;
    log->sequence = sequence;
}

static void test_attach_restores_frame_callback_and_rejects_borrowed_surface(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {0};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    surface_callback_log_t original_log = {0};
    const wallpaper_surface_callbacks_t original = {
        .frame_retired = original_frame_retired,
        .context = &original_log,
    };
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(wallpaper_surface_build(&surface, screen, &original));
    assert(wallpaper_runtime_attach(&runtime, &surface));
    assert(surface.callbacks.context == &runtime);
    wallpaper_runtime_detach(&runtime);
    assert(surface.callbacks.frame_retired == original.frame_retired);
    assert(surface.callbacks.context == original.context);

    const lv_image_dsc_t frame = {.reserved = 73U};
    assert(wallpaper_surface_set_frame(&surface, &frame, 1U, 73U));
    assert(!wallpaper_runtime_attach(&runtime, &surface));
    assert(surface.callbacks.frame_retired == original.frame_retired);
    assert(surface.callbacks.context == original.context);
    assert(lv_obj_send_event(
               surface.frame_image, LV_EVENT_DRAW_POST, NULL) ==
           LV_RESULT_OK);
    assert(original_log.retired == 1U);
    assert(original_log.slot == 1U && original_log.sequence == 73U);
    assert(fake.release_frame_calls == 0U);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
    lv_obj_delete(screen);
}
```

Rename its runner call to `test_attach_restores_frame_callback_and_rejects_borrowed_surface();` and delete `original_slide_complete()`. In retained `test_obscured_move_has_no_business_side_effect()`, replace `assert(!runtime.slide_active);` with:

```c
assert(runtime.transaction_phase == WALLPAPER_TRANSACTION_IDLE);
assert(runtime.pending_item_id == 0U);
```

The complete functions and runner calls deleted in Step 5, including `test_busy_surface_rejects_before_business_post`, `test_obscure_mid_slide_settles_runtime`, and `test_detach_mid_slide_settles_runtime`, are the removal boundary for their `runtime.slide_active` and surface-slide assertions; do not copy those assertions into replacements.

After the old runtime Browse move and the two surface slide tests are gone, add this zero-call-site gate:

```powershell
$slideAudit = rg -n `
    '\b(slide_complete|slide_active|slide_visual_committed|slide_count|slide_direction|slides|wallpaper_surface_can_slide|wallpaper_surface_slide)\b|surface_slide_complete|original_slide_complete|test_obscured_cancels_animation_without_clearing_sources' `
    esp32/components/ui/apps/wallpaper `
    esp32/tests/host/wallpaper_runtime_test.c `
    esp32/tests/host/wallpaper_surface_test.c
if ($LASTEXITCODE -eq 0 -or $slideAudit) {
    throw "Retired surface slide API/test remains:`n$slideAudit"
}
if ($LASTEXITCODE -ne 1) {
    throw "rg slide audit failed with exit $LASTEXITCODE"
}
```

Keep the existing runtime functions for paced materialization, stale sequences, move/select/cancel ordering, 499/500 ms fences, failed neighbors, cover restoration, and timer failure in `wallpaper_runtime_test.c::main()`. All functions remain in the existing `wallpaper_surface_test_run` or `wallpaper_runtime_test_run` CMake targets listed in the RED command below.

- [ ] **Step 4: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_runtime_test_run wallpaper_surface_test_run app_interaction_bindings_test_run
```

Expected: compilation fails because the single-presentation attach/move/transition signatures and `wallpaper_surface_clear_sources()` do not exist; old tests still observe `WALLPAPER_PRESENTATION_BROWSE/MANAGEMENT`.

- [ ] **Step 5: Remove the presentation type and rename the sole transaction API**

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

Use this compile-safe migration sequence; do not delete or rename a public symbol before every surviving caller has crossed the temporary bridge:

1. Create a behavior-preserving compatibility checkpoint by renaming the existing attach/detach declarations, definitions, and calls—not wrapping them—and retaining their presentation argument and function bodies verbatim:

   ```c
   bool wallpaper_runtime_compat_attach(
       wallpaper_runtime_t *runtime,
       wallpaper_presentation_t presentation,
       wallpaper_surface_t *surface);
   void wallpaper_runtime_compat_detach(
       wallpaper_runtime_t *runtime,
       wallpaper_presentation_t presentation);
   ```

   Apply this exact mapping in `wallpaper_runtime.c`, `wallpaper_controller.c`, `wallpaper_root.c`, `wallpaper_runtime_test.c`, and `app_interaction_bindings_test.c`:

   | Old call | Compatibility-checkpoint call |
   |---|---|
   | `wallpaper_runtime_attach(r, WALLPAPER_PRESENTATION_BROWSE, s)` | `wallpaper_runtime_compat_attach(r, WALLPAPER_PRESENTATION_BROWSE, s)` |
   | `wallpaper_runtime_attach(r, WALLPAPER_PRESENTATION_MANAGEMENT, s)` | `wallpaper_runtime_compat_attach(r, WALLPAPER_PRESENTATION_MANAGEMENT, s)` |
   | `wallpaper_runtime_detach(r, WALLPAPER_PRESENTATION_BROWSE)` | `wallpaper_runtime_compat_detach(r, WALLPAPER_PRESENTATION_BROWSE)` |
   | `wallpaper_runtime_detach(r, WALLPAPER_PRESENTATION_MANAGEMENT)` | `wallpaper_runtime_compat_detach(r, WALLPAPER_PRESENTATION_MANAGEMENT)` |

   The invalid-enum attach in `test_logical_management_attachment_enforces_exclusive_owner()` is renamed to `wallpaper_runtime_compat_attach()` with `(wallpaper_presentation_t)99` unchanged. Do not map Browse to Management at this checkpoint.

   The Step 1 RED function `test_single_visit_attach_move_and_detach()` and Step 3 replacement `test_attach_restores_frame_callback_and_rejects_borrowed_surface()` already use the future signatures. Give both functions temporary checkpoint calls before building; every temporary call is converted back to the final name/signature in Steps 4-5:

   ```c
   assert(wallpaper_runtime_compat_attach(
       &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, &surface));
   wallpaper_runtime_state(&runtime, &message);
   fake_lvgl_fire_timers();
   wallpaper_runtime_neighbor_t neighbor = {0};
   assert(wallpaper_runtime_management_move(
       &runtime, 1, &neighbor));
   assert(wallpaper_runtime_management_transition(
       &runtime, neighbor.item_id, true));
   wallpaper_runtime_compat_detach(
       &runtime, WALLPAPER_PRESENTATION_MANAGEMENT);

   /* In test_attach_restores_frame_callback_and_rejects_borrowed_surface. */
   assert(wallpaper_runtime_compat_attach(
       &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, &surface));
   wallpaper_runtime_compat_detach(
       &runtime, WALLPAPER_PRESENTATION_MANAGEMENT);
   assert(!wallpaper_runtime_compat_attach(
       &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, &surface));
   ```

2. Build the unchanged presentation behavior before deleting either mode:

   ```powershell
   cmake --build esp32/.cache/host-tests/app-events --target wallpaper_runtime_test_run app_interaction_bindings_test_run
   ```

   Expected: both exit 0 with all Browse calls still attached as Browse and all Management calls still attached as Management. A failure means a rename missed a declaration/caller; do not begin the ABI collapse.

3. Delete the complete runtime functions and their exact `main()` calls for `test_presentation_handoff_keeps_shared_cache_identity()`, `test_surface_attach_collision_is_fail_closed()`, and `test_logical_management_attachment_enforces_exclusive_owner()`. Delete the complete obsolete surface-slide functions and runner calls `test_final_state_waits_for_slide_completion()`, `test_slide_completion_before_final_state_is_stable()`, `test_busy_surface_rejects_before_business_post()`, `test_obscure_mid_slide_settles_runtime()`, `test_detach_mid_slide_settles_runtime()`, and `test_completion_then_late_ack_does_not_snap_back()`. Steps 1-3 already add their single-visit transaction and native frame/source replacements.

4. Directly change the renamed old attach/detach function definitions into the final API. Do not leave a compatibility wrapper and do not have either final function call an old attach/detach symbol. Delete `runtime->presentation`; keep `runtime->surface` as the sole attachment owner and `runtime->replaced_surface_callbacks` solely for restoring the caller's frame callback:

   ```c
   bool wallpaper_runtime_attach(
       wallpaper_runtime_t *runtime, wallpaper_surface_t *surface)
   {
       if (runtime == NULL || !runtime->initialized || surface == NULL ||
           surface->root == NULL || surface->frame_borrowed ||
           runtime->surface != NULL) {
           return false;
       }
       if (runtime->state_reconcile_pending) {
           apply_state_now(runtime, &runtime->accepted_state);
       }
       retry_failed(runtime);
       update_fallback(runtime);
       runtime->surface = surface;
       runtime->replaced_surface_callbacks = surface->callbacks;
       surface->callbacks = (wallpaper_surface_callbacks_t){
           .frame_retired = surface_frame_retired,
           .context = runtime,
       };
       wallpaper_surface_set_obscured(surface, runtime->obscured);
       refresh_surface(runtime);
       return true;
   }

   void wallpaper_runtime_detach(wallpaper_runtime_t *runtime)
   {
       if (runtime == NULL || !runtime->initialized ||
           runtime->surface == NULL) {
           return;
       }
       if (runtime->state_reconcile_pending) {
           apply_state_now(runtime, &runtime->accepted_state);
       }
       if (runtime->fallback_retry_timer != NULL) {
           lv_timer_del(runtime->fallback_retry_timer);
           runtime->fallback_retry_timer = NULL;
       }
       runtime->management_visual_committed = false;
       if (runtime->pending_item_id != 0U &&
           runtime->state.carousel.selected_item_id ==
               runtime->pending_item_id) {
           clear_pending(runtime);
       }
       wallpaper_surface_retire_frame(runtime->surface);
       wallpaper_surface_set_obscured(runtime->surface, true);
       runtime->surface->callbacks =
           runtime->replaced_surface_callbacks;
       runtime->replaced_surface_callbacks =
           (wallpaper_surface_callbacks_t){0};
       runtime->surface = NULL;
   }
   ```

   This is a direct signature/body migration of `wallpaper_runtime_compat_attach/detach`: remove the presentation validation, logical `surface == NULL` attach, repeated Management attach, `presentation` assignment/branches, and `slide_complete` callback; retain initialized/surface/frame guards, state reconciliation, retry/fallback update, frame retirement, obscuring, callback restoration, pending settlement, and timer cancellation.

   The approved logical model is one page-scoped, built surface; `NULL` is never a valid final attachment. The repository-wide `rg -U 'wallpaper_runtime_attach\s*\([^;]{0,180}NULL\s*\)'` audit finds thirteen Management tests. `test_logical_management_attachment_enforces_exclusive_owner()` is deleted in item 3. Mechanically migrate the other twelve functions to a real fake-LVGL surface:

   ```text
   test_management_intent_and_ack_are_runtime_owned
   test_failed_management_cancel_retries_original_on_ack
   test_timeout_cancel_failure_survives_equal_state_until_retry
   test_cancel_waits_past_intermediate_target_final
   test_failed_fallback_select_fences_gesture_until_ack
   test_deferred_catalog_cancels_stale_fallback_retry
   test_management_detach_cancels_recreated_fallback_timer
   test_fallback_cannot_post_inside_active_transaction
   test_expired_active_ack_cannot_post_fallback_select
   test_fallback_retry_after_move_expiry_is_out_of_band
   test_management_detach_settles_committed_deferred_final
   test_runtime_snapshot_owns_failed_selection_fallback
   ```

   Add these complete test helpers beside the existing `build_surface()` helper:

   ```c
   typedef struct {
       wallpaper_surface_t surface;
       lv_obj_t *screen;
       bool attached;
   } runtime_surface_fixture_t;

   static void build_and_attach_runtime_surface(
       wallpaper_runtime_t *runtime,
       runtime_surface_fixture_t *fixture)
   {
       assert(runtime != NULL);
       assert(fixture != NULL);
       memset(fixture, 0, sizeof(*fixture));
       build_surface(&fixture->surface, &fixture->screen);
       assert(wallpaper_runtime_attach(
           runtime, &fixture->surface));
       fixture->attached = true;
   }

   static void detach_and_destroy_runtime_surface(
       wallpaper_runtime_t *runtime,
       runtime_surface_fixture_t *fixture)
   {
       assert(runtime != NULL);
       assert(fixture != NULL);
       if (fixture->attached) {
           wallpaper_runtime_detach(runtime);
           fixture->attached = false;
       }
       wallpaper_surface_destroy(&fixture->surface);
       lv_obj_delete(fixture->screen);
       fixture->screen = NULL;
   }
   ```

   In each of the twelve named functions, replace the old `attach(...MANAGEMENT, NULL)` with:

   ```c
   runtime_surface_fixture_t fixture = {0};
   build_and_attach_runtime_surface(&runtime, &fixture);
   ```

   Call `detach_and_destroy_runtime_surface(&runtime, &fixture);` at the old detach point, or immediately before `wallpaper_runtime_deinit(&runtime)` when the old test relied on deinit. No function may destroy its screen before detach. Add this mechanical post-migration audit to `launcher-wallpaper-layering.test.ps1`:

   The same repository audit finds two production `NULL` attaches in the pre-Task-2 `wallpaper_controller_build()` and `wallpaper_controller_enter()`. Task 2 Step 7 already replaces build with `attach(..., wallpaper_view_surface())` after successful view construction and makes enter activation-only. In Task 3, rename that surviving build call to the final two-argument attach; do not add an attach back to enter.

   ```powershell
   $runtimeTest = Get-Content -Raw `
       (Join-Path $projectRoot 'tests/host/wallpaper_runtime_test.c')
   $runtimeProduction = @(
       (Read-UiFile 'apps/wallpaper/wallpaper_runtime.c'),
       (Read-UiFile 'apps/wallpaper/wallpaper_controller.c')
   ) -join "`n"
   if ([regex]::IsMatch(
           $runtimeTest + "`n" + $runtimeProduction,
           'wallpaper_runtime_attach\s*\([^;]{0,180}NULL\s*\)')) {
       throw 'Final Wallpaper runtime/controller retains a logical NULL attach'
   }
   if ([regex]::Matches(
           $runtimeTest,
           '\bbuild_and_attach_runtime_surface\s*\(').Count -ne 13) {
       throw 'Twelve NULL-attach tests plus helper definition were not migrated'
   }
   ```

5. Move the body of `wallpaper_runtime_management_move()` directly to the final three-argument `wallpaper_runtime_move()`, and the body of `wallpaper_runtime_management_transition()` directly to `wallpaper_runtime_transition()`. Delete the old two-argument Browse move body. Migrate every surviving management caller by name substitution. Change the still-compiled root attach/detach calls to the final two-argument/one-argument functions and change its old two-argument move to this temporary helper; Step 8 removes the root and helper together:

   ```c
   bool wallpaper_runtime_single_step(
       wallpaper_runtime_t *runtime, int8_t direction)
   {
       wallpaper_runtime_neighbor_t neighbor = {0};
       if (!wallpaper_runtime_move(
               runtime, direction, &neighbor)) {
           return false;
       }
       return wallpaper_runtime_transition(
           runtime, neighbor.item_id, true);
   }
   ```

   Declare `bool wallpaper_runtime_single_step(wallpaper_runtime_t *, int8_t);` in `wallpaper_runtime.h` until Step 8. In `wallpaper_runtime_test.c`, replace every surviving two-argument `wallpaper_runtime_move(&runtime, direction)` with this final-API test helper. The nine presentation/slide-only functions deleted in Step 3 have no replacement call; every other old move therefore compiles against the three-argument API:

   ```c
   static bool runtime_move_and_commit(
       wallpaper_runtime_t *runtime, int8_t direction)
   {
       wallpaper_runtime_neighbor_t neighbor = {0};
       if (!wallpaper_runtime_move(
               runtime, direction, &neighbor)) {
           return false;
       }
       return wallpaper_runtime_transition(
           runtime, neighbor.item_id, true);
   }
   ```

   Add this final no-legacy audit to `launcher-wallpaper-layering.test.ps1`:

   ```powershell
   $runtimeConsumers = @(
       (Read-UiFile 'apps/wallpaper/wallpaper_runtime.h'),
       (Read-UiFile 'apps/wallpaper/wallpaper_runtime.c'),
       (Read-UiFile 'apps/wallpaper/wallpaper_controller.c'),
       (Get-Content -Raw (Join-Path $projectRoot 'tests/host/wallpaper_runtime_test.c')),
       (Get-Content -Raw (Join-Path $projectRoot 'tests/host/app_interaction_bindings_test.c'))
   ) -join "`n"
   foreach ($retired in @(
       'WALLPAPER_PRESENTATION_',
       'wallpaper_runtime_compat_',
       'wallpaper_runtime_management_move',
       'wallpaper_runtime_management_transition'
   )) {
       if ($runtimeConsumers.Contains($retired)) {
           throw "Retired Wallpaper presentation API remains: $retired"
       }
   }
   if ([regex]::IsMatch(
           $runtimeConsumers,
           'wallpaper_runtime_attach\s*\([^;]*WALLPAPER_PRESENTATION_')) {
       throw 'Wallpaper attach still receives a presentation argument'
   }
   if ([regex]::IsMatch(
           $runtimeConsumers,
           'wallpaper_runtime_move\s*\(\s*&?[A-Za-z_][A-Za-z0-9_]*\s*,\s*-?[A-Za-z0-9_]+\s*\)')) {
       throw 'Two-argument Wallpaper runtime move remains'
   }
   ```

This order keeps `wallpaper_runtime_test_run`, `app_interaction_bindings_test_run`, and the firmware `ui` component compilable at every ABI boundary rather than relying on a simultaneous unreviewable rename.

- [ ] **Step 6: Reduce the surface to native binding and frame ownership**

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

- [ ] **Step 7: Adapt the sole controller/view to the new interfaces**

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

- [ ] **Step 8: Remove the root from compiled topology**

First make `ui_global_settings_bridge.c` independent of the root, while `wallpaper_controller.c` is still linked:

```c
#include "ui_global_settings_bridge.h"

#include "wallpaper_controller.h"

static void settings_obscured_changed(bool obscured, void *context)
{
    (void)context;
    if (wallpaper_controller_visit_active()) {
        wallpaper_controller_set_settings_obscured(obscured);
    }
}

static const ui_global_settings_sheet_callbacks_t s_callbacks = {
    .obscured_changed = settings_obscured_changed,
    .context = NULL,
};

const ui_global_settings_sheet_callbacks_t *
ui_global_settings_bridge_callbacks(void)
{
    return &s_callbacks;
}
```

Then delete `wallpaper_app_state()` from `wallpaper_app.c/.h`, remove `apps/wallpaper/wallpaper_root.c` from `esp32/components/ui/CMakeLists.txt`, remove the complete `wallpaper_root_test` executable/custom target from host CMake, and remove `wallpaper_root.c` plus `fakes/fake_wallpaper_surface.c` from `app_interaction_bindings_test`. Remove `#include "wallpaper_root.h"`; Task 2 already deleted every root/direct-Browse function and runner call from that test, so Task 3 changes only its source list/include. In the same edit, delete the now-unreferenced `wallpaper_runtime_single_step()` declaration and definition. Do not physically delete the four now-unreferenced files until Task 5.

Before running tests, prove the link boundary is complete:

```powershell
$bridge = Get-Content -Raw esp32/components/ui/pages/ui_global_settings_bridge.c
$uiCmake = Get-Content -Raw esp32/components/ui/CMakeLists.txt
$hostCmake = Get-Content -Raw esp32/tests/host/CMakeLists.txt
if ($bridge -match 'wallpaper_root' -or
    $uiCmake -match 'wallpaper_root\.c' -or
    $hostCmake -match 'wallpaper_root_test|wallpaper_root\.c|fake_wallpaper_surface') {
    throw 'Task 3 root/bridge compiled dependency remains'
}
```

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

- [ ] **Step 9: Run focused and architecture GREEN**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_runtime_test_run wallpaper_surface_test_run app_interaction_bindings_test_run wallpaper_animation_player_test_run home_navigation_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/component-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/display-performance.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/home-navigation-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/project-structure.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/simulator-interaction-parity.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-value-contract.test.ps1
Push-Location esp32
try {
    powershell.exe -NoProfile -ExecutionPolicy Bypass `
        -File tools/build.ps1 -Board eebadge_v1
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} finally {
    Pop-Location
}
```

Expected: all exit 0; `app_interaction_bindings_test` and the V1 firmware both link with the controller-only bridge and no root object; one active cache/surface/player; no dual mode; three native images; static/slide/frame refresh uses LVGL; all frame tokens retire exactly once after visual source clearing.

- [ ] **Step 10: Commit Task 3**

```powershell
git add -- esp32/components/ui/apps/wallpaper/wallpaper_app.c esp32/components/ui/apps/wallpaper/wallpaper_app.h esp32/components/ui/apps/wallpaper/wallpaper_runtime.h esp32/components/ui/apps/wallpaper/wallpaper_runtime.c esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/components/ui/apps/wallpaper/wallpaper_view.h esp32/components/ui/apps/wallpaper/wallpaper_view.c esp32/components/ui/apps/wallpaper/wallpaper_surface.h esp32/components/ui/apps/wallpaper/wallpaper_surface.c esp32/components/ui/pages/ui_global_settings_bridge.c esp32/components/ui/pages/ui_global_settings_bridge.h esp32/components/ui/CMakeLists.txt esp32/tests/host/CMakeLists.txt esp32/tests/host/wallpaper_runtime_test.c esp32/tests/host/wallpaper_surface_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/fakes/fake_lvgl.c esp32/tests/host/fakes/include/lvgl.h esp32/tests/architecture/component-layering.test.ps1 esp32/tests/architecture/display-performance.test.ps1 esp32/tests/architecture/home-navigation-contract.test.ps1 esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/project-structure.test.ps1 esp32/tests/architecture/simulator-interaction-parity.test.ps1 esp32/tests/architecture/wallpaper-value-contract.test.ps1
git diff --cached --check
git commit -m "refactor(ui): unify wallpaper native presentation"
```

Review gate: independent spec reviewer checks native refresh lines 77-102, one-controller/runtime lines 144-188, teardown lines 282-305, and failure lines 329-337. Quality reviewer audits source lifetime, callback replacement removal, one-shot token retirement, timer cancellation, and the absence of a hidden second view/cache.

---

### Task 4: Enforce global top Settings and non-top Wallpaper delete ownership

**Files:**
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/components/ui/pages/ui_global_settings_sheet.c`
- Modify: `esp32/components/ui/pages/ui_global_settings_bridge.c`
- Modify: `esp32/components/ui/pages/ui_global_settings_bridge.h`
- Modify: `esp32/components/ui/pages/ui_wallpaper_rebind_modal.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/host/gesture_arena_test.c`
- Modify: `esp32/tests/host/global_settings_sheet_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/wallpaper_rebind_modal_test.c`
- Modify: `esp32/tests/architecture/home-navigation-contract.test.ps1`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`

**Interfaces:**
- Consumes: Task 3 `wallpaper_controller_visit_active()`, single runtime/view, global sheet callbacks, modal-block API, `ui_metrics_top_edge()`, shared 12-pixel threshold.
- Produces: explicit Wallpaper origin owner `{NONE, RESERVED_TOP, LOCAL}`; `wallpaper_view_cancel_input()`, `bool wallpaper_controller_prepare_modal_preemption()`, and `bool ui_global_settings_bridge_prepare_wallpaper_modal()` settle-before-show chain; active-only controller obscuration guard; global restoration matrix for `launcher`, `wallpaper`, `weather`, `pomodoro`, and `codex_usage`. Task 3 already made the bridge root-free and active-controller-only.

- [ ] **Step 1: Add the global top-edge boundary RED test**

Add this complete sensor case to `global_settings_sheet_test.c` using its existing fixture and pointer helper:

```c
static void test_top_edge_minus_one_owns_settings(void)
{
    reset_fixture();
    assert(ui_global_settings_sheet_init(&s_callbacks));
    lv_obj_t *const sensor = ui_global_settings_sheet_sensor();
    const int32_t top_edge = ui_metrics_top_edge();
    send_pointer(sensor, LV_EVENT_PRESSED, 180, top_edge - 1);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, top_edge - 1 + 12);
    assert(ui_global_settings_sheet_visible());
    ui_global_settings_sheet_deinit();
}

test_top_edge_minus_one_owns_settings();
```

- [ ] **Step 2: Add local boundary/equality RED tests**

In `app_interaction_bindings_test.c`, add the metrics declaration used by the boundary test, then build and enter one Wallpaper visit with `wallpaper_carousel_message()`, finish its cache warm, and use the existing local pointer helpers:

```c
#include "ui_metrics.h"
```

```c
static void test_wallpaper_non_top_down_owns_delete(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(100U, 0U, 3U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    assert(surface != NULL);
    const int32_t top_edge = ui_metrics_top_edge();

    reset_command_counts();
    wallpaper_press(surface->root, 180, top_edge);
    wallpaper_move(surface->root, 180, top_edge + 72);
    assert(!ui_global_settings_sheet_visible());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    wallpaper_release(surface->root, 180, top_edge + 72);
    fake_lvgl_finish_animations();

    reset_command_counts();
    wallpaper_press(surface->root, 180, 150);
    wallpaper_move(surface->root, 192, 162);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_NEXT_PAGE] +
           s_command_counts[APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 1U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

test_wallpaper_non_top_down_owns_delete();
```

Add `#include "ui_wallpaper_rebind_modal.h"` and these two real integration cases to `app_interaction_bindings_test.c`; register them immediately after the non-top test. They begin from business-admitted states, so a local-only clear cannot make them pass:

```c
static size_t wallpaper_delete_carousel_command_count(void)
{
    return s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] +
           s_command_counts[APP_UI_CMD_WALLPAPER_NEXT_PAGE] +
           s_command_counts[APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] +
           s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_REVEAL] +
           s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_ARM] +
           s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE] +
           s_command_counts[APP_UI_CMD_WALLPAPER_DELETE];
}

static app_ui_msg_t armed_rebind_state(app_ui_msg_t state, uint32_t sequence)
{
    state.sequence = sequence;
    state.payload.wallpaper.rebind_state =
        APP_UI_WALLPAPER_REBIND_ARMED;
    state.payload.wallpaper.rebind_seconds_remaining = 30U;
    (void)snprintf(
        state.payload.wallpaper.passkey_text,
        sizeof(state.payload.wallpaper.passkey_text), "%s", "123456");
    return state;
}

static void test_rebind_modal_settles_admitted_horizontal_move(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(100U, 0U, 3U);
    state.sequence = 600U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 200, 200);
    wallpaper_move(surface->root, 120, 200);
    assert(wallpaper_view_interaction_active());
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_MOVE_PENDING);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);

    app_ui_msg_t modal = armed_rebind_state(state, 601U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!wallpaper_view_interaction_active());
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_CANCEL_POSTED);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    const size_t after_cancel = wallpaper_delete_carousel_command_count();

    wallpaper_release(surface->root, 120, 200);
    fake_lvgl_finish_animations();
    assert(wallpaper_delete_carousel_command_count() == after_cancel);
    app_ui_msg_t settled = armed_rebind_state(state, 602U);
    settled.payload.wallpaper.carousel.transition_active = 0U;
    wallpaper_controller_state(&settled);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    assert(!wallpaper_view_interaction_active());
    ui_wallpaper_rebind_modal_state(&settled);
    assert(ui_wallpaper_rebind_modal_visible());

    const size_t before_late = wallpaper_delete_carousel_command_count();
    app_ui_msg_t late = settled;
    late.sequence = 601U;
    late.payload.wallpaper.carousel.transition_active = 1U;
    wallpaper_controller_state(&late);
    wallpaper_release(surface->root, 120, 200);
    assert(wallpaper_delete_carousel_command_count() == before_late);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    ui_wallpaper_rebind_modal_reset();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_rebind_modal_closes_admitted_delete_reveal(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(200U, 0U, 3U);
    state.sequence = 700U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 180, 150);
    wallpaper_move(surface->root, 180, 222);
    assert(wallpaper_view_delete_revealed());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);

    app_ui_msg_t modal = armed_rebind_state(state, 701U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!wallpaper_view_interaction_active());
    assert(!wallpaper_view_delete_revealed());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
    const size_t after_close = wallpaper_delete_carousel_command_count();
    wallpaper_release(surface->root, 180, 222);
    assert(wallpaper_delete_carousel_command_count() == after_close);

    app_ui_msg_t closed = armed_rebind_state(state, 702U);
    closed.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_CLOSED;
    wallpaper_controller_state(&closed);
    ui_wallpaper_rebind_modal_state(&closed);
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!wallpaper_view_interaction_active());
    assert(!wallpaper_view_delete_revealed());
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);

    const size_t before_late = wallpaper_delete_carousel_command_count();
    app_ui_msg_t late = closed;
    late.sequence = 701U;
    late.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    wallpaper_controller_state(&late);
    wallpaper_release(surface->root, 180, 222);
    assert(wallpaper_delete_carousel_command_count() == before_late);
    ui_wallpaper_rebind_modal_reset();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

test_rebind_modal_settles_admitted_horizontal_move();
test_rebind_modal_closes_admitted_delete_reveal();
```

Add `ui_wallpaper_rebind_modal.c` to `app_interaction_bindings_test` in `esp32/tests/host/CMakeLists.txt`. In `wallpaper_rebind_modal_test.c`, add a focused bridge fake and assert exactly one preemption for each accepted visible state before the modal exists:

```c
static uint32_t s_wallpaper_preemptions;
static bool s_wallpaper_preemption_ready;

bool ui_global_settings_bridge_prepare_wallpaper_modal(void)
{
    ++s_wallpaper_preemptions;
    return s_wallpaper_preemption_ready;
}

/* At fixture reset. */
s_wallpaper_preemptions = 0U;
s_wallpaper_preemption_ready = false;

/* First accepted visible state waits; no overlay exists. */
assert(s_wallpaper_preemptions == 1U);
assert(!ui_wallpaper_rebind_modal_visible());

/* A later accepted visible state retries after business settlement. */
s_wallpaper_preemption_ready = true;
app_ui_msg_t newer_visible_state = state;
newer_visible_state.sequence = state.sequence + 1U;
ui_wallpaper_rebind_modal_state(&newer_visible_state);
assert(s_wallpaper_preemptions == 2U);
assert(ui_wallpaper_rebind_modal_visible());

/* Once visible, unrelated/stale/invalid/terminal states never re-preempt. */
assert(s_wallpaper_preemptions == 2U);
```

Keep the already executable `gesture_arena_test.c` functions `test_threshold_tie_and_one_time_axis_lock()`, `test_priority_edges_and_suppression()`, and `test_modal_current_capture_and_cancel_cleanup()` in its existing `main()`; they cover 11/12 pixels, equality, reversal, lost/reset/cancel, transition, and modal precedence. Add this mutation-sensitive reservation contract to `launcher-wallpaper-layering.test.ps1` so RED observes the currently missing private origin state rather than already-working gestures:

```powershell
$wallpaperView = Read-UiFile 'apps/wallpaper/wallpaper_view.c'

function Assert-WallpaperOriginBehavior {
    param([Parameter(Mandatory = $true)][string]$Text)
    $pressed = [regex]::Match(
        $Text,
        '(?s)if\s*\(\s*code\s*==\s*LV_EVENT_PRESSED\s*\).*?(?=const\s+bool\s+cancel_event)').Value
    $pressing = [regex]::Match(
        $Text,
        '(?s)if\s*\(\s*code\s*==\s*LV_EVENT_PRESSING\s*\).*?(?=if\s*\(\s*code\s*==\s*LV_EVENT_RELEASED)').Value
    $released = [regex]::Match(
        $Text,
        '(?s)if\s*\(\s*code\s*==\s*LV_EVENT_RELEASED\s*\).*?(?=if\s*\(\s*cancel_event\s*\))').Value
    $cancelBlocks = [regex]::Matches(
        $Text, '(?s)if\s*\(\s*cancel_event\s*\).*?\r?\n\s*}')
    $cancelled = if ($cancelBlocks.Count -eq 0) {
        ''
    } else {
        $cancelBlocks[$cancelBlocks.Count - 1].Value
    }
    $classifier = [regex]::Match(
        $Text,
        '(?s)static\s+void\s+reserve_origin_owner\s*\(int32_t\s+origin_y\).*?\r?\n}').Value
    if (-not $pressed.Contains('reserve_origin_owner(point.y);')) {
        throw 'PRESSED does not classify the immutable origin owner'
    }
    if ($classifier -notmatch
        'origin_y\s*>=\s*0\s*&&\s*origin_y\s*<\s*ui_metrics_top_edge\s*\(\)' -or
        -not $classifier.Contains('WALLPAPER_ORIGIN_RESERVED_TOP') -or
        -not $classifier.Contains('WALLPAPER_ORIGIN_LOCAL')) {
        throw 'Origin classifier does not reserve only y below top edge'
    }
    if ($pressing -match 'reserve_origin_owner|s_origin_owner\s*=') {
        throw 'PRESSING reclassifies the immutable origin owner'
    }
    if (-not $released.Contains('clear_origin_owner();')) {
        throw 'RELEASED does not clear the origin owner'
    }
    foreach ($cancelCode in @(
        'LV_EVENT_PRESS_LOST', 'LV_EVENT_INDEV_RESET', 'LV_EVENT_CANCEL')) {
        if (-not $Text.Contains("code == $cancelCode")) {
            throw "Cancel classification missing: $cancelCode"
        }
    }
    if (-not $cancelled.Contains('clear_origin_owner();')) {
        throw 'Cancel path does not clear the origin owner'
    }
}

Assert-WallpaperOriginBehavior -Text $wallpaperView
$behaviorMutations = @(
    $wallpaperView.Replace(
        'reserve_origin_owner(point.y);',
        's_origin_owner = WALLPAPER_ORIGIN_LOCAL;'),
    $wallpaperView.Replace(
        'origin_y < ui_metrics_top_edge()',
        'origin_y >= ui_metrics_top_edge()'),
    $wallpaperView.Replace(
        'if (code == LV_EVENT_PRESSING) {',
        "if (code == LV_EVENT_PRESSING) {`n        s_origin_owner = WALLPAPER_ORIGIN_LOCAL;"),
    $wallpaperView.Replace('clear_origin_owner();', '')
)
foreach ($mutated in $behaviorMutations) {
    $rejected = $false
    try {
        Assert-WallpaperOriginBehavior -Text $mutated
    } catch {
        $rejected = $true
    }
    if (-not $rejected) {
        throw 'Wallpaper origin behavior mutation escaped the gate'
    }
}
```

These functions remain in the existing `gesture_arena_test_run`, `global_settings_sheet_test_run`, `app_interaction_bindings_test_run`, and `wallpaper_rebind_modal_test_run` targets; no new CMake target is created.

- [ ] **Step 3: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target gesture_arena_test_run global_settings_sheet_test_run app_interaction_bindings_test_run wallpaper_rebind_modal_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
```

Expected: `app_interaction_bindings_test_run`/`wallpaper_rebind_modal_test_run` fail to link because the modal-preemption bridge/controller/view APIs do not exist; the other existing host targets pass. The architecture gate fails with `PRESSED does not classify the immutable origin owner` because the current `if (code == LV_EVENT_PRESSED)` branch has only an inline top-edge guard and no immutable owner reservation. After GREEN, each classifier, PRESSING-reassignment, and cleanup mutation is rejected.

- [ ] **Step 4: Guard late Settings callbacks in the active controller**

Assert the Task 3 bridge contains `wallpaper_controller_visit_active()` and no `wallpaper_root` token. Then make the controller itself reject a late callback after leave:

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

Publish and implement the real modal-preemption chain; it is not a test-only callback. Add controller-owned delete-close settlement state next to the visit generation and clear both fields in build failure, enter initialization, leave, and destroy:

```c
/* wallpaper_controller.h */
bool wallpaper_controller_prepare_modal_preemption(void);

/* wallpaper_controller.c */
static bool s_modal_delete_close_pending;
static uint32_t s_modal_delete_close_started_sequence;

static bool modal_business_idle(void)
{
    return s_runtime.transaction_phase == WALLPAPER_TRANSACTION_IDLE &&
           !s_modal_delete_close_pending &&
           s_state.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED;
}

bool wallpaper_controller_prepare_modal_preemption(void)
{
    if (!wallpaper_controller_visit_active()) {
        return true;
    }

    const bool local_delete = wallpaper_view_delete_revealed();
    const uint32_t cancel_item_id = effective_selected_item_id();
    const wallpaper_transaction_phase_t phase =
        s_runtime.transaction_phase;
    wallpaper_view_cancel_input();

    if ((phase == WALLPAPER_TRANSACTION_MOVE_PENDING ||
         phase == WALLPAPER_TRANSACTION_ACKNOWLEDGED) &&
        cancel_item_id != 0U) {
        (void)wallpaper_runtime_transition(
            &s_runtime, cancel_item_id, false);
    }
    if ((local_delete ||
         s_state.delete_state != APP_UI_WALLPAPER_DELETE_CLOSED) &&
        !s_modal_delete_close_pending && delete_close(NULL)) {
        s_modal_delete_close_pending = true;
        s_modal_delete_close_started_sequence = s_state_sequence;
    }

    return modal_business_idle() &&
           !wallpaper_view_interaction_active() &&
           !wallpaper_view_delete_revealed();
}

/* ui_global_settings_bridge.h */
bool ui_global_settings_bridge_prepare_wallpaper_modal(void);

/* ui_global_settings_bridge.c */
bool ui_global_settings_bridge_prepare_wallpaper_modal(void)
{
    return !wallpaper_controller_visit_active() ||
           wallpaper_controller_prepare_modal_preemption();
}
```

After `wallpaper_runtime_state()` accepts a controller state, clear the delete barrier only from a strictly newer authoritative CLOSED state; an equal or older reveal acknowledgement cannot settle it:

```c
if (s_modal_delete_close_pending &&
    state_sequence_after(
        message->sequence,
        s_modal_delete_close_started_sequence) &&
    message->payload.wallpaper.delete_state ==
        APP_UI_WALLPAPER_DELETE_CLOSED) {
    s_modal_delete_close_pending = false;
    s_modal_delete_close_started_sequence = 0U;
}
```

`WALLPAPER_TRANSACTION_CANCEL_PENDING/CANCEL_POSTED` is owned by the runtime and clears only through its existing typed select/cancel acknowledgement path. A committed `SELECT_POSTED` transaction is not reversed: the prepare function returns false until its authoritative state makes the runtime idle. Thus repeated visible states are idempotent: they do not repost an existing runtime cancellation or delete close.

In `ui_wallpaper_rebind_modal.c`, include `ui_global_settings_bridge.h`. On an accepted visible state, block Settings, request settlement only while the overlay does not exist, and construct/foreground it only after both business and view report idle:

```c
ui_global_settings_sheet_set_modal_blocked(true);
if (!valid(s_overlay) &&
    !ui_global_settings_bridge_prepare_wallpaper_modal()) {
    return;
}
if (!create_modal()) {
    ui_global_settings_sheet_set_modal_blocked(false);
    return;
}
```

The normal `ui.c` ordering remains controller state first and modal state second. Therefore the newer cancel/CLOSED acknowledgement that makes business idle also retries modal creation in the same message dispatch. Invalid, stale, terminal, and reset paths do not call the preemption bridge. Allocation failure occurs only after settlement, leaves input cancelled, and releases the Settings modal block.

- [ ] **Step 5: Make Wallpaper origin ownership explicit and immutable**

Add the assertion declaration and this private state to `wallpaper_view.c`:

```c
#include <assert.h>

typedef enum {
    WALLPAPER_ORIGIN_NONE = 0,
    WALLPAPER_ORIGIN_RESERVED_TOP,
    WALLPAPER_ORIGIN_LOCAL,
} wallpaper_origin_owner_t;

static wallpaper_origin_owner_t s_origin_owner;

static void reserve_origin_owner(int32_t origin_y)
{
    assert(s_origin_owner == WALLPAPER_ORIGIN_NONE);
    s_origin_owner =
        origin_y >= 0 && origin_y < ui_metrics_top_edge()
            ? WALLPAPER_ORIGIN_RESERVED_TOP
            : WALLPAPER_ORIGIN_LOCAL;
}

static void clear_origin_owner(void)
{
    s_origin_owner = WALLPAPER_ORIGIN_NONE;
}
```

Publish `void wallpaper_view_cancel_input(void);` in `wallpaper_view.h` and implement it in `wallpaper_view.c` without invoking swipe, transition, delete-reveal, delete-close, or delete callbacks:

```c
void wallpaper_view_cancel_input(void)
{
    if (s_origin_owner != WALLPAPER_ORIGIN_LOCAL &&
        !s_pressed && !s_interaction_active) {
        clear_origin_owner();
        return;
    }
    delete_ack_timer();
    delete_reveal_ack_timer();
    delete_close_retry_timer();
    cancel_animations();
    cancel_hold();
    s_pressed = false;
    s_interaction_active = false;
    s_consume_trailing_click = true;
    s_navigation_requested = false;
    s_navigation_accepted = false;
    s_delete_reveal_requested = false;
    s_release_pending = false;
    s_release_wants_commit = false;
    s_settling = false;
    s_vertical_settling = false;
    s_settle_commits = false;
    s_settle_select_current = false;
    s_reveal_intent = WALLPAPER_REVEAL_INTENT_IDLE;
    s_reveal_latched = false;
    clear_horizontal_neighbor();
    if (valid(s_current_image)) {
        lv_obj_set_pos(s_current_image, 0, 0);
    }
    s_current_y = 0;
    memset(&s_drag, 0, sizeof(s_drag));
    clear_origin_owner();
}
```

`wallpaper_view_cancel_input()` itself emits no Wallpaper select/next/previous/delete callback. The controller separately emits exactly the typed settlement required by already-admitted business state: one select/cancel for `MOVE_PENDING`, or one delete-close for an admitted reveal. Because local pressed/owner state is cleared before either settlement waits for acknowledgement, a trailing release sent to the old surface is inert and emits no additional command.

On `LV_EVENT_PRESSED`, classify once before any hold/delete/carousel mutation:

```c
reserve_origin_owner(point.y);
if (s_origin_owner == WALLPAPER_ORIGIN_RESERVED_TOP) {
    s_pressed = false;
    s_interaction_active = false;
    s_consume_trailing_click = true;
    lv_indev_wait_release(lv_indev_active());
    return;
}
```

Keep `input_event_cb()` in its existing `if (code == ...)` form. Only `WALLPAPER_ORIGIN_LOCAL` may enter `wallpaper_view_drag_begin/update`, hold, horizontal move, or vertical delete. The `if (code == LV_EVENT_PRESSING)` block reads `s_origin_owner` but contains neither an assignment to it nor a call to `reserve_origin_owner()`. The `if (code == LV_EVENT_RELEASED)` block calls `clear_origin_owner()` before returning. The final `if (cancel_event)` block—where `cancel_event` remains the OR of `LV_EVENT_PRESS_LOST`, `LV_EVENT_INDEV_RESET`, and `LV_EVENT_CANCEL`—also calls it before any early return. Reset and view stop call the same helper. No terminal path redispatches the press.

- [ ] **Step 6: Preserve global capture and modal precedence**

Keep the Sheet sensor on `lv_layer_top()`, height `ui_metrics_top_edge()`, and axis lock `GESTURE_ROUTER_DIRECTION_LOCK_PX`. Confirm the code computes:

```c
const bool horizontal = abs(dx) >= abs(dy);
if (horizontal) {
    s_axis_cancelled = true;
} else if (dy >= GESTURE_ROUTER_DIRECTION_LOCK_PX) {
    begin_sheet_drag(s_press_origin.y);
}
```

`ui_wallpaper_rebind_modal_state()` calls `ui_global_settings_sheet_set_modal_blocked(true)` before settlement/construction and calls `false` on invalid/terminal/reset/allocation-failure paths. The overlay remains absent while a runtime cancellation or delete-close is pending; it appears only after Sheet is settled and controller business plus view input are idle. No trailing press is replayed.

- [ ] **Step 7: Prove in-place restoration and animation pause/resume**

Replace the existing six-page probe block and `test_explicit_lifecycle_preserves_every_covered_page()` in `global_settings_sheet_test.c` with this complete five-page enum, page/app registry, state-type, and lifecycle mapping. Launcher is the only page without an app ID/state type because it is the resident registry owner; every other row has exactly one descriptor and routed state type.

```c
typedef struct {
    uint32_t build_count;
    uint32_t destroy_count;
    uint32_t activate_count;
    uint32_t deactivate_count;
    uint32_t state_value;
    lv_obj_t *screen;
} covered_page_probe_t;

typedef enum {
    COVERED_LAUNCHER = 0,
    COVERED_WALLPAPER,
    COVERED_WEATHER,
    COVERED_POMODORO,
    COVERED_CODEX_USAGE,
    COVERED_PAGE_COUNT,
} covered_page_index_t;

static covered_page_probe_t s_page_probes[COVERED_PAGE_COUNT];

#define DEFINE_PROBE_PAGE(symbol, page_index, page_name)                 \
    static void symbol##_build(lv_obj_t *screen)                         \
    {                                                                    \
        ++s_page_probes[page_index].build_count;                         \
        s_page_probes[page_index].screen = screen;                       \
    }                                                                    \
    static void symbol##_destroy(void)                                   \
    {                                                                    \
        ++s_page_probes[page_index].destroy_count;                       \
        s_page_probes[page_index].screen = NULL;                         \
    }                                                                    \
    static const lv_lib_pm_page_t symbol = {                             \
        .name = page_name,                                               \
        .build = symbol##_build,                                         \
        .destroy = symbol##_destroy,                                     \
    }

DEFINE_PROBE_PAGE(s_launcher_page, COVERED_LAUNCHER, "launcher");
DEFINE_PROBE_PAGE(s_wallpaper_page, COVERED_WALLPAPER, "wallpaper");
DEFINE_PROBE_PAGE(s_weather_page, COVERED_WEATHER, "weather");
DEFINE_PROBE_PAGE(s_pomodoro_page, COVERED_POMODORO, "pomodoro");
DEFINE_PROBE_PAGE(
    s_codex_usage_page, COVERED_CODEX_USAGE, "codex_usage");

static bool probe_icon(lv_obj_t *parent)
{
    return parent != NULL;
}

static void probe_state(const app_ui_msg_t *message)
{
    assert(message != NULL);
    covered_page_index_t index = COVERED_PAGE_COUNT;
    switch (message->app_id) {
    case APP_ID_WALLPAPER:
        assert(message->type == APP_UI_STATE_WALLPAPER);
        index = COVERED_WALLPAPER;
        break;
    case APP_ID_WEATHER:
        assert(message->type == APP_UI_STATE_WEATHER);
        index = COVERED_WEATHER;
        break;
    case APP_ID_POMODORO:
        assert(message->type == APP_UI_STATE_POMODORO);
        index = COVERED_POMODORO;
        break;
    case APP_ID_CODEX_USAGE:
        assert(message->type == APP_UI_STATE_CODEX_USAGE);
        index = COVERED_CODEX_USAGE;
        break;
    default:
        assert(false);
    }
    s_page_probes[index].state_value = message->sequence;
}

#define DEFINE_PROBE_APP(symbol, app_identifier, page_symbol, page_index) \
    static void symbol##_activate(void)                                  \
    {                                                                    \
        ++s_page_probes[page_index].activate_count;                      \
    }                                                                    \
    static void symbol##_deactivate(void)                                \
    {                                                                    \
        ++s_page_probes[page_index].deactivate_count;                    \
    }                                                                    \
    static const ui_app_descriptor_t symbol = {                          \
        .app_id = app_identifier,                                        \
        .display_name = #symbol,                                         \
        .page = &page_symbol,                                            \
        .render_launcher_icon = probe_icon,                              \
        .on_state = probe_state,                                         \
        .activate = symbol##_activate,                                   \
        .deactivate = symbol##_deactivate,                               \
    }

DEFINE_PROBE_APP(
    s_wallpaper_app, APP_ID_WALLPAPER, s_wallpaper_page,
    COVERED_WALLPAPER);
DEFINE_PROBE_APP(
    s_weather_app, APP_ID_WEATHER, s_weather_page, COVERED_WEATHER);
DEFINE_PROBE_APP(
    s_pomodoro_app, APP_ID_POMODORO, s_pomodoro_page,
    COVERED_POMODORO);
DEFINE_PROBE_APP(
    s_codex_usage_app, APP_ID_CODEX_USAGE, s_codex_usage_page,
    COVERED_CODEX_USAGE);

typedef struct {
    covered_page_index_t index;
    app_id_t app_id;
    app_ui_state_type_t state_type;
    const ui_app_descriptor_t *descriptor;
} covered_app_case_t;

static const covered_app_case_t s_covered_apps[] = {
    {COVERED_WALLPAPER, APP_ID_WALLPAPER,
     APP_UI_STATE_WALLPAPER, &s_wallpaper_app},
    {COVERED_WEATHER, APP_ID_WEATHER,
     APP_UI_STATE_WEATHER, &s_weather_app},
    {COVERED_POMODORO, APP_ID_POMODORO,
     APP_UI_STATE_POMODORO, &s_pomodoro_app},
    {COVERED_CODEX_USAGE, APP_ID_CODEX_USAGE,
     APP_UI_STATE_CODEX_USAGE, &s_codex_usage_app},
};

static const char *const s_covered_page_names[COVERED_PAGE_COUNT] = {
    [COVERED_LAUNCHER] = "launcher",
    [COVERED_WALLPAPER] = "wallpaper",
    [COVERED_WEATHER] = "weather",
    [COVERED_POMODORO] = "pomodoro",
    [COVERED_CODEX_USAGE] = "codex_usage",
};

static const lv_lib_pm_page_t *const
s_covered_pages[COVERED_PAGE_COUNT] = {
    [COVERED_LAUNCHER] = &s_launcher_page,
    [COVERED_WALLPAPER] = &s_wallpaper_page,
    [COVERED_WEATHER] = &s_weather_page,
    [COVERED_POMODORO] = &s_pomodoro_page,
    [COVERED_CODEX_USAGE] = &s_codex_usage_page,
};

static void launcher_will_leave(void)
{
    ++s_page_probes[COVERED_LAUNCHER].deactivate_count;
}

static void launcher_did_enter(void)
{
    ++s_page_probes[COVERED_LAUNCHER].activate_count;
}

static void launcher_did_hide(void) {}

static const ui_page_lifecycle_resident_t s_launcher_lifecycle = {
    .page_name = "launcher",
    .will_leave = launcher_will_leave,
    .did_enter = launcher_did_enter,
};

static void global_page_will_leave(const char *page_name, void *context)
{
    assert(page_name != NULL);
    assert(context == s_page_probes);
    ui_global_settings_sheet_close();
}

static void test_explicit_lifecycle_preserves_every_covered_page(void)
{
    reset_fixture();
    memset(s_page_probes, 0, sizeof(s_page_probes));
    lv_lib_pm_init();
    app_registry_init();
    for (size_t index = 0U; index < COVERED_PAGE_COUNT; ++index) {
        assert(lv_lib_pm_register(s_covered_pages[index]) == ESP_OK);
    }
    for (size_t index = 0U;
         index < sizeof(s_covered_apps) / sizeof(s_covered_apps[0]);
         ++index) {
        assert(app_registry_register(
                   s_covered_apps[index].descriptor) == ESP_OK);
    }
    ui_page_lifecycle_install(&s_launcher_lifecycle);
    const ui_page_lifecycle_global_t global = {
        .will_leave = global_page_will_leave,
        .did_enter = NULL,
        .context = s_page_probes,
    };
    ui_page_lifecycle_install_global(&global);
    assert(lv_lib_pm_set_resident_root(
               "launcher", launcher_did_hide) == ESP_OK);
    assert(ui_global_settings_sheet_init(&s_callbacks));

    for (size_t index = 0U; index < COVERED_PAGE_COUNT; ++index) {
        assert(lv_lib_pm_goto_direct(
                   s_covered_page_names[index]) == ESP_OK);
        fake_lvgl_finish_animations();
        fake_lvgl_fire_timers();
        if (index != COVERED_LAUNCHER) {
            const covered_app_case_t *app_case = NULL;
            for (size_t app_index = 0U;
                 app_index < sizeof(s_covered_apps) /
                                 sizeof(s_covered_apps[0]);
                 ++app_index) {
                if (s_covered_apps[app_index].index == index) {
                    app_case = &s_covered_apps[app_index];
                    break;
                }
            }
            assert(app_case != NULL);
            app_ui_msg_t state = APP_UI_MSG_INITIALIZER(
                app_case->app_id, app_case->state_type);
            state.sequence = 0xA500U + (uint32_t)index;
            assert(app_registry_route_state(&state));
        }

        char current_name[24];
        (void)snprintf(current_name, sizeof(current_name), "%s",
                       lv_lib_pm_current());
        lv_obj_t *const screen_before = lv_screen_active();
        const covered_page_probe_t before = s_page_probes[index];
        lv_obj_set_x(screen_before, 7 + (int32_t)index);

        drag_top_edge_down(5, 110);
        fake_lvgl_finish_animations();
        assert(ui_global_settings_sheet_visible());
        drag_sheet_up(110, 0);
        fake_lvgl_finish_animations();
        assert(strcmp(lv_lib_pm_current(), current_name) == 0);
        assert(lv_screen_active() == screen_before);
        assert(s_page_probes[index].screen == before.screen);
        assert(s_page_probes[index].build_count == before.build_count);
        assert(s_page_probes[index].destroy_count == before.destroy_count);
        assert(s_page_probes[index].activate_count == before.activate_count);
        assert(s_page_probes[index].deactivate_count ==
               before.deactivate_count);
        assert(s_page_probes[index].state_value == before.state_value);
        assert(lv_obj_get_x(screen_before) == 7 + (int32_t)index);
    }

    ui_global_settings_sheet_deinit();
}
```

Register the complete replacement in the existing runner; retain the other existing cases and add the Task 4 boundary case exactly here:

```c
int main(void)
{
    test_sensor_and_sheet_open_close();
    test_top_edge_minus_one_owns_settings();
    test_panel_controls_and_battery_are_persistent();
    test_reserved_tap_axis_cancel_and_terminal_cleanup();
    test_controls_win_and_open_sheet_captures_full_screen();
    test_lazy_construction_failure_is_clean_and_retryable();
    test_modal_block_has_priority_and_closes_drag_once();
    test_explicit_lifecycle_preserves_every_covered_page();
    test_navigation_during_sheet_settle_closes_and_restores_owner();
    ui_global_settings_sheet_deinit();
    puts("EEBADGE_GLOBAL_SETTINGS_SHEET_OK layer=top panel=shared restore=in-place");
    return 0;
}
```

This remains in the existing `global_settings_sheet_test_run` target in `esp32/tests/host/CMakeLists.txt`; no target or source-list change is made. Do not invent a stack-depth API. The unchanged `lv_lib_pm_current()`, active screen, build/destroy/activate/deactivate counters, and state value, combined with Task 1's Launcher selection assertion after a real app pop, prove in-place Sheet restoration and normal app return.

Add and register this complete pending native-move case in `app_interaction_bindings_test.c`:

```c
static void test_settings_round_trip_preserves_pending_wallpaper_move(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    lv_obj_t *const target = surface->root;
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 140, 200);
    wallpaper_runtime_snapshot_t before = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &before));
    const size_t commands_before = s_command_log_count;

    settings_sheet_open_from_top_edge();
    settings_sheet_close_in_place();
    wallpaper_runtime_snapshot_t after = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &after));
    assert(wallpaper_view_surface() == surface);
    assert(after.cache_generation == before.cache_generation);
    assert(after.current_descriptor == before.current_descriptor);
    assert(s_command_log_count == commands_before);
    wallpaper_release(target, 140, 200);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    ui_global_settings_sheet_deinit();
    lv_obj_delete(screen);
}

test_settings_round_trip_preserves_pending_wallpaper_move();
test_wallpaper_animation_native_frame_retirement_is_exactly_once();
```

The already complete animation function retains cover descriptor/cache generation/player state, pauses frame polling while obscured, resumes after close, and asserts exactly-once pre/post-close frame retirement. Both functions remain in `app_interaction_bindings_test_run`; no CMake target is added.

- [ ] **Step 8: Run GREEN**

```powershell
$requiredHeaders = @{
    'esp32/components/ui/apps/wallpaper/wallpaper_controller.h' =
        'bool wallpaper_controller_prepare_modal_preemption(void);'
    'esp32/components/ui/apps/wallpaper/wallpaper_view.h' =
        'void wallpaper_view_cancel_input(void);'
    'esp32/components/ui/pages/ui_global_settings_bridge.h' =
        'bool ui_global_settings_bridge_prepare_wallpaper_modal(void);'
}
foreach ($entry in $requiredHeaders.GetEnumerator()) {
    if (-not (Get-Content -Raw $entry.Key).Contains($entry.Value)) {
        throw "Missing header contract $($entry.Value) in $($entry.Key)"
    }
}
$surfaceHeader = Get-Content -Raw `
    esp32/components/ui/apps/wallpaper/wallpaper_surface.h
$fakeLvglHeader = Get-Content -Raw `
    esp32/tests/host/fakes/include/lvgl.h
$appBindings = Get-Content -Raw `
    esp32/tests/host/app_interaction_bindings_test.c
$wallpaperView = Get-Content -Raw `
    esp32/components/ui/apps/wallpaper/wallpaper_view.c
if (-not $surfaceHeader.Contains(
        'void wallpaper_surface_clear_sources(wallpaper_surface_t *surface);') -or
    -not $fakeLvglHeader.Contains('void lv_obj_invalidate(lv_obj_t *object);') -or
    -not $appBindings.Contains('#include "ui_metrics.h"') -or
    -not $wallpaperView.Contains('#include <assert.h>') -or
    -not (Get-Content -Raw `
        'esp32/components/ui/apps/wallpaper/wallpaper_controller.h').Contains(
            'bool wallpaper_controller_visit_active(void);')) {
    throw 'Task 2-4 public declaration/include audit failed'
}
cmake --build esp32/.cache/host-tests/app-events --target gesture_arena_test_run global_settings_sheet_test_run app_interaction_bindings_test_run wallpaper_rebind_modal_test_run home_navigation_test_run wallpaper_runtime_test_run wallpaper_surface_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/home-navigation-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
```

Expected: all exit 0; top-edge Settings works on five current pages; top Wallpaper origin never deletes; non-top down reveals delete and never opens Settings; exact diagonal behavior is horizontal-first; modal/transition/terminal events produce one owner and one cleanup.

- [ ] **Step 9: Commit Task 4**

```powershell
git add -- esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/components/ui/apps/wallpaper/wallpaper_controller.h esp32/components/ui/apps/wallpaper/wallpaper_view.c esp32/components/ui/apps/wallpaper/wallpaper_view.h esp32/components/ui/pages/ui_global_settings_sheet.c esp32/components/ui/pages/ui_global_settings_bridge.c esp32/components/ui/pages/ui_global_settings_bridge.h esp32/components/ui/pages/ui_wallpaper_rebind_modal.c esp32/tests/host/CMakeLists.txt esp32/tests/host/gesture_arena_test.c esp32/tests/host/global_settings_sheet_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/wallpaper_rebind_modal_test.c esp32/tests/architecture/home-navigation-contract.test.ps1 esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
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
    'components/ui/apps/wallpaper/wallpaper_root.c',
    'components/ui/apps/wallpaper/wallpaper_root.h',
    'tests/host/wallpaper_root_test.c',
    'tests/host/fakes/fake_wallpaper_surface.c'
)) {
    if (Test-Path -LiteralPath (Join-Path $projectRoot $relativePath)) {
        throw "Superseded Wallpaper artifact remains: $relativePath"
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

Expected: fails because `wallpaper_root.c/.h`, `wallpaper_root_test.c`, and `fake_wallpaper_surface.c` still exist on disk even though Task 3 removed them from compiled topology.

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

Delete only the validated paths:

```powershell
git rm -- esp32/components/ui/apps/wallpaper/wallpaper_root.c esp32/components/ui/apps/wallpaper/wallpaper_root.h esp32/tests/host/wallpaper_root_test.c esp32/tests/host/fakes/fake_wallpaper_surface.c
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
git add -A -- esp32/components/ui/apps/wallpaper/wallpaper_root.c esp32/components/ui/apps/wallpaper/wallpaper_root.h esp32/tests/host/wallpaper_root_test.c esp32/tests/host/fakes/fake_wallpaper_surface.c esp32/tests/architecture/component-layering.test.ps1 esp32/tests/architecture/display-performance.test.ps1 esp32/tests/architecture/home-navigation-contract.test.ps1 esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/project-structure.test.ps1 esp32/tests/architecture/simulator-interaction-parity.test.ps1 esp32/tests/architecture/ui-assets.test.ps1 esp32/tests/architecture/wallpaper-value-contract.test.ps1 esp32/tests/architecture/weather-ui-contract.test.ps1 esp32/README.md esp32/components/ui/README.md docs/architecture/firmware-architecture.md docs/handover/2026-08-11-main-dev-hybrid-integration.md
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
if ($proc.ExitCode -ne 0) {
    Get-Content -LiteralPath $stderr -Tail 80
    throw "Authoritative all suite failed: exit=$($proc.ExitCode)"
}
$sentinels = @(Select-String -LiteralPath $stdout `
    -Pattern '^EEBADGE_TESTS_OK suite=all count=[0-9]+ failures=0$')
if ($sentinels.Count -ne 1) {
    throw "Expected exactly one all-suite sentinel, found $($sentinels.Count)"
}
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

For the confirmed V1 acceptance device on `COM4`, enumerate the PnP identity, enter the repository-pinned ESP-IDF environment, and run read-only chip/flash commands before flashing:

```powershell
$port = 'COM4'
$ports = @(Get-PnpDevice -PresentOnly -Class Ports |
    Select-Object Status, FriendlyName, InstanceId)
$ports | Format-Table -AutoSize
if (@($ports | Where-Object {
            $_.FriendlyName -match "\($([regex]::Escape($port))\)"
        }).Count -ne 1) {
    throw "Expected exactly one present PnP device for $port"
}

Push-Location esp32
try {
    . ./tools/common.ps1
    $root = Get-EEBadgeProjectRoot
    $lock = Read-EEBadgeEnvironmentLock -ProjectRoot $root
    $layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $root
    Assert-EEBadgeIdfCheckout -Lock $lock -Layout $layout
    Enter-EEBadgeIdfEnvironment -ProjectRoot $root `
        -Lock $lock -Layout $layout
    $python = (Get-Command python.exe -ErrorAction Stop).Source

    $chipId = (& $python -m esptool --chip esp32s3 `
        --port $port chip_id 2>&1 | Out-String)
    if ($LASTEXITCODE -ne 0) { throw $chipId }
    $flashId = (& $python -m esptool --chip esp32s3 `
        --port $port flash_id 2>&1 | Out-String)
    if ($LASTEXITCODE -ne 0) { throw $flashId }
    Write-Output $chipId
    Write-Output $flashId
    if ($chipId -notmatch 'ESP32-S3' -or
        $flashId -notmatch '(?i)(16\s*MB|128\s*Mbit)') {
        throw 'COM4 is not the confirmed 16 MB ESP32-S3 V1 target'
    }

    $profile = Get-EEBadgeBoardProfile `
        -ProjectRoot $root -Board eebadge_v1
    $head = Get-EEBadgeGitCommit -ProjectRoot $root
    $digest = Get-EEBadgeSourceDigest -ProjectRoot $root
    $manifest = Get-ValidatedEEBadgeBuildManifest `
        -ManifestPath $profile.ManifestPath `
        -ExpectedProjectRoot $root `
        -ExpectedBuildRoot $profile.BuildRoot `
        -ExpectedGitCommit $head `
        -ExpectedSourceDigest $digest
    if (@($manifest.artifacts).Count -ne 7) {
        throw 'Validated V1 manifest must contain seven artifacts'
    }

    powershell.exe -NoProfile -ExecutionPolicy Bypass `
        -File tools/flash.ps1 -Board eebadge_v1 -Port $port
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    $bootloader = Join-Path $profile.BuildRoot 'bootloader/bootloader.bin'
    $partitions = Join-Path $profile.BuildRoot `
        'partition_table/partition-table.bin'
    $application = Join-Path $profile.BuildRoot 'eebadge.bin'
    & $python -m esptool --chip esp32s3 --port $port verify_flash `
        0x0 $bootloader 0x8000 $partitions 0x10000 $application
    if ($LASTEXITCODE -ne 0) { throw 'V1 verify_flash failed' }

    $bootLog = & ./tools/serial_capture.ps1 `
        -Port $port -Seconds 25 -Baud 115200
    $bootLog | Select-Object -Last 120
} finally {
    Pop-Location
}
```

Expected: PnP resolves exactly one `COM4`; `chip_id` reports ESP32-S3; `flash_id` reports 16 MB/128 Mbit; manifest validation succeeds at final HEAD/source digest; `flash.ps1` selects `eebadge_v1`; `verify_flash` succeeds at `0x0`, `0x8000`, and `0x10000`; the bounded 25-second boot log reaches Launcher without a reset loop. Confirm CST820 from the V1 hardware/BOM and physical touch acceptance, not from flash size alone. Do not erase chip, NVS, or storage. If COM4 is absent, flash size is not 16 MB, or the board is not physically confirmed V1/CST820, stop and record V1 as `NOT RUN`. Never run `-Board eebadge_s3` against this V1 device; an S3 clean build is not permission to flash it.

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

- [ ] **Step 8: Obtain independent final reviews and repair any failure**

Dispatch one fresh specification reviewer with only the final diff, approved spec, this plan, and ignored report. Require an explicit pass/fail mapping for every acceptance bullet and every `PASS/FAIL/NOT RUN` claim. After spec PASS, dispatch a different fresh code-quality reviewer to audit timer/source/token ownership, bridge/root link closure, command retry termination, gate mutation sensitivity, manifest/flash matching, and unexplained worktree changes.

If either review or any verification exposes a defect, stop the acceptance claim, add a focused failing test, implement the minimum fix, commit only the explicitly named responsible source/test files with a defect-specific message, rerun every affected focused suite plus the fresh authoritative aggregate and both clean builds, update the ignored report, then repeat both independent reviews. If verification and both reviews are green and tracked source did not change, create no empty commit.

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
- Task 2 retains `wallpaper_app_state()` only for the still-built root host test; firmware state routing cannot call it. Task 3 removes adapter, root test target, bridge root include/call, UI/host CMake references, and root-dependent app tests before its GREEN link gate.
- Task 3 publishes the final untyped `attach`, `detach`, `move`, and `transition` signatures; Tasks 4-6 use only those signatures.
- `wallpaper_controller_visit_active()` is introduced once in Task 2 and is the sole active-page predicate used by the Task 3 settings bridge and Task 5 architecture gate.
- Task 4's bool modal-preemption bridge opens no overlay until the final runtime transaction is `IDLE`, authoritative delete state is `CLOSED`, the controller's close barrier is clear, and view input/reveal state is idle; late acknowledgements and releases cannot add commands.
- Catalog retry callbacks validate timer identity plus visit generation, then clear their owner pointer and explicitly delete themselves. Radio stop has no retry helper or timer; leave posts it once on the terminal path.
- Controller ownership uses `s_owned_visit_generation`, `s_destroy_callback_due`, and `s_stale_destroy_callbacks`; the single guarded teardown makes failed build, repeated leave/destroy, and delayed old destroy converge without releasing a successor visit.
- The view owns LVGL objects/gesture positions; runtime owns descriptors/cache/player/timers/tokens; surface owns image binding and frame visual retirement. No task assigns one resource to two owners.

### Task-end compilability

- Task 1 keeps the old Wallpaper root/test/app adapter compiled and runs `app_interaction_bindings_test` alongside Launcher gates.
- Task 2 keeps the adapter/root test linked and adds `wallpaper_root_test_run` to GREEN while production routes only through the active app descriptor.
- Task 3 changes the Settings bridge before removing root sources/targets and runs firmware-equivalent app bindings plus runtime/surface tests with no root symbol.
- Tasks 4 and 5 consume only Task 3 final interfaces; Task 5 deletes files only after its compiled-reference precheck proves Task 3 debt is closed.
- Task 6 rebuilds every host/architecture target from an empty cache before serial firmware builds.

### Execution handoff

Use `superpowers:subagent-driven-development` for sequential execution: dispatch one fresh implementation worker for each task, then one fresh specification reviewer and one fresh code-quality reviewer before accepting that task's commit. The worker receives only this plan, the approved spec, the exact reviewed base commit, and its task boundary. Do not dispatch Task N+1 until Task N has both review gates and focused GREEN evidence.
