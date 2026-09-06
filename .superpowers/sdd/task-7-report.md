# Task 7 Report: Remove legacy Home, Settings page, and compositor paths

## Result

Task 7 removes the unregistered legacy Home page/panel/wallpaper stack, the
duplicate Settings page facade, and the retired RGB565 pre-submit compositor.
The production UI now has one resident `wallpaper` root, one
`wallpaper_manage` app, one shared `wallpaper_runtime`/`wallpaper_surface`
presentation path, and one global Settings sheet/panel owner.

No Task 8 IDF, fresh-cache, firmware, or board build was run in this task.

## Baseline architecture RED matrix

The complete architecture suite was run before implementation and reported
13 PASS / 5 FAIL:

| Gate | RED evidence | Current contract |
| --- | --- | --- |
| `component-layering.test.ps1` | Required Controller to own direct BSP images | `wallpaper_runtime` owns the bounded BSP image lifecycle |
| `display-performance.test.ps1` | Required retired RGB565 compositor behavior | Three native LVGL image surfaces with a paced three-slot runtime |
| `launcher-wallpaper-layering.test.ps1` | Expected diagnostic autostart and Home fallback | Direct Wallpaper startup, Wallpaper root fallback, legacy paths absent |
| `wallpaper-value-contract.test.ps1` | Looked for the old three-entry cache in Controller | Runtime owns the typed three-slot cache and frame tokens |
| `weather-ui-contract.test.ps1` | Required fallback to `home` | Weather returns to resident `wallpaper` root |

## TDD evidence

1. Added absent-path and retired-compositor contracts to
   `home-navigation-contract.test.ps1` and
   `launcher-wallpaper-layering.test.ps1` before deleting production files.
2. Ran the focused architecture gates and observed RED for
   `pages/ui_page_home.c` still existing.
3. Expanded the compositor-token prohibition across production and observed
   RED for `bsp_display_set_rgb565_pre_submit_callback` before removing the
   retired BSP hook.
4. After migration, `ui-assets.test.ps1` went RED because it still assigned
   built-in registry resolution to Controller. The gate was moved to Runtime
   and rerun GREEN.
5. The migrated Launcher host test initially went RED after clicking a stale
   button object rebuilt by the carousel. The test now verifies
   `lv_indev_wait_release` and reacquires the current button before the next
   interaction; the focused test then passed.

## Implementation

Deleted production legacy sources:

- `ui_page_home.c/.h`
- `ui_page_home_wallpaper.c/.h`
- `ui_page_home_panel.c/.h`
- `ui_page_settings.c/.h`
- `wallpaper_rgb565_blit.c/.h`
- the now-empty UI `Kconfig` whose only option was diagnostic autostart

Deleted superseded host targets that compiled the retired implementations:

- `wallpaper_rgb565_blit_test.c`
- `home_wallpaper_test.c`
- `settings_navigation_test.c`

Production registration and startup changes:

- Removed all legacy sources and host targets from CMake.
- Removed the old Settings page registration.
- Removed the five-second diagnostic autostart/configuration path; startup now
  enters `wallpaper` directly.
- Removed the retired BSP RGB565 pre-submit callback type, registration API,
  state, and invocation. The physical circular display mask and all BSP
  render/flush/TE diagnostics remain intact.
- Reworked `home_navigation_test.c` to test the production Launcher carousel,
  click suppression, selected-app push, and NOT_FOUND pop fallback to the
  resident `wallpaper` root.

Architecture gates now enforce the current Wallpaper root/manage/runtime/
surface/global-settings design. In particular,
`launcher-wallpaper-layering.test.ps1` is included and closes the second-panel
owner gap by requiring the single global Settings sheet to be the only panel
creator call site.

Documentation was updated in the ESP32 README, UI README, firmware architecture,
and hybrid integration handover. Frozen BLE and repository contract documents
were not changed.

## Verification

Final verification was rerun after the last production/gate edit:

```text
powershell -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite all
EEBADGE_TESTS_OK suite=all count=32 failures=0
```

The aggregate result includes:

- Architecture: 18/18 PASS
- BSP: 4/4 PASS
- Host: full host configure/build/run PASS, including Wallpaper root/runtime/
  surface, global Settings, Launcher navigation, and balanced app allocations
- Porting: 4/4 PASS
- Workflow: 4/4 PASS

Focused host evidence includes:

```text
EEBADGE_WALLPAPER_ROOT_OK root=resident cache=shared gesture=12px
EEBADGE_GLOBAL_SETTINGS_SHEET_OK layer=top panel=shared restore=in-place
EEBADGE_HOME_NAVIGATION_OK root=wallpaper launcher=return+carousel
EEBADGE_APP_INTERACTION_BINDINGS_OK apps=4 wallpaper_peak=3 wallpaper_alloc=158 wallpaper_free=158 gesture=12px/220ms
```

Static integrity checks:

- `git diff --check`: clean (only Git CRLF conversion notices)
- `git ls-files -u`: empty
- conflict-marker scan under `esp32` and `docs`: empty
- production scan for legacy Home/Settings/RGB565/pre-submit/autostart symbols:
  empty
- one `ui_settings_panel_create(...)` call site remains, in
  `ui_global_settings_sheet.c`; the definition and declaration are not owners

## Self-review

- Scope is deletion/migration only; no BLE protocol, repository, storage, or
  board-profile behavior was modified.
- BSP changes are limited to the demonstrably unused retired pre-submit
  callback. The circular mask and display diagnostics remain present and pass
  the BSP/display gates.
- Removing the two additional dead host tests does not remove current behavior
  coverage: `wallpaper_root_test`, `wallpaper_runtime_test`,
  `wallpaper_surface_test`, `global_settings_sheet_test`, and the rewritten
  Launcher navigation test cover their replacements.
- The historical filename `home_navigation_test.c` remains only as a test target
  name; it now exercises the current Wallpaper-root navigation contract.
- Parent-owned `.superpowers/sdd/progress.md` was not edited by Task 7 and must
  remain unstaged/uncommitted.

## Independent review fix (0 critical / 3 important)

The first independent review failed Task 7 with three important findings. The
follow-up uses a separate fix commit and does not modify production behavior.

### I1: contradictory legacy architecture text

RED evidence:

- the new documentation gate first rejected `goto_root("home")`;
- after the first cleanup pass, the expanded gate rejected the remaining
  `after the Controller resolves ...` cache-owner wording;
- the first full architecture rerun then exposed a second stale gate in
  `project-structure.test.ps1` that still required
  `Wallpaper Controller -> public BSP animation API`.

GREEN contract:

- `wallpaper` is the sole resident root and NOT_FOUND fallback target;
- resident-root `did_hide` detaches only the current drawing surface;
- the shared Runtime retains the image cache, animation player, and frame
  tokens, and is the only UI caller of the public BSP static/animation APIs;
- detach retires a surface-borrowed frame through the surface draw-complete
  callback before removing that surface's callbacks;
- architecture, handover, ESP32 README, and UI README contain none of the
  rejected old ownership/root tokens.

### I2: Settings panel owner gate was not global

The gate now scans every production UI `.c` file, excludes the panel function
definition, and requires exactly one call in
`pages/ui_global_settings_sheet.c`. A temporary mutation fixture adds a second
production call and must be rejected by the same assertion. The focused gate
reports `settings=global+sole+mutation`.

### I3: Launcher integration coverage was over-deleted

The architecture coverage gate went RED on the first absent integration case,
`test_invalid_state_does_not_fallback`. The restored host integration tests run
the production Launcher and verify:

- `ESP_ERR_INVALID_STATE` does not fall back to the root;
- an active page transition blocks click and gesture navigation;
- a one-app carousel does not move and its swipe cannot click through;
- the reverse vertical gesture consumes the trailing click;
- duplicate release performs navigation exactly once;
- rightward page-transition geometry uses the runtime display width.

Focused host output:

```text
EEBADGE_HOME_NAVIGATION_OK root=wallpaper fallback=not-found-only transition=fenced single=stable vertical=consumed release=once geometry=runtime
```

No Launcher production bug was exposed; the defect was missing executable
coverage after the legacy-host-test deletion. The full architecture rerun after
updating the stale project-structure gate passed 18/18. The final aggregate
rerun passed `EEBADGE_TESTS_OK suite=all count=32 failures=0`.
