# Launcher Root and Single Wallpaper Design

## Status and Supersession

This design is the approved correction to the implementation at
`d5c3627`. It supersedes the product and architecture decisions in
`2026-08-15-wallpaper-root-global-settings-design.md` without rewriting that
historical document.

The implementation at `d5c3627` is wrong for the current requirement in two
material ways: it registers Wallpaper as the resident root, and it exposes the
same feature through separate `wallpaper` browse and `wallpaper_manage`
management presentations. The correction makes Launcher the only default and
resident root, and makes the Launcher Wallpaper entry the only way to create
and run one Wallpaper page.

## Goal

- Startup finishes at Launcher. Launcher is the only resident root page.
- The Launcher descriptor named `Wallpaper` opens one page named `wallpaper`.
- Wallpaper catalog requests, cache materialization, animation playback, and
  image refresh begin only after that page is entered.
- The single Wallpaper page uses the original Home native LVGL refresh model:
  real `lv_image` widgets, `lv_image_set_src()`, normal LVGL invalidation and
  rendering, and draw-completion-based frame retirement.
- A downward gesture starting at the top edge opens the existing global
  brightness/volume Settings Sheet on Launcher and every app.
- A downward gesture starting outside the top edge opens the delete menu only
  on Wallpaper.
- Back from Wallpaper returns to Launcher without changing the Launcher item
  that was selected when Wallpaper was opened.

## Product Behavior

### Launcher root

The navigation path is:

```text
startup -> launcher (resident root)
launcher -> wallpaper / weather / pomodoro / codex_usage
app back -> launcher at the same selected item
```

Launcher is both the default visible page after startup and the resident root
registered with the page manager. It is not reached through a Wallpaper page,
and it has no downward navigation to a second root. Its existing carousel and
app selection remain unchanged. Pushing an app records the selected Launcher
item; popping the app restores that same selection. A registry-size change may
clamp an invalid selection, but ordinary app entry and return may not reset it
to index zero.

### Single Wallpaper page

The Wallpaper app descriptor points to the page name `wallpaper`. There is no
page named `wallpaper_manage`, no background Wallpaper root, and no browse
presentation. The one page contains the existing gallery, horizontal
selection, animated preview, upload/radio status, rebind feedback, and delete
menu behavior.

Opening Wallpaper from Launcher performs the first UI-side Wallpaper work for
that visit. It creates the native image widgets, initializes the page-scoped
runtime, posts a fresh typed catalog request, and begins bounded cache warming
when the corresponding state arrives. Leaving the page stops animation,
cancels timers and pending visual transactions, clears image sources, releases
decoded images and borrowed frames, and deinitializes the page-scoped runtime.
Re-entering Wallpaper starts a fresh visit and requests the current catalog
again.

The business task may continue to own authoritative catalog, selection,
storage, radio, and delete state outside the page. UI messages received while
the Wallpaper page is inactive must not initialize its runtime, materialize an
image, create a player, or refresh an image. The independent rebind modal may
still observe the minimal typed radio/rebind state it needs; that observation
must not construct the Wallpaper page runtime or cache.

### Native LVGL refresh behavior

The sole Wallpaper view follows the original repository Home renderer's
display path:

1. Create actual image widgets with `lv_image_create()` for the current,
   incoming, and animated-frame roles needed by the one page.
2. Bind a durable static or cover descriptor with `lv_image_set_src()`.
3. Let the setter's normal LVGL invalidation schedule rendering. When an
   already-bound descriptor's pixels are intentionally reused in place,
   explicitly call `lv_obj_invalidate()` on its owning image.
4. For a slide, bind the prepared neighbor descriptor to the incoming image
   and animate the two LVGL image objects. Commit selection only after the
   matching typed acknowledgement.
5. For animation, bind each borrowed frame descriptor to the frame image,
   invalidate that image, and retire the frame token only after its owning
   image receives `LV_EVENT_DRAW_POST`, is deleted, or reaches the bounded
   retirement timeout.
6. Before releasing any descriptor storage, hide the owning image and set its
   source to `NULL` so LVGL cannot render recycled memory.

Wallpaper must not register
`bsp_display_set_rgb565_pre_submit_callback()`, compose pixels during LCD
submission, use `copy_rect_under_nonzero`, or byte-swap a full RGB565 frame in
the display flush path. Custom image normalization occurs during decode or
materialization, before the descriptor is bound to LVGL.

### Global Settings Sheet

The existing `ui_global_settings_sheet` and `ui_settings_panel` remain the one
global settings implementation. They live on `lv_layer_top()` outside the
page-manager stack. The panel continues to expose brightness, volume, battery,
Bluetooth management, and power controls through the existing settings
services.

The closed Sheet exposes only a transparent top-edge sensor. A qualifying
downward gesture opens the same Sheet over Launcher, Wallpaper, Weather,
Pomodoro, Codex Usage, and future registered pages. Opening and closing the
Sheet does not push, pop, build, destroy, activate, or deactivate the covered
page. Closing it reveals the exact page and local state that was underneath.

While the Sheet is dragging or open, its full-screen capture surface owns all
input. If Wallpaper is active, the settings bridge marks its page runtime
obscured so animation presentation pauses without releasing the stable cover,
then resumes after close. The bridge targets only the active Wallpaper
controller; it has no `wallpaper_root` callback. Other app state is preserved
because settings is an overlay rather than navigation.

The rebind modal remains higher priority than the Settings Sheet. When the
modal is visible, it disables the top-edge sensor and owns all input. Showing a
modal settles or closes Settings before capture changes hands.

## Selected Architecture

### Page and navigation shell

`ui.c` registers Startup, Launcher, and the app registry pages. It registers
Launcher as the page-manager resident root. Startup calls
`goto_root("launcher")`. Navigation fallbacks from apps also target
`launcher`. No Wallpaper-specific resident lifecycle remains.

`ui_page_launcher` continues to own Launcher rendering and selected-item
state. Its Wallpaper tile pushes the app descriptor's `wallpaper` page with
the ordinary left transition. Back uses the ordinary right pop. Launcher
selection is keyed by the existing stable app order or app identity and is not
reset by the push/pop lifecycle.

### `wallpaper_app` and `wallpaper_controller`

`wallpaper_app` is the sole Wallpaper page descriptor and state ingress. Its
page name is `wallpaper`; it has no alternate root descriptor. It forwards
typed state to the controller only while the app visit is active. Inactive
state is left authoritative in `task_wallpaper` and is obtained again through
the next catalog request.

`wallpaper_controller` owns one active visit. It coordinates the runtime and
view, converts view intents to typed Wallpaper commands, and builds immutable
render data from runtime snapshots. Its enter path initializes/attaches once
and requests the catalog. Its leave/destroy path is idempotent and releases all
visit resources even after a partial build or failed entry. It does not own a
second browse controller and does not branch on presentation kind.

### `wallpaper_runtime`

The runtime remains the single in-page owner of:

- the accepted typed Wallpaper state and sequence fences;
- previous/current/next identities and the three-entry bounded cache;
- paced materialization and retry timers;
- pending move/select/cancel transactions;
- animation player, polling/retirement timers, and borrowed frame tokens.

It has only inactive and active-visit lifecycle states. The
`WALLPAPER_PRESENTATION_BROWSE` / `WALLPAPER_PRESENTATION_MANAGEMENT` enum and
all handoff rules between those presentations are removed. Attach means
attaching the one Wallpaper view surface; detach means leaving that page.
Initialization alone must not materialize data until the page has entered and
requested a catalog.

### `wallpaper_view` and native surface

`wallpaper_view` is the only Wallpaper UI. It owns management chrome and local
gesture presentation around one native image surface. `wallpaper_surface` may
remain as its private rendering helper because it encapsulates native LVGL
image widgets and frame-retirement ownership; it is not a page, runtime, or
second presentation. Exactly one surface instance exists during an active
Wallpaper visit and none exists while Wallpaper is inactive.

The view is responsible for image positions, delete reveal/close animation,
slide animation, preview overlay, status text, and input callbacks. The
runtime remains responsible for descriptor and token lifetime. The view never
releases runtime-owned memory directly.

### Global gesture owner

`ui_global_settings_sheet` remains the sole global top-edge listener. App
pages do not each implement their own Settings Sheet. Wallpaper keeps a local
input handler only for presses that begin outside the reserved top-edge band.
This separates global settings from delete before either gesture can mutate
the UI.

## Gesture Arbitration

Gesture origin is classified on `PRESSED` and cannot change during that press
sequence:

1. A visible global modal owns the sequence.
2. An open/dragging Settings Sheet or a settings control owns the sequence.
3. A press starting inside the configured top-edge band is reserved for global
   settings.
4. On Wallpaper only, a press starting outside that band is eligible for
   horizontal carousel or vertical delete behavior.
5. Other pages receive their existing page-local gestures and taps.

All eligible drags use the shared 12-pixel axis threshold. The origin owner is
chosen first; the 12-pixel movement then locks the axis and direction:

- top-edge origin + downward vertical lock opens Settings;
- non-top Wallpaper origin + downward vertical lock drives delete reveal;
- non-top Wallpaper origin + horizontal lock drives the carousel;
- an unsupported direction is consumed or cancelled by its origin owner and
  never transferred to another owner.

Axis equality is deliberately horizontal-first, preserving the current
router contract: once either absolute delta reaches 12 pixels,
`abs(dx) >= abs(dy)` locks horizontal, including exact diagonal equality;
vertical locks only when `abs(dy) > abs(dx)`. For a top-edge origin, an equal
diagonal therefore remains owned and consumed by the global Settings sensor,
but horizontal classification cancels the Settings candidate: it does not open
the Sheet and cannot transfer to the page, carousel, or delete. For a non-top
Wallpaper origin, the same equal diagonal locks the horizontal carousel and
cannot become delete.

After axis lock, ownership is immutable. In particular, a top-edge press may
never fall through to Wallpaper delete, even if the Sheet fails to build or
the finger later leaves the edge band. A non-top press may never open Settings.
`PRESS_LOST`, `INDEV_RESET`, `CANCEL`, transition start, or modal appearance
settles the active visual gesture, releases capture once, consumes any trailing
click when necessary, and does not dispatch the same press elsewhere.

The delete menu retains its existing 72-pixel reveal/acknowledgement behavior
after the non-top downward axis lock. The 12-pixel value is only the ownership
and axis lock; it is not the delete commit threshold.

## Data Flow

### Enter and initial render

1. The user selects Wallpaper in Launcher and Launcher pushes `wallpaper`.
2. The page builds one native Wallpaper view. No duplicate root screen exists.
3. After the view build succeeds, the visit-scoped controller initializes and
   attaches the runtime and immediately makes catalog post attempt 1.
4. `task_wallpaper` publishes the current typed carousel state.
5. Active Wallpaper state ingress rejects stale sequences and reconciles the
   three desired slots.
6. A paced timer materializes at most one missing descriptor per tick.
7. The controller snapshots the runtime and renders the view. The view calls
   `lv_image_set_src()` and uses normal LVGL invalidation/rendering.
8. If the selected item is animated, the player starts only after its cover is
   stable and the page is visible.

### Carousel and delete

1. A non-top horizontal press locks after 12 pixels.
2. The runtime exposes a ready neighbor; the view binds it to the incoming
   native image and follows the finger.
3. Release either settles back or posts the typed NEXT/PREV and SELECT
   transaction. The stable visual selection changes only on matching semantic
   acknowledgement.
4. A non-top downward press locks vertical, drives the current image down, and
   posts the existing delete-reveal intent at the reveal threshold.
5. Delete confirmation, close recovery, rejection, and timeout remain typed
   state transitions. They do not create another page or presentation.

### Settings overlay

1. The top-layer sensor receives a top-edge press before the underlying page.
2. After 12 pixels of downward vertical movement, it drags and opens the global
   Sheet.
3. The Sheet enables full-screen capture and notifies the active Wallpaper
   controller, if any, that it is obscured.
4. Settings controls use existing services; no page navigation occurs.
5. Closing the Sheet removes capture, clears Wallpaper obscured state, and
   reveals the exact prior page and state.

### Back and teardown

1. Back begins a rightward pop to Launcher and blocks new Wallpaper input.
2. The controller cancels local gestures, command retry and materialization
   timers, and preview polling.
3. The view hides images and clears all `lv_image` sources before the runtime
   releases descriptors or frame tokens.
4. The animation player and cache are destroyed exactly once; late callbacks
   are generation-checked and harmless.
5. Launcher reappears with its pre-push selected item unchanged.

## Lifecycle Invariants

- At most one Wallpaper page, controller visit, runtime visit, cache, player,
  and native surface exist.
- While the current page is not `wallpaper`, there is no Wallpaper cache warm
  timer, animation timer, borrowed frame, or image refresh.
- A Wallpaper business task or rebind observer may exist while the page is
  closed, but it cannot allocate UI-side image resources.
- A Settings open/close cycle never changes the page-manager stack.
- Every image descriptor remains valid until its image has been hidden,
  detached from the source, and completed or cancelled any pending draw.
- Back, failed build, page transition cancellation, and repeated destroy are
  safe and converge on the same inactive state.

## Failure and Recovery

- If native image creation fails, show `Wallpaper unavailable` on the single
  page while keeping Settings and Back usable. Teardown any partial surface;
  retry only on a later clean entry.
- The Wallpaper controller owns a visit-scoped catalog-post retry, with fixed
  constants of 20 ms between attempts and three total attempts. A successful
  view build makes attempt 1 immediately. Only a post failure creates the
  one-shot 20 ms retry timer for attempt 2 or 3. Success cancels the timer and
  forbids duplicate requests for that visit. Every timer carries the visit
  generation/token and rejects a callback that does not match the active
  visit.
- If all three catalog post attempts fail, retain the page shell and show
  `Catalog unavailable` in the existing empty/status chrome. Do not start cache
  warming, descriptor materialization, an animation player, or Wallpaper radio
  ownership. The page remains usable for Settings and Back; this exhausted
  visit does not restart the retry. A later new entry creates a new visit
  generation and receives its own three-attempt allowance.
- Back, leave, destroy, and any failed or partial view build cancel the catalog
  retry timer. A callback already queued from an old generation performs no
  post and no UI mutation. Stale state from a previous visit is not
  materialized.
- If one descriptor fails to materialize, mark only that cache slot failed.
  Keep the last stable current descriptor visible and reject a move to the
  failed neighbor.
- If a typed move/select post fails or its acknowledgement times out, settle
  the native images back to the authoritative selected item and clear the
  pending transaction.
- If an animation frame cannot be presented, keep or restore its durable cover.
  Retire every accepted token exactly once on owner draw-post, source clear,
  delete, detach, or bounded timeout.
- If Settings construction fails, remove any partial capture object and leave
  the current page interactive. The reserved top-edge press remains consumed
  and may retry on the next new press.
- If a modal appears during any Settings or Wallpaper gesture, cancel and
  settle that gesture before enabling modal capture. Do not replay the press.
- Radio, storage, upload, or delete failures are rendered in the single
  Wallpaper page and do not navigate to a fallback Wallpaper presentation.

## Migration from `d5c3627`

### Delete or replace

| Current wrong element | Required correction |
| --- | --- |
| `wallpaper_root.c` and `wallpaper_root.h` | Delete both files and all CMake/test references. Their browse page, bottom-up Launcher route, resident hooks, and root-specific state forwarding must not survive. |
| `wallpaper_root_page` registered as `wallpaper` | Replace with the ordinary Wallpaper app page descriptor named `wallpaper`. |
| Wallpaper app page name `wallpaper_manage` | Rename the sole app page to `wallpaper`; remove every production navigation and test reference to `wallpaper_manage`. |
| `lv_lib_pm_set_resident_root("wallpaper", ...)` | Register `launcher` as the resident root. |
| Startup `goto_root("wallpaper")` | Change to `goto_root("launcher")`. |
| Launcher downward pop/fallback to Wallpaper root | Remove the root-exit gesture/fallback. Launcher is already the terminal root. |
| `WALLPAPER_PRESENTATION_BROWSE`, `WALLPAPER_PRESENTATION_MANAGEMENT`, and presentation handoff state | Remove the enum values, mode branches, cross-presentation attach/detach rules, warm handoff tests, and presentation fields in snapshots/render data. |
| Global settings bridge calls to `wallpaper_root_set_settings_obscured()` | Delete the root callback; notify only the active single Wallpaper controller. |
| `wallpaper_root_test` and browse-versus-management tests | Replace with Launcher-root, deferred-init, single-page, teardown, and gesture-origin tests. |
| Architecture rules asserting Wallpaper root or `wallpaper_manage` | Reverse them: assert Launcher root and absence of both obsolete symbols. |
| Documentation or handoff text that treats the `d5c3627` topology as current | Update active architecture/handoff documentation to cite this corrective design. Keep frozen historical specs and evidence intact. |

The implementation must not reintroduce `ui_page_home*`. Launcher replaces the
root role; the original Home code is a reference for the native LVGL refresh
mechanism only, not a page to restore.

### Retain and adapt

| Element | Retained responsibility |
| --- | --- |
| `ui_page_launcher` | Root visuals, app carousel, selected-item persistence, and ordinary app push. |
| `wallpaper_app` | The one Wallpaper descriptor and active-only typed state ingress. |
| `wallpaper_controller` | One visit's orchestration, typed command callbacks, render snapshots, and lifecycle cleanup. |
| `wallpaper_runtime` | One visit's state fences, three-slot cache, transactions, player, timers, and frame tokens, without presentation modes. |
| `wallpaper_view` | The one gallery/preview/delete UI and non-top local gesture handling. |
| `wallpaper_surface` | A private one-instance native LVGL image helper, stripped of any cross-presentation meaning. |
| `ui_global_settings_sheet`, `ui_settings_panel`, and bridge | One global top-layer brightness/volume menu and active-page obscured notification. |
| `ui_wallpaper_rebind_modal` | Higher-priority global modal and minimal independent typed state observation. |
| `task_wallpaper`, catalog/storage/radio/delete services, BLE protocol, image loaders, and animation player | Existing authoritative business and media contracts. |
| Page manager, app registry, and lifecycle observer | Launcher resident root plus ordinary app push/pop. |

### Explicitly out of scope

- No BLE wire-format, storage repository, transaction journal, dynamic
  capacity, partition layout, NVS ownership, or board-profile change.
- No Launcher visual redesign or unrelated app behavior change.
- No return of RGB565 pre-submit composition.
- No new second-level Wallpaper browse page, management page, or persistent
  background Wallpaper runtime.
- No implementation of the currently stubbed hardware power-off path.

## Test Design

### Host behavior

- Startup ends at `launcher`; Launcher is the resident root and the page stack
  has no Wallpaper beneath it.
- Selecting Wallpaper pushes exactly one page named `wallpaper`; no
  `wallpaper_manage` page is registered.
- Before Wallpaper entry, spies observe zero catalog requests from the UI
  visit, zero materializations, zero player creations, zero cache/player
  timers, and zero `lv_image_set_src()` Wallpaper refreshes.
- Entry creates one native surface and makes catalog attempt 1 immediately
  after successful build. A failed post retries after 20 ms, for three total
  attempts; the first success stops retry. State then warms at most one slot
  per paced tick and renders the authoritative selected item.
- Catalog retry tests cover attempts 1 and 2 failing with attempt 3 succeeding;
  all three attempts failing with unavailable chrome and zero
  cache/player/radio start; Back and failed build producing zero late posts;
  re-entry rejecting the old visit timer while granting the new visit its own
  three attempts; and first-attempt success producing no duplicate post.
- Back destroys the active runtime/cache/player/surface and returns to the same
  Launcher selected app. Re-entry makes a fresh catalog request and does not
  reuse descriptor pointers from the destroyed visit.
- Static selection and slides use real `lv_image` widgets,
  `lv_image_set_src()`, and LVGL invalidation. Animation tests prove owner-bound
  draw-post/timeout/destroy retirement and source clearing before release.
- Top-edge downward gestures open Settings over Launcher, Wallpaper, Weather,
  Pomodoro, and Codex Usage; closing restores the same page, stack depth, and
  local state.
- Wallpaper top-edge down opens Settings and never reveals delete. Wallpaper
  non-top down reveals delete and never opens Settings.
- Boundary cases cover just inside/outside the top-edge band, 11 versus 12
  pixels, diagonal equality, reversal after lock, finger movement across the
  band, press lost, input reset, cancel, trailing click, transition start, and
  modal preemption.
- Exact diagonal equality is asserted horizontal-first: a top-edge equality is
  consumed by the Settings sensor but cancels without opening or falling
  through, while a non-top Wallpaper equality routes to carousel and never to
  delete.
- Settings open during static display, slide, pending acknowledgement, and
  animation pauses safely and resumes or settles without rebuilding the page.
- Partial image, runtime, Sheet, and player construction failures leave Back
  and subsequent entry usable and leak no timers, descriptors, or capture.

### Architecture contracts

- `ui.c` registers Launcher as resident root; Startup and navigation fallbacks
  target `launcher`.
- Production contains no `wallpaper_root_page`, `wallpaper_manage`,
  `WALLPAPER_PRESENTATION_BROWSE`, or
  `WALLPAPER_PRESENTATION_MANAGEMENT`.
- Exactly one Wallpaper app page descriptor is registered.
- Wallpaper state received while inactive cannot reach cache materialization,
  player creation, or image refresh paths.
- Wallpaper production uses native `lv_image_create()` and
  `lv_image_set_src()` and contains no pre-submit callback or RGB565 compositor
  path.
- The global Settings Sheet is created once on `lv_layer_top()` and no app
  source duplicates its panel or top-edge listener.
- The settings bridge has no Wallpaper-root dependency and only obscures an
  active Wallpaper visit.
- One shared 12-pixel lock constant and the immutable origin ownership rules
  are statically enforced.

### Full verification

- Focused Launcher navigation, Wallpaper runtime/view/surface, global settings,
  gesture arena, lifecycle, and app interaction targets pass from clean host
  build state.
- Fresh host, architecture, BSP, workflow, porting, and aggregate suites pass.
- V1 and S3 build serially from clean profile-specific build directories using
  pinned ESP-IDF 5.5.4.
- Static gates find no conflict markers, unmerged paths, stale Wallpaper-root
  navigation, obsolete dual-presentation symbols, or pre-submit compositor.
- Hardware acceptance on both supported boards covers startup at Launcher,
  Launcher selection restoration, one Wallpaper entry, native static and
  animated refresh, top-edge Settings on every page, non-top Wallpaper delete,
  brightness/volume adjustment, rebind modal priority, and Back cleanup.

## Acceptance Criteria

The correction is complete only when all of the following are true:

1. A normal boot visibly lands on Launcher without first showing or retaining
   a Wallpaper root.
2. Wallpaper UI resources are absent until the Launcher Wallpaper tile is
   opened, and are released after Back.
3. Only one Wallpaper page exists, and it provides carousel, animation,
   status, preview, and delete behavior.
4. Wallpaper refresh is native LVGL image binding/invalidation/rendering with
   no LCD pre-submit composition.
5. Top-edge down opens the same brightness/volume Settings Sheet from every
   page and closes in place.
6. Non-top down on Wallpaper opens delete, with immutable origin ownership and
   the shared 12-pixel axis lock.
7. Back returns to Launcher at the same selected item.
8. Clean tests and both board builds pass with no regression to business,
   storage, BLE, or board-profile contracts.
