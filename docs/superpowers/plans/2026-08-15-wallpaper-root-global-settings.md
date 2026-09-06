# Wallpaper Root and Global Settings Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the independent Home wallpaper path with one shared native-LVGL Wallpaper runtime, make Wallpaper the resident root with a Launcher management mode, and expose the existing Settings Sheet globally from a top-edge downward gesture while preserving non-top delete gestures.

**Architecture:** `task_wallpaper` remains the only business state source. A shared `wallpaper_runtime` owns the three-slot cache, selected item, animation player, and typed command fences; browse and management presentations bind the same `wallpaper_surface`, which uses native `lv_image` objects only. A single `ui_global_settings_sheet` on `lv_layer_top()` owns the reserved top-edge gesture and overlays any page without entering the page-manager stack.

**Tech Stack:** C11, ESP-IDF 5.5.4, LVGL 9.5, ESP-IDF CMake, Windows PowerShell host/architecture tests, ESP32-S3 V1 and S3 board profiles.

## Global Constraints

- Preserve the four-field `lv_lib_pm_page_t` ABI.
- Preserve Wallpaper BLE v1/v2 bytes, Storage Info, rebind journal, repository transaction, dynamic capacity, NVS ownership, partition layout, and board-profile contracts.
- Use native `lv_image_create()` and `lv_image_set_src()` in both Wallpaper presentations.
- Wallpaper production code must not register `bsp_display_set_rgb565_pre_submit_callback()` or perform per-flush RGB565 composition.
- Keep one runtime-owned three-slot cache and one selected item across browse and management modes.
- Register `wallpaper` as the resident root and `wallpaper_manage` as the Launcher management page.
- Global input priority is modal, open settings/settings control, top-edge settings, non-top management delete, bottom Launcher, horizontal carousel, page-local, tap.
- Keep `GESTURE_ROUTER_DIRECTION_LOCK_PX == 12`.
- Settings closes to the exact covered page without page `activate`, `deactivate`, `build`, or `destroy` calls.
- No production code change may precede its focused failing test.

---

### Task 1: Native shared Wallpaper surface

**Files:**
- Create: `esp32/components/ui/apps/wallpaper/wallpaper_surface.h`
- Create: `esp32/components/ui/apps/wallpaper/wallpaper_surface.c`
- Create: `esp32/tests/host/wallpaper_surface_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/components/ui/CMakeLists.txt`

**Interfaces:**
- Consumes: immutable `lv_image_dsc_t` descriptors and LVGL parent objects.
- Produces: `wallpaper_surface_build`, `wallpaper_surface_render`, `wallpaper_surface_slide`, `wallpaper_surface_set_obscured`, `wallpaper_surface_set_frame`, and `wallpaper_surface_destroy`.

- [ ] **Step 1: Add a failing native-surface host target**

Add `wallpaper_surface_test.c` with a real fake-LVGL object tree:

```c
#include <assert.h>
#include "fake_lvgl.h"
#include "wallpaper_surface.h"

static unsigned retired;
static void retire(uint8_t slot, uint32_t sequence, void *ctx)
{
    (void)slot;
    (void)sequence;
    (void)ctx;
    ++retired;
}

int main(void)
{
    fake_lvgl_reset();
    lv_obj_t *screen = lv_obj_create(NULL);
    wallpaper_surface_t surface = {0};
    wallpaper_surface_callbacks_t callbacks = {
        .frame_retired = retire,
    };
    assert(wallpaper_surface_build(&surface, screen, &callbacks));
    assert(surface.current_image != NULL);
    assert(surface.incoming_image != NULL);

    const lv_image_dsc_t current = {.reserved = 1U};
    const lv_image_dsc_t incoming = {.reserved = 2U};
    wallpaper_surface_render_t render = {
        .current = &current,
        .incoming = &incoming,
        .incoming_direction = 1,
    };
    assert(wallpaper_surface_render(&surface, &render));
    assert(fake_lvgl_image_source(surface.current_image) == &current);
    assert(fake_lvgl_image_source(surface.incoming_image) == &incoming);

    wallpaper_surface_set_obscured(&surface, true);
    assert(wallpaper_surface_obscured(&surface));
    wallpaper_surface_destroy(&surface);
    assert(retired == 0U);
    return 0;
}
```

Register `wallpaper_surface_test` and `wallpaper_surface_test_run ALL` in the host CMake file, compiling the real new production source plus fake LVGL.

- [ ] **Step 2: Run the target and verify RED**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_surface_test_run
```

Expected: compile failure because `wallpaper_surface.h` and its API do not exist.

- [ ] **Step 3: Implement the minimal shared surface**

Define the exact public contract:

```c
typedef struct {
    void (*frame_retired)(uint8_t slot, uint32_t sequence, void *context);
    void *context;
} wallpaper_surface_callbacks_t;

typedef struct {
    const lv_image_dsc_t *current;
    const lv_image_dsc_t *incoming;
    int8_t incoming_direction;
} wallpaper_surface_render_t;

typedef struct {
    lv_obj_t *root;
    lv_obj_t *current_image;
    lv_obj_t *incoming_image;
    lv_obj_t *frame_image;
    wallpaper_surface_callbacks_t callbacks;
    uint8_t borrowed_slot;
    uint32_t borrowed_sequence;
    bool frame_borrowed;
    bool obscured;
} wallpaper_surface_t;
```

`wallpaper_surface_build()` creates native `lv_image` children, sets their inner alignment to center, and installs owner-bound `DRAW_POST` and `DELETE` retirement callbacks. `wallpaper_surface_slide()` delegates to `lv_lib_anim_slide_swap()` and commits only through its completion callback. No BSP include or pre-submit hook is allowed in this file.

- [ ] **Step 4: Extend tests for frame ownership and cancellation**

Add assertions that only the image owning `(slot, sequence)` retires the frame; a sibling `DRAW_POST` does nothing; destroy and the bounded retirement timer retire exactly once; obscured cancels visual animation without clearing descriptors.

- [ ] **Step 5: Run GREEN and regression targets**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_surface_test_run home_wallpaper_test_run wallpaper_animation_player_test_run
```

Expected: all targets exit 0 with no stderr success diagnostics.

- [ ] **Step 6: Commit Task 1**

```powershell
git add esp32/components/ui/apps/wallpaper/wallpaper_surface.h esp32/components/ui/apps/wallpaper/wallpaper_surface.c esp32/components/ui/CMakeLists.txt esp32/tests/host/wallpaper_surface_test.c esp32/tests/host/CMakeLists.txt
git commit -m "feat(ui): add native wallpaper surface"
```

---

### Task 2: Extract the single Wallpaper runtime

**Files:**
- Create: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.h`
- Create: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.c`
- Create: `esp32/tests/host/wallpaper_runtime_test.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/components/ui/CMakeLists.txt`

**Interfaces:**
- Consumes: typed `APP_UI_STATE_WALLPAPER` messages, existing command-post functions, `bsp_wallpaper_image` materialization, and the Task 1 surface.
- Produces: one singleton runtime that can attach exactly one visible browse or management presentation without duplicating cache entries.

- [ ] **Step 1: Write the failing shared-state test**

Create a test that feeds one carousel state, attaches browse, records descriptor addresses and cache generation, detaches browse, attaches management, and asserts identity equality and zero additional materialization calls:

```c
wallpaper_runtime_t runtime = {0};
wallpaper_runtime_ports_t ports = fake_runtime_ports();
assert(wallpaper_runtime_init(&runtime, &ports));
wallpaper_runtime_state(&runtime, &catalog_message);
assert(wallpaper_runtime_attach(
    &runtime, WALLPAPER_PRESENTATION_BROWSE, &browse_surface));
wallpaper_runtime_snapshot_t browse = {0};
assert(wallpaper_runtime_snapshot(&runtime, &browse));
const unsigned materialized = fake.materialize_calls;
wallpaper_runtime_detach(&runtime, WALLPAPER_PRESENTATION_BROWSE);
assert(wallpaper_runtime_attach(
    &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, &manage_surface));
wallpaper_runtime_snapshot_t manage = {0};
assert(wallpaper_runtime_snapshot(&runtime, &manage));
assert(manage.current_descriptor == browse.current_descriptor);
assert(manage.cache_generation == browse.cache_generation);
assert(manage.selected_item_id == browse.selected_item_id);
assert(fake.materialize_calls == materialized);
```

- [ ] **Step 2: Run and verify RED**

Run the new `wallpaper_runtime_test_run` target. Expected: missing runtime types and symbols.

- [ ] **Step 3: Define the runtime API and move ownership**

Create:

```c
typedef enum {
    WALLPAPER_PRESENTATION_NONE = 0,
    WALLPAPER_PRESENTATION_BROWSE,
    WALLPAPER_PRESENTATION_MANAGEMENT,
} wallpaper_presentation_t;

typedef struct {
    const lv_image_dsc_t *previous_descriptor;
    const lv_image_dsc_t *current_descriptor;
    const lv_image_dsc_t *next_descriptor;
    uint32_t selected_item_id;
    uint32_t state_sequence;
    uint32_t cache_generation;
    app_ui_wallpaper_state_t state;
} wallpaper_runtime_snapshot_t;

bool wallpaper_runtime_attach(
    wallpaper_runtime_t *runtime,
    wallpaper_presentation_t presentation,
    wallpaper_surface_t *surface);
void wallpaper_runtime_detach(
    wallpaper_runtime_t *runtime,
    wallpaper_presentation_t presentation);
void wallpaper_runtime_state(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message);
bool wallpaper_runtime_move(wallpaper_runtime_t *runtime, int8_t direction);
bool wallpaper_runtime_snapshot(
    const wallpaper_runtime_t *runtime,
    wallpaper_runtime_snapshot_t *snapshot);
void wallpaper_runtime_set_obscured(
    wallpaper_runtime_t *runtime, bool obscured);
```

Move the three cache entries, desired IDs, warming state, sequence fences, selected item, preview player, frame retirement, and typed carousel intent/acknowledgement logic out of the presentation globals into this struct. Leave management-only labels, hold, delete, and radio chrome in the controller.

- [ ] **Step 4: Add failure and stale-state tests**

Cover failed neighbor materialization, stale message rejection, command-post rollback, acknowledgement timeout, surface attach collision, detach with borrowed animation frame, catalog invalidation under result backpressure, and reattach after failure.

- [ ] **Step 5: Run focused GREEN**

Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_runtime_test_run wallpaper_catalog_task_test_run app_interaction_bindings_test_run
```

Expected: runtime and prior Wallpaper catalog/interaction tests pass.

- [ ] **Step 6: Commit Task 2**

```powershell
git add esp32/components/ui/apps/wallpaper/wallpaper_runtime.* esp32/components/ui/apps/wallpaper/wallpaper_controller.* esp32/components/ui/apps/wallpaper/wallpaper_view.h esp32/components/ui/CMakeLists.txt esp32/tests/host/wallpaper_runtime_test.c esp32/tests/host/CMakeLists.txt
git commit -m "refactor(ui): share wallpaper runtime"
```

---

### Task 3: Make Wallpaper browse mode the resident root

**Files:**
- Create: `esp32/components/ui/apps/wallpaper/wallpaper_root.h`
- Create: `esp32/components/ui/apps/wallpaper/wallpaper_root.c`
- Create: `esp32/tests/host/wallpaper_root_test.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_app.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_app.c`
- Modify: `esp32/components/ui/pages/ui_page_startup.c`
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/components/ui/common/ui_page_lifecycle.c`
- Modify: `esp32/tests/host/page_manager_test.c`
- Modify: `esp32/tests/host/home_navigation_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/components/ui/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 1 surface, Task 2 runtime, page manager, and gesture router.
- Produces: resident page `wallpaper`, bottom-up Launcher navigation, horizontal browse carousel, and root lifecycle callbacks.

- [ ] **Step 1: Turn navigation expectations RED**

Update focused navigation tests to require:

```c
assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
assert(fake_page_build_count("wallpaper") == 1U);
swipe_bottom_up(active_screen());
assert(strcmp(lv_lib_pm_current(), "launcher") == 0);
swipe_down(active_screen());
assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
assert(fake_page_build_count("wallpaper") == 1U);
```

Add a root test that feeds catalog state, swipes horizontally, observes the typed NEXT/PREVIOUS command, applies matching acknowledgement, and checks the shared surface selection.

- [ ] **Step 2: Run and verify RED**

Run `wallpaper_root_test_run`, `page_manager_test_run`, and `home_navigation_test_run`. Expected: root is still `home` and Wallpaper root symbols are absent.

- [ ] **Step 3: Implement the resident browse page**

Export:

```c
extern const lv_lib_pm_page_t wallpaper_root_page;
void wallpaper_root_will_leave(void);
void wallpaper_root_did_hide(void);
void wallpaper_root_did_enter(void);
void wallpaper_root_set_rebind_visible(bool visible);
```

The page builds a shared native surface, attaches the runtime in browse mode,
uses the single 12-pixel gesture router for horizontal carousel and bottom-edge
Launcher navigation, and detaches presentation drawing on hide without clearing
runtime cache. Register it as:

```c
lv_lib_pm_register(&wallpaper_root_page);
ESP_ERROR_CHECK(lv_lib_pm_set_resident_root(
    "wallpaper", wallpaper_root_did_hide));
```

Change startup and all NOT_FOUND fallbacks from `home` to `wallpaper`.

- [ ] **Step 4: Add lifecycle/error tests**

Verify root allocation failure leaves a navigable fallback; root is not rebuilt across Launcher/app round trips; hidden root does not invalidate the display; re-entry resumes the same selected item and animation token; modal visibility locks browse input.

- [ ] **Step 5: Run focused GREEN**

Run root, page manager, navigation, catalog, and app interaction targets. Expected: all pass with `wallpaper` as root and one root build.

- [ ] **Step 6: Commit Task 3**

```powershell
git add esp32/components/ui/apps/wallpaper/wallpaper_root.* esp32/components/ui/apps/wallpaper/wallpaper_app.* esp32/components/ui/pages/ui_page_startup.c esp32/components/ui/ui.c esp32/components/ui/common/ui_page_lifecycle.c esp32/components/ui/CMakeLists.txt esp32/tests/host/wallpaper_root_test.c esp32/tests/host/page_manager_test.c esp32/tests/host/home_navigation_test.c esp32/tests/host/CMakeLists.txt
git commit -m "feat(ui): make wallpaper the resident root"
```

---

### Task 4: Bind management mode to the shared native surface

**Files:**
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_app.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/wallpaper_runtime_test.c`
- Modify: `esp32/tests/architecture/home-navigation-contract.test.ps1`
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`

**Interfaces:**
- Consumes: shared runtime/surface and existing management typed callbacks.
- Produces: Launcher page `wallpaper_manage` with non-top delete, hold, preview, upload/radio, and rebind chrome.

- [ ] **Step 1: Add failing management-reuse tests**

Exercise `wallpaper -> launcher -> wallpaper_manage`, asserting page name, warm descriptor pointer, unchanged cache generation/materialization count, and `pop(RIGHT)` back to Launcher. Add the existing non-top vertical delete gesture:

```c
send_pointer(surface, LV_EVENT_PRESSED, 180, 150);
send_pointer(surface, LV_EVENT_PRESSING, 180, 235);
assert(wallpaper_view_delete_revealed());
```

- [ ] **Step 2: Verify current RED**

Run `app_interaction_bindings_test_run`. Expected: management uses the old controller cache/plain-object composition and page name `wallpaper`.

- [ ] **Step 3: Replace management rendering and page identity**

Set the app page to:

```c
static const lv_lib_pm_page_t s_management_page = {
    .name = "wallpaper_manage",
    .build = wallpaper_controller_build,
    .destroy = wallpaper_controller_destroy,
};
```

Attach `WALLPAPER_PRESENTATION_MANAGEMENT` to the shared runtime/surface. Replace ESP-only `lv_obj_create` image substitutes and `set_image_source` descriptor globals with `wallpaper_surface_render()`. Keep management overlays as ordinary LVGL siblings above the surface. Preserve existing delete semantic acknowledgement, hold, preview, radio, and rebind flows.

- [ ] **Step 4: Remove pre-submit behavior from management code**

Delete `compose_rgb565_before_submit`, `composite_rgb565_surface`, callback registration/clear, and per-drag source bookkeeping. Normalize custom descriptor byte order at materialization/decode before handing it to the surface.

- [ ] **Step 5: Run focused GREEN**

Run app interaction, shared runtime/surface, animation player, BSP image, and simulator parity tests. Expected: warm reuse, delete behavior, preview, and frame retirement all pass; no production Wallpaper pre-submit hook remains.

- [ ] **Step 6: Commit Task 4**

```powershell
git add esp32/components/ui/apps/wallpaper esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/wallpaper_runtime_test.c esp32/tests/architecture/home-navigation-contract.test.ps1 esp32/tests/architecture/simulator-interaction-parity.test.ps1
git commit -m "refactor(ui): render wallpaper management natively"
```

---

### Task 5: Promote the existing settings panel to a global Sheet

**Files:**
- Create: `esp32/components/ui/pages/ui_global_settings_sheet.h`
- Create: `esp32/components/ui/pages/ui_global_settings_sheet.c`
- Create: `esp32/components/ui/pages/ui_settings_panel.h`
- Create: `esp32/components/ui/pages/ui_settings_panel.c`
- Create: `esp32/tests/host/global_settings_sheet_test.c`
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/components/ui/CMakeLists.txt`

**Interfaces:**
- Consumes: `lv_layer_top`, `lv_lib_sheet`, `svc_settings`, battery state, UI metrics, and modal visibility.
- Produces: one global top-edge sensor, settings capture surface, panel, obscured callback, and modal block API.

- [ ] **Step 1: Write the failing global overlay test**

Define and test this contract:

```c
typedef struct {
    void (*obscured_changed)(bool obscured, void *context);
    void *context;
} ui_global_settings_sheet_callbacks_t;

assert(ui_global_settings_sheet_init(&callbacks));
assert(fake_lvgl_is_top_child(ui_global_settings_sheet_sensor()));
assert(fake_lvgl_height(ui_global_settings_sheet_sensor()) ==
       ui_metrics_top_edge());
drag_top_edge_down(5, 110);
assert(ui_global_settings_sheet_visible());
assert(obscured_calls == 1U && last_obscured);
drag_sheet_up(110, 0);
assert(!ui_global_settings_sheet_visible());
assert(obscured_calls == 2U && !last_obscured);
```

Verify panel controls update brightness and volume and battery state updates the same global panel instance.

- [ ] **Step 2: Run and verify RED**

Run `global_settings_sheet_test_run`. Expected: global sheet and renamed panel APIs are absent.

- [ ] **Step 3: Extract the settings panel without behavior changes**

Move the current Home panel implementation to `ui_settings_panel.*` and expose:

```c
lv_obj_t *ui_settings_panel_create(lv_obj_t *content);
void ui_settings_panel_set_battery(int32_t percent);
void ui_settings_panel_reset(void);
```

Keep brightness, volume, Bluetooth, battery, charging, and power callbacks unchanged.

- [ ] **Step 4: Implement the top-layer Sheet**

Create a transparent clickable sensor on `lv_layer_top()` with height `ui_metrics_top_edge()`. It retains the press sequence, uses the 12-pixel direction lock, lazily builds `lv_lib_sheet` and `ui_settings_panel`, enables full-screen capture while dragging/open, and settles closed/open on release. Export:

```c
bool ui_global_settings_sheet_init(
    const ui_global_settings_sheet_callbacks_t *callbacks);
bool ui_global_settings_sheet_visible(void);
bool ui_global_settings_sheet_input_captured(void);
void ui_global_settings_sheet_set_modal_blocked(bool blocked);
void ui_global_settings_sheet_set_battery(int32_t percent);
void ui_global_settings_sheet_close(void);
```

If lazy construction fails, delete any capture object, keep the covered page interactive, and allow a later press to retry.

- [ ] **Step 5: Add cancellation/modal/failure tests**

Cover tap consumption in the reserved top band, axis-not-down cancellation, press lost/reset/cancel, control hit, open-sheet full capture, construction failure retry, modal blocking, modal appearance during drag, and exactly-once obscured callbacks.

- [ ] **Step 6: Run focused GREEN**

Run global sheet, sheet, settings, rebind modal, and Home navigation targets. Expected: global panel behavior passes and modal remains higher priority.

- [ ] **Step 7: Commit Task 5**

```powershell
git add esp32/components/ui/pages/ui_global_settings_sheet.* esp32/components/ui/pages/ui_settings_panel.* esp32/components/ui/ui.c esp32/components/ui/CMakeLists.txt esp32/tests/host/global_settings_sheet_test.c esp32/tests/host/fakes esp32/tests/host/CMakeLists.txt
git commit -m "feat(ui): add global settings sheet"
```

---

### Task 6: Apply global gesture ownership to every page

**Files:**
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/components/ui/common/gesture_router.h`
- Modify: `esp32/components/ui/common/gesture_router.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_root.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/pages/ui_page_launcher.c`
- Modify: `esp32/components/ui/pages/ui_wallpaper_rebind_modal.c`
- Modify: `esp32/tests/host/gesture_arena_test.c`
- Modify: `esp32/tests/host/global_settings_sheet_test.c`
- Modify: `esp32/tests/host/home_navigation_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/architecture/home-navigation-contract.test.ps1`

**Interfaces:**
- Consumes: Task 5 top-layer sensor/capture and current page-local routers.
- Produces: one owner per press across every page and exact restoration after settings close.

- [ ] **Step 1: Add cross-page RED tests**

For each page name `wallpaper`, `launcher`, `wallpaper_manage`, `weather`, `pomodoro`, and `codex_usage`, navigate there, record the current page and an app-local state value, open/close settings, and assert:

```c
assert(strcmp(lv_lib_pm_current(), page_name) == 0);
assert(fake_page_build_count(page_name) == build_count_before);
assert(fake_app_activate_count(page_name) == activate_count_before);
assert(fake_app_deactivate_count(page_name) == deactivate_count_before);
assert(app_state_after == app_state_before);
```

Add management priority tests proving top start opens settings and center start reveals delete, never both.

- [ ] **Step 2: Run and verify RED**

Run gesture arena, global settings, navigation, and app interaction targets. Expected: only current Home owns settings and other pages cannot open it.

- [ ] **Step 3: Wire global capture and obscured state**

Initialize the sheet once from `ui_init()`. Route its `obscured_changed` callback to the shared Wallpaper runtime only when a Wallpaper presentation is attached. Update rebind modal visibility to call `ui_global_settings_sheet_set_modal_blocked()` before changing modal capture.

Page-local routers no longer own top-edge settings. They receive events only when the top-layer sensor did not own the press. Keep center-down management delete, bottom-up root Launcher, horizontal carousel, and other app-local semantics unchanged.

- [ ] **Step 4: Close cancellation and transition races**

Test settings open during page transitions, app transition requested during sheet settle, modal opening during settings drag, page destruction with a pending non-global gesture, and top-edge press followed by horizontal motion. The sheet must either own and settle the press or leave the page untouched; no owner transfer is allowed after lock.

- [ ] **Step 5: Run focused and architecture GREEN**

Run:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/home-navigation-contract.test.ps1
cmake --build esp32/.cache/host-tests/app-events --target gesture_arena_test_run global_settings_sheet_test_run home_navigation_test_run app_interaction_bindings_test_run
```

Expected: one global settings implementation, all six pages restore in place, management delete remains non-top only.

- [ ] **Step 6: Commit Task 6**

```powershell
git add esp32/components/ui esp32/tests/host/gesture_arena_test.c esp32/tests/host/global_settings_sheet_test.c esp32/tests/host/home_navigation_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/architecture/home-navigation-contract.test.ps1
git commit -m "feat(ui): route settings gesture globally"
```

---

### Task 7: Remove legacy Home, settings page, and compositor paths

**Files:**
- Delete: `esp32/components/ui/pages/ui_page_home.c`
- Delete: `esp32/components/ui/pages/ui_page_home.h`
- Delete: `esp32/components/ui/pages/ui_page_home_wallpaper.c`
- Delete: `esp32/components/ui/pages/ui_page_home_wallpaper.h`
- Delete: `esp32/components/ui/pages/ui_page_home_panel.c`
- Delete: `esp32/components/ui/pages/ui_page_home_panel.h`
- Delete: `esp32/components/ui/pages/ui_page_settings.c`
- Delete: `esp32/components/ui/pages/ui_page_settings.h`
- Delete: `esp32/components/ui/apps/wallpaper/wallpaper_rgb565_blit.c`
- Delete: `esp32/components/ui/apps/wallpaper/wallpaper_rgb565_blit.h`
- Delete: `esp32/tests/host/wallpaper_rgb565_blit_test.c`
- Modify: `esp32/components/ui/CMakeLists.txt`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/architecture/home-navigation-contract.test.ps1`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`
- Modify: `esp32/tests/architecture/ui-assets.test.ps1`
- Modify: `esp32/README.md`
- Modify: `docs/architecture/firmware-architecture.md`
- Modify: `docs/handover/2026-08-11-main-dev-hybrid-integration.md`

**Interfaces:**
- Consumes: Tasks 1-6 replacements.
- Produces: one Wallpaper implementation and one global settings implementation with no stale page or compositor registration.

- [ ] **Step 1: Add architecture RED contracts before deleting files**

Require:

```powershell
Assert-PathAbsent 'components/ui/pages/ui_page_home.c'
Assert-PathAbsent 'components/ui/pages/ui_page_home_wallpaper.c'
Assert-PathAbsent 'components/ui/apps/wallpaper/wallpaper_rgb565_blit.c'
Assert-NotContainsProduction 'bsp_display_set_rgb565_pre_submit_callback'
Assert-NotContainsProduction 'wallpaper_rgb565_copy_rect_under_nonzero'
Assert-Contains $uiSource 'lv_lib_pm_set_resident_root(' '"wallpaper"'
Assert-Contains $wallpaperApp '.name = "wallpaper_manage"'
```

- [ ] **Step 2: Run and verify RED**

Run Home navigation and simulator parity architecture tests. Expected: legacy paths still exist.

- [ ] **Step 3: Delete legacy sources and clean registrations**

Remove the files listed above, remove their CMake sources and host targets, remove `ui_page_settings` registration, and replace documentation references with `wallpaper`, `wallpaper_manage`, `wallpaper_surface`, and `ui_global_settings_sheet`. Do not change frozen BLE/repository documents.

- [ ] **Step 4: Run source and dependency gates**

Run architecture, workflow, BSP, and porting suites. Expected: declarative component CMake remains valid, no stale Home/compositor token exists, and source-integrity hashes change only where an explicitly locked file was intentionally edited.

- [ ] **Step 5: Commit Task 7**

```powershell
git add -A -- esp32/components/ui esp32/tests/host/CMakeLists.txt esp32/tests/host/wallpaper_rgb565_blit_test.c esp32/tests/architecture/home-navigation-contract.test.ps1 esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/simulator-interaction-parity.test.ps1 esp32/tests/architecture/ui-assets.test.ps1 esp32/README.md docs/architecture/firmware-architecture.md docs/handover/2026-08-11-main-dev-hybrid-integration.md
git diff --cached --check
git commit -m "refactor(ui): remove legacy home wallpaper path"
```

---

### Task 8: Fresh verification and hardware performance acceptance

**Files:**
- Create: `.superpowers/sdd/wallpaper-root-global-settings-report.md`
- Modify only if a verification RED identifies a proven defect: the production/test file responsible for that defect, after a new focused failing test.

**Interfaces:**
- Consumes: completed Tasks 1-7.
- Produces: reviewable evidence for host behavior, architecture, both board builds, manifests, and the connected V1 performance comparison.

- [ ] **Step 1: Run focused suites from a fresh host cache**

Move the active ignored host cache to a timestamped ignored backup, then run:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite host
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite architecture
```

Expected: both suites exit 0; all new surface/runtime/root/settings targets execute, not just remain warm in CMake.

- [ ] **Step 2: Run the authoritative aggregate suite**

Use separate stdout/stderr files and `Start-Process -Wait -PassThru` so expected native stderr diagnostics do not become PowerShell terminating errors:

```powershell
$proc = Start-Process powershell.exe -Wait -PassThru -NoNewWindow `
  -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',
                'esp32/tests/run-tests.ps1','-Suite','all' `
  -RedirectStandardOutput $stdout -RedirectStandardError $stderr
if ($proc.ExitCode -ne 0) { exit $proc.ExitCode }
```

Expected: exact `EEBADGE_TESTS_OK suite=all ... failures=0`.

- [ ] **Step 3: Run serial clean V1 and S3 builds**

From `esp32`, run V1 `tools/build.ps1 -Board eebadge_v1 -Clean`; only after exit 0 run S3 `tools/build.ps1 -Board eebadge_s3 -Clean`. Use the pinned ESP-IDF 5.5.4 environment and UTF-8 PowerShell/Python output settings.

Expected: V1 remains 16MB/CST820/QSPI80 and S3 remains 32MB/CST9217/QSPI40; both fit their 8MiB app slots. Validate both manifests against final HEAD, source digest, build roots, and all seven artifact hashes.

- [ ] **Step 4: Run static integrity gates**

```powershell
git diff --check
git ls-files -u
rg -n '^(<<<<<<<|=======|>>>>>>>)' esp32 docs
rg -n 'bsp_display_set_rgb565_pre_submit_callback|wallpaper_rgb565_copy_rect_under_nonzero|"home"' esp32/components/ui
git status --short
```

Expected: no diff errors, unmerged paths, conflict markers, Wallpaper pre-submit compositor, stale UI root navigation, or unexplained tracked/untracked files.

- [ ] **Step 5: Run connected V1 UI/performance smoke**

Flash the validated V1 manifest only after confirming the connected board profile. Capture serial diagnostics while performing ten browse swipes and ten management swipes after first materialization. Record p50/p95/max render time and input update gaps. Expected: management p95 is no more than browse p95 + 5ms, no steady-state frame exceeds 100ms, and no `EEBADGE_WALLPAPER_COMPOSE` line exists.

Exercise top-edge settings on root, Launcher, management, Weather, Pomodoro, and Codex Usage; close each and verify exact-page state restoration. Exercise center-down management delete, bottom-up root Launcher, horizontal carousel in both modes, modal priority, brightness/volume persistence, and animation pause/resume.

- [ ] **Step 6: Perform final review and report**

Record every command, exit code, test count, board size/hash/headroom, manifest digest, hardware observation, and explicitly NOT-RUN physical item in the report. Review the cumulative diff against the approved design. Any defect must return to a focused RED→GREEN cycle and repeat affected fresh gates.

- [ ] **Step 7: Commit final verification-only changes if needed**

If the report is intentionally tracked, stage only the report and any directly required documentation update, run cached diff-check, and commit:

```powershell
git commit -m "docs: hand off unified wallpaper root"
```

Do not push, merge, open a PR, or advance another branch without separate user authorization.
