# Pomodoro Progress Animation Fix Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Restore the Pomodoro main progress ring's 180 ms ease-out transition when its displayed progress changes.

**Architecture:** Keep Domain timing, Controller ownership, the persistent View tree, and Simulator sources unchanged. The View continues to calculate the same remaining-time percentage, but delegates changed main-ring values to the existing `pomodoro_animation` layer and stops that animation before destroying the owned LVGL object.

**Tech Stack:** ESP-IDF 5.5.4, LVGL 9, C17, PowerShell host tests.

## Global Constraints

- Work only in `C:\EEBadge-fw` on `feature/eebadge-firmware-port`.
- Do not modify `C:\Users\landin\Desktop\kingham\EEPaki\simulator`.
- Do not change Pomodoro Domain timing, Controller commands, View geometry, copy, colors, settings, hold-exit behavior, or page lifecycle.
- Preserve the existing `pomodoro_animation_progress(lv_obj_t *, int32_t)` contract: 180 ms, `lv_anim_path_ease_out`.
- Avoid restarting an identical main-ring target during unrelated state or hold updates.
- Stop the owned main-ring animation before deleting the View.
- Use strict RED/GREEN TDD and retain the regression test.
- Do not erase NVS or storage; any device update must use the normal three-image flash path only.
- Do not push any remote branch.

---

### Task 1: Restore Main-Ring Animation Delegation

**Files:**
- Modify: `esp32/tests/host/pomodoro_view_test.c`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_view.h`
- Modify: `esp32/components/ui/apps/pomodoro/pomodoro_view.c`
- Verify: `esp32/components/ui/animations/pomodoro/pomodoro_animation.c`
- Update: `.superpowers/sdd/progress.md`
- Create: `.superpowers/sdd/pomodoro-progress-animation-fix-report.md`

**Interfaces:**
- Consumes: `void pomodoro_animation_progress(lv_obj_t *arc, int32_t value)`
- Consumes: `void pomodoro_animation_stop(lv_obj_t *arc)`
- Produces: unchanged public `pomodoro_view_create`, `pomodoro_view_update`, and `pomodoro_view_destroy` interfaces.

- [x] **Step 1: Write the failing host regression**

Extend the existing animation test doubles with call counters, the last arc, and the last target. Add assertions which:

1. Reset the spy after the initial/default render.
2. Update a 10-second running state from 10 seconds to 9 seconds.
3. Require exactly one `pomodoro_animation_progress` call targeting `90`.
4. Repeat an unrelated update with the same target and require no additional animation call.
5. Destroy the View and require exactly one `pomodoro_animation_stop` call for the main arc.

The test double must still call `lv_arc_set_value` so existing rendered-value assertions remain meaningful.

- [x] **Step 2: Run the focused test and verify RED**

Run:

```powershell
cmake --build esp32/tests/host/build --target pomodoro_view_test_run
```

Expected: the new assertion fails because `pomodoro_view_update` directly calls `lv_arc_set_value` and `pomodoro_view_destroy` does not call `pomodoro_animation_stop`.

- [x] **Step 3: Implement the minimal View fix**

In `pomodoro_view_t`, store the last main-ring target and whether it is initialized. In `pomodoro_view_update`, call `pomodoro_animation_progress` only when the calculated target differs from the stored target, then store it. In `pomodoro_view_destroy`, call `pomodoro_animation_stop` for a valid `main_arc` before deleting the surface.

Replace only the main-ring direct value assignment. Hold progress remains direct and unchanged.

- [x] **Step 4: Verify GREEN and regressions**

Run:

```powershell
cmake --build esp32/tests/host/build --target pomodoro_view_test_run
& .\esp32\tests\run-tests.ps1
git diff --check
```

Expected:

- focused Pomodoro View test passes;
- full suite reports `EEBADGE_TESTS_OK suite=all count=18 failures=0`;
- `git diff --check` exits zero.

- [x] **Step 5: Commit locally**

Commit only the plan, test, View, and architecture/report changes required by this bug fix. Use a subject without `codex` or `agent`. Do not push.

- [ ] **Step 6: Independent review, clean build, and normal device update**

After an independent task review approves spec compliance and code quality:

```powershell
& .\esp32\tools\build.ps1 -Clean
& .\esp32\tools\doctor.ps1 -Port COM3
& .\esp32\tools\flash.ps1 -Port COM3
```

Audit the flash write set as `0x0`, `0x8000`, and `0x10000` only, capture bounded boot logs, stop all helpers, and request physical confirmation of the smooth main-ring transition.
