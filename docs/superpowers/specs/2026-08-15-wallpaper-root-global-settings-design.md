# Wallpaper Root and Global Settings Design

## Goal

Make Wallpaper the product root module and the only wallpaper rendering
implementation. The startup surface and the Launcher management entry share one
typed state, cache, animation runtime, and native LVGL image pipeline. A single
global Settings Sheet opens from a top-edge downward gesture on the root,
Launcher, and every app, then closes back to the exact page and state that was
underneath it.

## Product Behavior

### Wallpaper browse mode

- Startup ends at the resident page named `wallpaper`.
- Browse mode is the default full-screen surface. It shows the selected
  wallpaper using native `lv_image` objects and has no management chrome.
- Horizontal swipes select the previous or next wallpaper through the existing
  typed carousel commands and acknowledgements.
- A bottom-edge upward swipe pushes Launcher.
- Browse mode replaces the independent `home` page. There is no second Home
  wallpaper controller, cache, selection, or animation player.

### Wallpaper management mode

- The Launcher descriptor named `Wallpaper` opens the page
  `wallpaper_manage` with the existing leftward app transition.
- Management mode uses the same Wallpaper runtime, current selection, decoded
  descriptors, animation player, and three-slot cache as browse mode.
- Management-only controls provide upload/radio status, delete reveal, animated
  preview, rebind, and progress feedback.
- Popping management mode returns to Launcher. It does not reset the selected
  wallpaper or rebuild an independent cache.
- A vertical downward gesture that starts outside the global top-edge region
  retains the existing delete-reveal behavior.

### Global settings

- A transparent top-edge sensor and the Settings Sheet live on
  `lv_layer_top()`, outside the page-manager stack.
- A downward gesture starting in the reserved top-edge region opens the same
  settings panel over Wallpaper browse mode, Wallpaper management mode,
  Launcher, Weather, Pomodoro, Codex Usage, and future registered apps.
- Closing the sheet reveals the exact prior page. It must not call that app's
  `activate`, `deactivate`, `build`, or `destroy` hooks.
- Brightness, volume, battery status, Bluetooth management, and power controls
  remain the contents of the existing Home settings panel, renamed as a global
  settings panel.
- While the sheet is visible, its full-screen capture surface owns input and the
  covered page is obscured. Wallpaper animation presentation pauses without
  dropping decoded frames or catalog state and resumes after the sheet closes.
- The existing rebind modal outranks the sheet. When the modal is visible, the
  top-edge sensor is disabled and the modal remains the sole input owner.

## Selected Architecture

The implementation uses a shared Wallpaper core with two presentations. This
keeps normal page-manager back-stack behavior without retaining two wallpaper
implementations.

### `wallpaper_runtime`

The existing Wallpaper controller becomes the sole adapter between
`task_wallpaper` typed messages and UI presentation. It owns:

- the latest accepted state sequence and request sequence;
- previous/current/next item identities and descriptors;
- the three-slot bounded materialization cache;
- selected item, transition acknowledgement, and command retry state;
- the animation player, borrowed frame token, and retirement state;
- catalog and radio epochs, without coupling radio lifetime to presentation.

Only this runtime accepts `APP_UI_STATE_WALLPAPER`. Presentation objects render
snapshots from it and send typed intents back through it.

### `wallpaper_surface`

A focused native LVGL renderer is shared by browse and management modes. It
owns two `lv_image` objects for current/incoming slide transitions and, when an
animated descriptor is active, the frame image and draw-completion retirement
token. Its public operations cover build, destroy, render snapshot, begin
slide, apply semantic acknowledgement, set obscured, and stop.

On ESP32 it must call `lv_image_create()` and `lv_image_set_src()` exactly like
the current Home renderer. It must not register a BSP RGB565 pre-submit
callback. Normal LVGL z-order draws management labels and controls above the
images.

The following legacy path is removed:

- plain transparent `lv_obj` objects pretending to be images;
- `bsp_display_set_rgb565_pre_submit_callback()` ownership by Wallpaper;
- per-row disc clipping and `copy_rect_under_nonzero` composition during LCD
  submission;
- per-flush RGB565 byte swapping on the LVGL/display task.

Stored custom descriptors are normalized to the LVGL-expected RGB565 byte order
during materialization or decode, never in the display submission callback.

### Browse presentation

The browse page descriptor and its files live under `apps/wallpaper/`, not
`pages/ui_page_home*`. It binds the shared surface, bottom Launcher navigation,
and horizontal carousel gestures. It is registered as the resident root
`wallpaper`.

### Management presentation

The existing Wallpaper view is reduced to management chrome and management
gesture semantics around the shared surface. Its page is registered as
`wallpaper_manage`, while the Launcher app descriptor remains `Wallpaper`.
Entering management mode attaches to an already-warm runtime. Leaving it drops
only management widgets and radio ownership requested by that presentation;
it does not discard browse playback or the catalog.

### Global Settings Sheet

`ui_global_settings_sheet` owns the persistent top-layer edge sensor, sheet,
capture surface, and panel. The closed sensor covers only the configured
top-edge band. Once a press begins there, the sensor retains the sequence until
release or cancellation. On axis lock it starts the existing
`lv_lib_sheet` drag. An open or dragging sheet enables full-screen capture.

The top-edge band is a reserved system-gesture region. A press starting in that
band is consumed even if it never becomes a drag; app controls must not rely on
tap input in that band.

The global sheet reports obscured/unobscured through a presentation observer.
The active Wallpaper presentation pauses animation presentation. Other apps
remain built and keep their local state; they receive no navigation lifecycle
transition.

## Gesture Ownership

For each press sequence, ownership is exclusive and ordered as follows:

1. rebind or other global modal;
2. an already-open Settings Sheet or a settings control;
3. a press that started in the global top-edge band and locks downward;
4. management delete reveal for non-top vertical gestures;
5. bottom-edge upward Launcher navigation on browse mode;
6. horizontal Wallpaper carousel navigation;
7. page-local gestures;
8. tap.

The 12-pixel axis lock remains common to all routes. `PRESS_LOST`, input reset,
cancel, page transition, and modal appearance cancel the current owner and
leave both the sheet and Wallpaper surface in a settled state. A press may
never transfer from the global settings owner to delete after axis lock.

## Navigation and Lifecycle

- Startup: `startup -> goto_root("wallpaper")`.
- Root to Launcher: bottom-edge upward swipe, `push("launcher", UP)`.
- Launcher to ordinary app: `push(app, LEFT)`.
- Launcher to Wallpaper management: `push("wallpaper_manage", LEFT)`.
- Management back: `pop(RIGHT)` to Launcher.
- Launcher downward exit: `pop(DOWN)` to resident Wallpaper root.
- An app with no back-stack fallback navigates to root `wallpaper`, never
  `home`.

The resident Wallpaper root keeps its LVGL screen, but only the visible
presentation owns active drawing. Page-manager transition completion and
Settings Sheet visibility both participate in the obscured state so that a
hidden animation cannot keep invalidating the display.

## Data Flow

1. `task_wallpaper` publishes a typed carousel state with catalog and radio
   epochs.
2. `ui_poll_timer` sends it once to the Wallpaper runtime and the rebind modal.
3. The runtime rejects stale sequence numbers and reconciles the three-slot
   cache.
4. The visible presentation obtains an immutable render snapshot referencing
   runtime-owned descriptors.
5. The shared surface updates native `lv_image` sources and starts LVGL-native
   transitions.
6. Gesture intents become typed commands. Visual selection commits only after
   the matching semantic acknowledgement.
7. Runtime catalog changes refresh both presentations' next attachment without
   duplicating cache entries.

The Settings Sheet does not enter this business-data path except for an
obscured flag. Settings changes continue through `svc_settings` and existing
settings notifications.

## Failure and Recovery Semantics

- If a native image object cannot be allocated, the active presentation shows
  `Wallpaper unavailable`, remains navigable, and may retry on the next clean
  presentation build. Runtime catalog state is preserved.
- Descriptor materialization failure marks only that slot failed. The current
  stable selection remains visible; failed neighbors cannot be committed.
- A command-post failure rolls back the pending visual transition immediately.
  A posted command without acknowledgement times out through the existing
  bounded retry/rollback contract.
- An animation frame remains borrowed until its owning image receives
  `DRAW_POST`, deletion, or the bounded retirement timeout. A sibling image may
  not release it.
- If global Settings Sheet construction fails, the current page remains fully
  usable and the top-edge sensor may retry construction on a later press. It
  must not leave an invisible full-screen capture object.
- Cancellation while dragging the sheet restores the nearest valid endpoint
  and releases global capture exactly once.
- Opening a modal while settings is open closes or settles settings first, then
  transfers capture to the modal without forwarding the same press.
- Management radio or storage failure is shown in management chrome and does
  not replace or clear the root wallpaper selection.

## Test Design

### Host behavior tests

- Prove browse and management presentations reference the same runtime catalog,
  selected item, descriptors, and cache generation.
- Prove both presentations create native `lv_image` objects and use
  `lv_image_set_src`; no ESP-only plain-object substitution remains.
- Prove entering management from Launcher displays the warm current descriptor
  without a second materialization and returns to Launcher on pop.
- Prove returning from another app restores the resident Wallpaper root without
  rebuilding or changing selection.
- Exercise global settings from Wallpaper root, Launcher, Wallpaper management,
  Weather, Pomodoro, and Codex Usage; close must restore the same current page
  and widget state.
- Verify top-edge downward input opens settings in management mode, while the
  same downward movement from the center enters delete reveal.
- Verify modal, settings, delete, Launcher, carousel, page-local, and tap
  priority with one owner and one release for press, lost, reset, and cancel.
- Verify settings controls cannot leak gestures to the covered app.
- Verify animation pauses while obscured and resumes with no leaked or reused
  frame tokens.
- Verify allocation, materialization, post, timeout, and sheet-build failures
  follow the recovery rules above.

### Architecture contracts

- `ui_page_home*` is absent and `wallpaper` is the registered resident root.
- `wallpaper_manage` is the Launcher Wallpaper page.
- Wallpaper production code contains no
  `bsp_display_set_rgb565_pre_submit_callback` call and no
  `copy_rect_under_nonzero` display path.
- Browse and management include the same shared native surface module.
- The Settings Sheet exists once on `lv_layer_top()` and is not copied into
  individual app source files.
- Navigation fallbacks target `wallpaper`, not `home`.
- The single 12-pixel axis-lock and gesture-priority order remain statically
  enforced.

### Full verification

- Fresh host, architecture, BSP, workflow, porting, and aggregate suites pass.
- V1 and S3 build serially from clean profile-specific build directories with
  pinned ESP-IDF 5.5.4.
- Both manifests bind the final commit, correct build root, and current source
  digest.
- Static gates find no unmerged paths, conflict markers, stale `home`
  navigation, or Wallpaper pre-submit compositor registration.

### Hardware acceptance

- On V1, compare ten static-wallpaper swipes in browse and management modes.
  Management p95 frame time must be within 5 ms of browse p95 after the first
  materialization, and no steady-state frame may exceed 100 ms.
- Logs must contain no `EEBADGE_WALLPAPER_COMPOSE` events because the compositor
  no longer exists.
- Touch must demonstrate top-edge settings on root, Launcher, and each app;
  center-down delete in management; bottom-up Launcher on root; horizontal
  carousel in both Wallpaper modes; and exact-page restoration after settings.
- Animated wallpaper, BLE upload/rebind, brightness/volume persistence, both
  touch controllers, display signal integrity, and power behavior remain in the
  physical NOT-RUN list until explicitly exercised on each board.

## Scope Boundaries

- Wallpaper BLE protocol bytes, Storage Info, repository transaction semantics,
  Owner/rebind journal, dynamic capacity, partition layouts, NVS ownership, and
  board profiles do not change.
- The page-manager four-field descriptor ABI does not change.
- Launcher visuals and unrelated app business behavior do not change.
- This work does not implement the currently stubbed hardware power-off path.
