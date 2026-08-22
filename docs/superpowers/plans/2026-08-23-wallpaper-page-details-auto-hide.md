# Wallpaper Page Details Auto-Hide Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Hide Wallpaper page details by default, show the current title and ordinal after every completed horizontal swipe, keep them fully visible for 3000 ms, and then fade them out over 180 ms.

**Architecture:** Keep the feature entirely inside `wallpaper_view.c` as transient presentation state. A view-owned one-shot LVGL timer starts only after horizontal navigation or rebound settles; a separate opacity animation fades the existing footer label without changing layout or input ownership. A monotonic generation fences stale timer and animation callbacks across rapid swipes, cancellation, and view teardown.

**Tech Stack:** C11, LVGL 9 timers/animations, CMake/MinGW host fakes, PowerShell firmware test runner, ESP-IDF firmware build.

## Global Constraints

- Work only in `C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev` on the existing `codex/integrate-main-dev-hybrid` branch.
- Do not switch, merge, push, rebase, or change Draft PR state.
- Preserve all pre-existing unstaged changes, especially `.superpowers/sdd/progress.md` and the existing Wallpaper rebind work.
- Entering Wallpaper keeps the footer hidden; only a completed horizontal swipe or rebound may show it.
- The footer remains fully visible for exactly `3000U` ms and then fades over `180U` ms.
- Vertical delete gestures, Preview mode, empty state, upload/error status, rebind modal behavior, navigation thresholds, image settle timing, and touch ownership remain unchanged.
- The existing footer font, text color, width, y-position, format, and non-interactive behavior remain unchanged.
- A new horizontal gesture, input cancellation, blocked/delete state, view stop, or view destruction must cancel the footer timer and opacity animation safely.
- Use TDD: observe each new behavioral test fail before adding the corresponding production behavior.

---

### Task 1: Basic swipe-triggered footer timing and fade

**Files:**
- Create: `esp32/tests/host/wallpaper_view_footer_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/host/app-events-host.test.ps1`
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c:2402`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h:13-21`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c:53-70,239-270,588-664,693-748,780-922,1230-1510,1864-1880,2076-2100,2183-2275`

**Interfaces:**
- Consumes: existing `wallpaper_view_render_carousel()`, full-screen LVGL input events, horizontal settle callbacks, and the existing footer label.
- Produces: `WALLPAPER_VIEW_FOOTER_VISIBLE_MS`, `WALLPAPER_VIEW_FOOTER_FADE_MS`, and view-private footer show/cancel/fade helpers.

- [ ] **Step 1: Add a focused host test target and the minimum fake LVGL opacity API**

Add this target to `esp32/tests/host/CMakeLists.txt` immediately before `app_interaction_bindings_test`:

```cmake
add_executable(wallpaper_view_footer_test
    wallpaper_view_footer_test.c
    fakes/fake_lvgl.c
    ${EEBADGE_PROJECT_ROOT}/components/ui/common/ui_metrics.c
    ${EEBADGE_PROJECT_ROOT}/components/ui/apps/wallpaper/wallpaper_view.c
    ${EEBADGE_PROJECT_ROOT}/components/ui/apps/wallpaper/wallpaper_surface.c)
target_compile_features(wallpaper_view_footer_test PRIVATE c_std_11)
target_compile_options(wallpaper_view_footer_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_view_footer_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app_events/include
    ${EEBADGE_PROJECT_ROOT}/components/ui/common
    ${EEBADGE_PROJECT_ROOT}/components/ui/fonts
    ${EEBADGE_PROJECT_ROOT}/components/ui/apps/wallpaper)
add_custom_target(wallpaper_view_footer_test_run
    COMMAND $<TARGET_FILE:wallpaper_view_footer_test>
    DEPENDS wallpaper_view_footer_test)
```

Add `'wallpaper_view_footer_test.exe',` to the executable list in `esp32/tests/host/app-events-host.test.ps1`.

Declare the production LVGL API in `esp32/tests/host/fakes/include/lvgl.h` next to the other style setters:

```c
void lv_obj_set_style_opa(lv_obj_t *object, lv_opa_t opacity,
                          uint32_t selector);
```

Implement it as a host no-op next to the other `FAKE_NOOP_OBJECT_3` declarations in `esp32/tests/host/fakes/fake_lvgl.c`:

```c
FAKE_NOOP_OBJECT_3(lv_obj_set_style_opa, lv_opa_t, uint32_t)
```

- [ ] **Step 2: Write the failing focused test for entry, successful swipe, authoritative text refresh, timer, and fade**

Create `esp32/tests/host/wallpaper_view_footer_test.c` with this complete fixture and test:

```c
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lvgl.h"
#include "wallpaper_view.h"

const lv_font_t eepaki_font_12 = {.line_height = 12U};
const lv_font_t eepaki_font_16 = {.line_height = 16U};
const lv_font_t eepaki_font_18 = {.line_height = 18U};
const lv_font_t eepaki_font_20 = {.line_height = 20U};
const lv_font_t eepaki_font_22 = {.line_height = 22U};
const lv_font_t eepaki_font_28 = {.line_height = 28U};
const lv_font_t eepaki_font_36 = {.line_height = 36U};
const lv_font_t eepaki_font_38 = {.line_height = 38U};
const lv_font_t eepaki_font_58 = {.line_height = 58U};

typedef struct {
    lv_obj_t *screen;
    lv_obj_t *root;
    lv_obj_t *footer;
    lv_image_dsc_t current;
    lv_image_dsc_t neighbor;
    wallpaper_view_render_data_t data;
    wallpaper_view_callbacks_t callbacks;
    uint32_t gesture_id;
    uint32_t presentation_generation;
} footer_fixture_t;

static wallpaper_navigation_preview_result_t preview(
    uint32_t gesture_id, int8_t direction,
    wallpaper_navigation_preview_t *result, void *context)
{
    footer_fixture_t *fixture = context;
    fixture->gesture_id = gesture_id;
    *result = (wallpaper_navigation_preview_t){
        .result = WALLPAPER_NAV_PREVIEW_READY,
        .neighbor = {
            .descriptor = &fixture->neighbor,
            .item_id = 20U,
            .catalog_revision = 1U,
            .cache_generation = 1U,
            .visible_index = 1U,
            .direction = direction,
        },
        .session_epoch = 7U,
        .selection_generation = 1U,
    };
    return result->result;
}

static wallpaper_navigation_release_result_t release_navigation(
    uint32_t gesture_id, int8_t direction,
    const wallpaper_navigation_preview_t *preview_result,
    uint32_t presentation_generation, uint64_t release_ms,
    void *context)
{
    footer_fixture_t *fixture = context;
    (void)direction;
    (void)preview_result;
    (void)release_ms;
    assert(gesture_id == fixture->gesture_id);
    fixture->presentation_generation = presentation_generation;
    return WALLPAPER_NAV_RELEASE_SUBMITTED_READY;
}

static void terminal(
    uint64_t session_epoch, uint32_t gesture_id,
    uint32_t presentation_generation,
    wallpaper_navigation_presentation_result_t result,
    void *context)
{
    footer_fixture_t *fixture = context;
    assert(session_epoch == 7U);
    assert(gesture_id == fixture->gesture_id);
    assert(presentation_generation == fixture->presentation_generation);
    assert(result == WALLPAPER_NAV_PRESENTATION_COMPLETED);
    fixture->data.current_image = &fixture->neighbor;
    fixture->data.current_item_id = 20U;
    fixture->data.focused_index = 1U;
    (void)snprintf(
        fixture->data.title, sizeof(fixture->data.title), "Forest");
    assert(wallpaper_view_render_carousel(
        fixture->screen, &fixture->data, &fixture->callbacks));
}

static void pointer_event(
    lv_obj_t *target, lv_event_code_t code, int32_t x, int32_t y)
{
    fake_lvgl_set_point(x, y);
    assert(lv_obj_send_event(target, code, NULL) == LV_RESULT_OK);
}

static void fixture_open(footer_fixture_t *fixture)
{
    memset(fixture, 0, sizeof(*fixture));
    fake_lvgl_reset();
    fixture->screen = lv_obj_create(NULL);
    fixture->callbacks = (wallpaper_view_callbacks_t){
        .navigation_preview = preview,
        .navigation_release = release_navigation,
        .navigation_presentation_terminal = terminal,
        .context = fixture,
    };
    fixture->data = (wallpaper_view_render_data_t){
        .current_image = &fixture->current,
        .current_item_id = 10U,
        .focused_index = 0U,
        .total_count = 3U,
        .delete_state = APP_UI_WALLPAPER_DELETE_CLOSED,
        .input_enabled = true,
        .mode = WALLPAPER_VIEW_MODE_GALLERY,
    };
    (void)snprintf(
        fixture->data.title, sizeof(fixture->data.title), "Ocean");
    assert(wallpaper_view_render_carousel(
        fixture->screen, &fixture->data, &fixture->callbacks));
    fixture->root = wallpaper_view_surface()->root;
    fixture->footer = fake_lvgl_child_at(fixture->screen, 1U);
    assert(fixture->root != NULL && fixture->footer != NULL);
}

static void fixture_close(footer_fixture_t *fixture)
{
    wallpaper_view_stop();
    lv_obj_delete(fixture->screen);
}

static void horizontal_swipe(footer_fixture_t *fixture, int32_t distance)
{
    pointer_event(fixture->root, LV_EVENT_PRESSED, 200, 200);
    pointer_event(fixture->root, LV_EVENT_PRESSING, 188, 200);
    pointer_event(
        fixture->root, LV_EVENT_PRESSING, 200 - distance, 200);
    pointer_event(
        fixture->root, LV_EVENT_RELEASED, 200 - distance, 200);
}

static void test_footer_is_hidden_until_swipe_settles_then_fades(void)
{
    footer_fixture_t fixture;
    fixture_open(&fixture);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);

    horizontal_swipe(&fixture, 100);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    fake_lvgl_finish_animations();

    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(strcmp(fake_lvgl_label_text(fixture.footer), "Forest  2/3") == 0);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_live_timer_period_ms() ==
           WALLPAPER_VIEW_FOOTER_VISIBLE_MS);

    fake_lvgl_fire_timers();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(fake_lvgl_active_animation_count() == 1U);
    assert(fake_lvgl_all_animations_have_duration(
        WALLPAPER_VIEW_FOOTER_FADE_MS));

    fake_lvgl_finish_animations();
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    fixture_close(&fixture);
}

int main(void)
{
    test_footer_is_hidden_until_swipe_settles_then_fades();
    puts("EEBADGE_WALLPAPER_VIEW_FOOTER_OK cases=1");
    return 0;
}
```

- [ ] **Step 3: Run the focused test and verify the current always-visible footer fails**

Run from the repository root:

```powershell
$footerProjectRoot = (Resolve-Path 'esp32').Path
cmake -S "$footerProjectRoot/tests/host" `
    -B "$footerProjectRoot/.cache/host-tests/app-events" `
    -G 'MinGW Makefiles' `
    "-DEEBADGE_PROJECT_ROOT=$footerProjectRoot"
cmake --build "$footerProjectRoot/.cache/host-tests/app-events" `
    --target wallpaper_view_footer_test
& "$footerProjectRoot/.cache/host-tests/app-events/wallpaper_view_footer_test.exe"
```

Expected: the executable aborts at the first assertion because the footer is visible immediately after initial render.

- [ ] **Step 4: Add the basic view-owned timer and fade implementation**

Add the public timing constants to `wallpaper_view.h`:

```c
#define WALLPAPER_VIEW_FOOTER_VISIBLE_MS 3000U
#define WALLPAPER_VIEW_FOOTER_FADE_MS 180U
```

Add view-private state beside the existing timers in `wallpaper_view.c`:

```c
static lv_timer_t *s_footer_hide_timer;
static bool s_footer_visible;
```

Add this complete helper block immediately after `show()`:

```c
static bool footer_eligible(void)
{
    return valid(s_footer) &&
           s_data.mode == WALLPAPER_VIEW_MODE_GALLERY &&
           !s_data.empty &&
           s_data.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED;
}

static void set_footer_opa(void *object, int32_t value)
{
    lv_obj_set_style_opa((lv_obj_t *)object, (lv_opa_t)value, 0);
}

static void footer_cancel(bool hide_footer)
{
    if (s_footer_hide_timer != NULL) {
        lv_timer_del(s_footer_hide_timer);
        s_footer_hide_timer = NULL;
    }
    if (valid(s_footer)) {
        (void)lv_anim_delete(s_footer, set_footer_opa);
        lv_obj_set_style_opa(s_footer, LV_OPA_COVER, 0);
    }
    if (hide_footer) {
        s_footer_visible = false;
        show(s_footer, false);
    }
}

static void footer_fade_ready(lv_anim_t *animation)
{
    (void)animation;
    s_footer_visible = false;
    if (valid(s_footer)) {
        lv_obj_set_style_opa(s_footer, LV_OPA_COVER, 0);
        show(s_footer, false);
    }
}

static void footer_timeout_cb(lv_timer_t *timer)
{
    if (timer != s_footer_hide_timer) {
        return;
    }
    s_footer_hide_timer = NULL;
    lv_timer_del(timer);
    if (!footer_eligible()) {
        footer_cancel(true);
        return;
    }
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, s_footer);
    lv_anim_set_exec_cb(&animation, set_footer_opa);
    lv_anim_set_values(&animation, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_duration(&animation, WALLPAPER_VIEW_FOOTER_FADE_MS);
    lv_anim_set_ready_cb(&animation, footer_fade_ready);
    if (lv_anim_start(&animation) == NULL) {
        footer_cancel(true);
    }
}

static void footer_show_after_horizontal_settle(void)
{
    footer_cancel(true);
    if (!footer_eligible()) {
        return;
    }
    s_footer_visible = true;
    lv_obj_set_style_opa(s_footer, LV_OPA_COVER, 0);
    show(s_footer, true);
    s_footer_hide_timer = lv_timer_create(
        footer_timeout_cb, WALLPAPER_VIEW_FOOTER_VISIBLE_MS, NULL);
    if (s_footer_hide_timer == NULL) {
        footer_cancel(true);
        return;
    }
    lv_timer_set_repeat_count(s_footer_hide_timer, 1);
}
```

In `handle_final_navigation_event()`, replace the axis update with this block so the old footer is hidden exactly when a horizontal gesture locks:

```c
const bool axis_was_undecided =
    s_drag.axis == WALLPAPER_VIEW_DRAG_UNDECIDED;
const wallpaper_view_drag_axis_t axis =
    wallpaper_view_drag_update(&s_drag, point.x, point.y);
if (axis != WALLPAPER_VIEW_DRAG_HORIZONTAL) {
    return false;
}
if (axis_was_undecided) {
    footer_cancel(true);
}
```

In the legacy `LV_EVENT_PRESSING` branch, replace its horizontal branch with:

```c
if (axis == WALLPAPER_VIEW_DRAG_HORIZONTAL) {
    if (axis_was_undecided) {
        footer_cancel(true);
    }
    return;
}
```

Replace `navigation_finish_active()` with this signature/body:

```c
static void navigation_finish_active(
    const wallpaper_navigation_tuple_t *captured,
    wallpaper_navigation_presentation_result_t result,
    bool promote, bool show_footer_feedback)
{
    if (!navigation_active_matches(captured)) {
        return;
    }
    const wallpaper_runtime_neighbor_t target =
        s_navigation_active.target;
    const wallpaper_navigation_terminal_notification_t notification =
        navigation_terminal_once(captured, result);
    navigation_clear_active();
    navigation_stop_local(promote, &target);
    complete_interaction();
    if (show_footer_feedback) {
        footer_show_after_horizontal_settle();
    }
    navigation_dispatch_terminal(&notification);
}
```

Update its four call sites exactly as follows:

```c
/* navigation_settle_ready() */
navigation_finish_active(
    &captured, WALLPAPER_NAV_PRESENTATION_COMPLETED, true, true);

/* begin_horizontal_settle() animation allocation failure */
navigation_finish_active(
    &captured,
    WALLPAPER_NAV_PRESENTATION_ALLOCATION_FAILED,
    false, true);

/* wallpaper_view_cancel_navigation_presentation() */
navigation_finish_active(&captured, result, promote, false);

/* interrupt_settle_for_new_gesture() */
navigation_finish_active(
    &captured,
    WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED,
    true, true);
```

At the end of `settle_ready()`, after `complete_interaction()`, add:

```c
footer_show_after_horizontal_settle();
```

At the end of `navigation_fail_queued_start()`, after `complete_interaction()`, add:

```c
footer_show_after_horizontal_settle();
```

In `wallpaper_view_present_queued()`, add this immediately after argument validation and before binding/animating a target:

```c
footer_cancel(true);
```

At the start of `wallpaper_view_cancel_navigation_presentation()`, before checking `s_navigation_active.valid`, add:

```c
footer_cancel(true);
```

In `update_view()`, replace the current unconditional gallery footer `show()` call with:

```c
if (!footer_eligible()) {
    footer_cancel(true);
}
show(s_footer, footer_eligible() && s_footer_visible);
```

In `wallpaper_view_cancel_input()`, add this before its early-return guard:

```c
footer_cancel(true);
```

In `wallpaper_view_stop()`, call this before objects are destroyed or nullified:

```c
footer_cancel(true);
```

Reset the Task 1 footer state at the end of `wallpaper_view_stop()`:

```c
s_footer_hide_timer = NULL;
s_footer_visible = false;
```

- [ ] **Step 5: Update the existing round-safe layout expectation**

In `test_wallpaper_layout_contract_is_round_safe()` change only the footer assertion to:

```c
assert((fake_lvgl_flags(footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
```

Do not alter the position, dimensions, status, progress, delete-panel, or empty-state assertions.

- [ ] **Step 6: Run focused and existing interaction tests and verify they pass**

```powershell
$footerProjectRoot = (Resolve-Path 'esp32').Path
cmake --build "$footerProjectRoot/.cache/host-tests/app-events" `
    --target wallpaper_view_footer_test app_interaction_bindings_test
& "$footerProjectRoot/.cache/host-tests/app-events/wallpaper_view_footer_test.exe"
& "$footerProjectRoot/.cache/host-tests/app-events/app_interaction_bindings_test.exe"
```

Expected: `EEBADGE_WALLPAPER_VIEW_FOOTER_OK cases=1` and `EEBADGE_APP_INTERACTION_BINDINGS_OK`.

- [ ] **Step 7: Commit only Task 1 changes**

Because `app_interaction_bindings_test.c` already contains unrelated unstaged work, stage its one footer assertion interactively and reject every other hunk:

```powershell
git add -- esp32/tests/host/wallpaper_view_footer_test.c `
    esp32/tests/host/CMakeLists.txt `
    esp32/tests/host/app-events-host.test.ps1 `
    esp32/tests/host/fakes/include/lvgl.h `
    esp32/tests/host/fakes/fake_lvgl.c `
    esp32/components/ui/apps/wallpaper/wallpaper_view.h `
    esp32/components/ui/apps/wallpaper/wallpaper_view.c
git add -p -- esp32/tests/host/app_interaction_bindings_test.c
git diff --cached --check
git diff --cached --name-status
git commit -m "feat(wallpaper): auto-hide page details after swipe"
```

Before committing, confirm `.superpowers/sdd/progress.md`, `.gitattributes`, `wallpaper_controller.c`, the rebind tests, and the prior Windows-suite plan are not staged.

---

### Task 2: Fence rapid-swipe callbacks and clean lifecycle exits

**Files:**
- Modify: `esp32/tests/host/wallpaper_view_footer_test.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`

**Interfaces:**
- Consumes: Task 1 footer timer/fade helpers and fake LVGL deleted-timer/captured-animation callback facilities.
- Produces: monotonic `s_footer_generation`/`s_active_footer_generation` fencing that makes old callbacks harmless.

- [ ] **Step 1: Add the failing rapid-swipe, stale-callback, vertical, cancel, and stop test**

Add this helper and test before `main()` in `wallpaper_view_footer_test.c`:

```c
static void finish_rebound(footer_fixture_t *fixture)
{
    horizontal_swipe(fixture, 40);
    fake_lvgl_finish_animations();
    assert((fake_lvgl_flags(fixture->footer) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
}

static void test_footer_rearms_and_rejects_stale_callbacks(void)
{
    footer_fixture_t fixture;
    fixture_open(&fixture);
    finish_rebound(&fixture);

    fake_lvgl_capture_next_deleted_timer();
    pointer_event(fixture.root, LV_EVENT_PRESSED, 200, 200);
    pointer_event(fixture.root, LV_EVENT_PRESSING, 188, 200);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    pointer_event(fixture.root, LV_EVENT_RELEASED, 188, 200);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
    assert(fake_lvgl_live_timer_count() == 1U);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) == 0U);

    fake_lvgl_fire_timers();
    assert(fake_lvgl_capture_active_animation_callbacks() == 1U);
    pointer_event(fixture.root, LV_EVENT_PRESSED, 200, 200);
    pointer_event(fixture.root, LV_EVENT_PRESSING, 188, 200);
    pointer_event(fixture.root, LV_EVENT_RELEASED, 188, 200);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_captured_animation_callbacks();
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);

    wallpaper_view_cancel_input();
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert(fake_lvgl_live_timer_count() == 0U);

    pointer_event(fixture.root, LV_EVENT_PRESSED, 200, 200);
    pointer_event(fixture.root, LV_EVENT_PRESSING, 200, 212);
    pointer_event(fixture.root, LV_EVENT_RELEASED, 200, 212);
    fake_lvgl_finish_animations();
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert(fake_lvgl_live_timer_count() == 0U);

    finish_rebound(&fixture);
    wallpaper_view_stop();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 0U);
    lv_obj_delete(fixture.screen);
}

static void test_ineligible_states_hide_only_the_footer(void)
{
    footer_fixture_t fixture;
    fixture_open(&fixture);
    finish_rebound(&fixture);
    lv_obj_t *status = fake_lvgl_child_at(fixture.screen, 2U);
    assert(status != NULL);

    fixture.data.status_visible = true;
    (void)snprintf(
        fixture.data.status, sizeof(fixture.data.status), "Uploading");
    assert(wallpaper_view_render_carousel(
        fixture.screen, &fixture.data, &fixture.callbacks));
    assert((fake_lvgl_flags(status) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) == 0U);

    fixture.data.empty = true;
    assert(wallpaper_view_render_carousel(
        fixture.screen, &fixture.data, &fixture.callbacks));
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert((fake_lvgl_flags(status) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);

    fixture.data.empty = false;
    fixture.data.mode = WALLPAPER_VIEW_MODE_PREVIEW;
    assert(wallpaper_view_render_carousel(
        fixture.screen, &fixture.data, &fixture.callbacks));
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);

    fixture.data.mode = WALLPAPER_VIEW_MODE_GALLERY;
    fixture.data.delete_state = APP_UI_WALLPAPER_DELETE_REVEALED;
    assert(wallpaper_view_render_carousel(
        fixture.screen, &fixture.data, &fixture.callbacks));
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    fixture_close(&fixture);
}
```

Update `main()` to execute all three cases and report `cases=3`:

```c
int main(void)
{
    test_footer_is_hidden_until_swipe_settles_then_fades();
    test_footer_rearms_and_rejects_stale_callbacks();
    test_ineligible_states_hide_only_the_footer();
    puts("EEBADGE_WALLPAPER_VIEW_FOOTER_OK cases=3");
    return 0;
}
```

- [ ] **Step 2: Run the focused test and verify the stale deleted timer can cancel the new cycle**

```powershell
$footerProjectRoot = (Resolve-Path 'esp32').Path
cmake --build "$footerProjectRoot/.cache/host-tests/app-events" `
    --target wallpaper_view_footer_test
& "$footerProjectRoot/.cache/host-tests/app-events/wallpaper_view_footer_test.exe"
```

Expected: the stale-timer assertion fails because Task 1 only compares the callback timer pointer, while the fake replays the old callback through the new live timer.

- [ ] **Step 3: Add monotonic generation fencing to timer and fade callbacks**

Add state beside the Task 1 footer fields:

```c
static uint32_t s_footer_generation;
static uint32_t s_active_footer_generation;
```

Add the generator:

```c
static uint32_t next_footer_generation(void)
{
    ++s_footer_generation;
    if (s_footer_generation == 0U) {
        ++s_footer_generation;
    }
    return s_footer_generation;
}
```

Change `footer_cancel()` to clear only the active identity after deleting timer/animation:

```c
s_active_footer_generation = 0U;
```

Replace the fade completion callback with:

```c
static void footer_fade_ready(lv_anim_t *animation)
{
    const uint32_t generation =
        (uint32_t)(uintptr_t)lv_anim_get_user_data(animation);
    if (generation == 0U ||
        generation != s_active_footer_generation) {
        return;
    }
    s_active_footer_generation = 0U;
    s_footer_visible = false;
    if (valid(s_footer)) {
        lv_obj_set_style_opa(s_footer, LV_OPA_COVER, 0);
        show(s_footer, false);
    }
}
```

Replace the beginning of `footer_timeout_cb()` with this identity check and attach the same generation to the fade animation:

```c
static void footer_timeout_cb(lv_timer_t *timer)
{
    const uint32_t generation =
        (uint32_t)(uintptr_t)lv_timer_get_user_data(timer);
    if (timer != s_footer_hide_timer || generation == 0U ||
        generation != s_active_footer_generation) {
        return;
    }
    s_footer_hide_timer = NULL;
    lv_timer_del(timer);
    if (!footer_eligible()) {
        footer_cancel(true);
        return;
    }
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, s_footer);
    lv_anim_set_exec_cb(&animation, set_footer_opa);
    lv_anim_set_values(&animation, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_duration(&animation, WALLPAPER_VIEW_FOOTER_FADE_MS);
    lv_anim_set_ready_cb(&animation, footer_fade_ready);
    lv_anim_set_user_data(
        &animation, (void *)(uintptr_t)generation);
    if (lv_anim_start(&animation) == NULL) {
        footer_cancel(true);
    }
}
```

In `footer_show_after_horizontal_settle()`, allocate the identity before creating the timer and pass it as timer user data:

```c
const uint32_t generation = next_footer_generation();
s_active_footer_generation = generation;
s_footer_visible = true;
lv_obj_set_style_opa(s_footer, LV_OPA_COVER, 0);
show(s_footer, true);
s_footer_hide_timer = lv_timer_create(
    footer_timeout_cb, WALLPAPER_VIEW_FOOTER_VISIBLE_MS,
    (void *)(uintptr_t)generation);
```

In `wallpaper_view_stop()`, reset `s_active_footer_generation` to zero but leave `s_footer_generation` monotonic across rebuilds so a captured callback from a destroyed view cannot collide with the next visit.

- [ ] **Step 4: Run focused host, complete host, and Wallpaper architecture tests**

```powershell
$footerProjectRoot = (Resolve-Path 'esp32').Path
cmake --build "$footerProjectRoot/.cache/host-tests/app-events" `
    --target wallpaper_view_footer_test app_interaction_bindings_test
& "$footerProjectRoot/.cache/host-tests/app-events/wallpaper_view_footer_test.exe"
& "$footerProjectRoot/.cache/host-tests/app-events/app_interaction_bindings_test.exe"
& 'esp32/tests/run-tests.ps1' -Suite host
& 'esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1'
```

Expected: focused output reports `cases=3`; interaction bindings, host suite, and single-owner architecture test all pass.

- [ ] **Step 5: Commit Task 2**

```powershell
git add -- esp32/tests/host/wallpaper_view_footer_test.c `
    esp32/components/ui/apps/wallpaper/wallpaper_view.c
git diff --cached --check
git diff --cached --name-status
git commit -m "test(wallpaper): fence page-details visibility lifecycle"
```

---

### Task 3: Full firmware verification and handoff

**Files:**
- Verify only; no source file is added or modified by this task.

**Interfaces:**
- Consumes: the two passing implementation commits from Tasks 1 and 2.
- Produces: fresh test and build evidence for the existing `eebadge_v1` target.

- [ ] **Step 1: Run whitespace, focused host, and full firmware test checks**

```powershell
git diff --check
$footerProjectRoot = (Resolve-Path 'esp32').Path
& "$footerProjectRoot/.cache/host-tests/app-events/wallpaper_view_footer_test.exe"
& 'esp32/tests/run-tests.ps1' -Suite all
```

Expected: no `git diff --check` diagnostics, `EEBADGE_WALLPAPER_VIEW_FOOTER_OK cases=3`, and `EEBADGE_TESTS_OK suite=all count=34 failures=0` (or a larger count if the new focused host executable is discovered through an existing suite wrapper).

- [ ] **Step 2: Build the production board firmware**

```powershell
& 'esp32/tools/build.ps1' -Board eebadge_v1
```

Expected: exit code 0 and one final `EEBADGE_BUILD_OK board=eebadge_v1` line containing the application path, size, and SHA-256.

- [ ] **Step 3: Audit branch and staging boundaries**

```powershell
git status --short --branch
git log -4 --oneline
git diff --name-only
git diff --cached --name-only
```

Expected: still on `codex/integrate-main-dev-hybrid`; no staged files remain; the pre-existing rebind and progress-file changes remain present but uncommitted; no build or cache artifact is tracked.

- [ ] **Step 4: Report the result without external integration actions**

Report the two implementation commit IDs, focused/complete test results, `eebadge_v1` artifact size and SHA-256, and the preserved dirty files. Do not push, merge, flash, or change the Draft PR.
