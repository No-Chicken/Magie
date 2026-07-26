# Weather Hold-to-Exit Design

## Goal

Make Weather exit exactly like the already accepted embedded Apps: a
2,000 ms progress hold followed by release-confirmed direct return to
Launcher.

This change does not alter Weather snapshot generation, the eight condition
assets, animation timing, English copy, or the rule that a new snapshot is
generated only after Weather is fully closed and opened again.

## Root cause

The current Weather View registers `LV_EVENT_LONG_PRESSED` directly to a
close callback. The Controller immediately calls `pm_goto("launcher")`, which
uses the ordinary animated page transition. Weather has no hold state,
progress publication, release confirmation, or direct-exit request.

The fix removes that shortcut and implements the same typed View → Controller
→ task/Domain → state → Controller flow used by the accepted Apps.

## Interaction contract

- `LV_EVENT_PRESSED` starts the hold.
- Hold duration is exactly 2,000 ms.
- The View shows a `420 x 420` white progress arc above Weather content.
- Before completion, the label is `Hold to exit N%`.
- At 100%, the label is `Release to exit`.
- Reaching 100% never exits automatically.
- `LV_EVENT_RELEASED` after completion confirms exit.
- Releasing before 2,000 ms cancels without leaving Weather.
- `LV_EVENT_PRESS_LOST`, `LV_EVENT_INDEV_RESET`, `LV_EVENT_CANCEL`, page
  leave, and page destroy cancel the hold.
- Confirmed exit calls `pm_goto_direct("launcher")`; it has no right-slide
  page animation.
- Weather has no swipe-to-exit path.

## Layer ownership

### Weather View

- Registers stable `PRESSED`, `RELEASED`, `PRESS_LOST`, `INDEV_RESET`, and
  `CANCEL` handlers on the Weather surface.
- Publishes `hold_begin`, `hold_release`, and `hold_cancel` through callbacks.
- Owns only the progress-arc and progress-label widget references.
- Updates the hold overlay in place.
- Never measures elapsed time and never navigates.

### Weather Controller

- Converts View callbacks to the existing typed
  `APP_UI_CMD_HOLD_BEGIN/RELEASE/CANCEL` commands.
- Maps Weather state messages to content rendering and in-place hold progress.
- Calls `pm_goto_direct("launcher")` only when the business state publishes
  `exit_requested`.
- Posts hold cancellation during leave and destroy.

### Weather task and Domain

- Own hold start time, elapsed time, active/completed state, and the
  release-confirmed exit decision.
- Preserve the existing one-snapshot-per-open lifecycle.
- A hold tick may dirty only hold progress; it must not fetch or regenerate
  Weather.
- Close clears snapshot session state, hold state, and stale exit requests.

## Rendering and lifetime

Weather content is rebuilt only when its actual content changes. A 20 ms hold
tick must not call `lv_obj_clean()`, rebuild weather assets, or restart
weather animations. The Controller compares content fields separately from
hold fields and calls `weather_view_set_hold_progress()` for hold-only state
updates.

The View removes its stable input callback and clears overlay pointers during
stop/destroy so repeated content rendering cannot accumulate event
descriptors.

## Event payload

`app_ui_weather_state_t` gains:

```c
uint8_t hold_active;
uint8_t hold_percent;
uint8_t exit_requested;
```

The message ABI version increments. No new command enum is required because
the shared typed hold commands already exist.

## Verification

Automated tests cover:

- 1,999 ms early release: no exit;
- 2,000 ms completion without release: no exit;
- release after completion: one exit request;
- direct release-time catch-up when no intermediate tick occurred;
- every cancellation event and lifecycle cancellation;
- no Weather provider call or snapshot change during hold;
- one stable set of View event bindings across repeated renders;
- hold-only updates do not rebuild Weather content or restart animations;
- `pm_goto_direct("launcher")` and absence of the old
  `LV_EVENT_LONG_PRESSED`/`pm_goto()` shortcut;
- `420 x 420` progress arc and bounded English labels;
- full host, architecture, and clean ESP-IDF firmware build.

Delivery requires a normal COM3 flash with NVS/storage preserved, bounded boot
diagnostics, and user verification that Weather holds for two seconds, waits
for release, then returns directly without the right-slide animation.
