# Simulator Interaction Parity Design

## 1. Goal

Restore the EEBadge firmware implementation of Wallpaper, Pomodoro, and
Codex Usage so that their Launcher icons, long-press feedback, and exit
behavior match the Simulator while preserving the EEBadge component
boundaries.

This work uses the Simulator as the visual and interaction authority. It
does not modify `simulator/`, copy the Simulator runtime wholesale, change
the public product behavior, or push any branch to a remote repository.

## 2. Source and architecture authority

- Visual and interaction source:
  `C:/Users/landin/Desktop/kingham/EEPaki/simulator`
- Target firmware:
  `C:/EEBadge-fw/esp32`
- Target branch:
  `feature/eebadge-firmware-port`
- Architecture authority:
  `C:/EEBadge-fw/docs/architecture/firmware-architecture.md`

The source implementation may be adapted to the EEBadge interfaces, but
adaptation must not change visible geometry, colors, event semantics,
hold duration, release confirmation, or exit presentation.

## 3. Rejected approaches

### 3.1 Copy the Simulator runtime wholesale

This would provide superficial parity quickly but would bypass the
EEBadge `app_events`, task, Domain, Controller, View, and page-lifecycle
boundaries. It is rejected.

### 3.2 Patch only the visible symptoms

Changing three icon renderers and attaching a single long-press callback
would leave the interaction state, cancellation behavior, and page exit
semantics inconsistent. It is rejected.

### 3.3 Selected approach: exact behavior through EEBadge boundaries

The selected approach keeps the existing EEBadge layers and ports each
Simulator behavior into the layer that owns it:

- View owns icon objects, hold overlay objects, and LVGL input events.
- Controller converts input events to typed UI commands and consumes
  read-only snapshots.
- Domain and task own the 2,000 ms hold state and release-confirmed exit
  decision.
- Page Manager owns animated navigation and immediate navigation as two
  explicit operations.

## 4. Launcher icon contract

The Launcher continues to enumerate public App descriptors. It must not
include private View or Controller headers.

### 4.1 Wallpaper

The icon is the Simulator photo-stack symbol, not a wallpaper thumbnail:

- back tile: `92 x 72`, centered at offset `(-10, -10)`;
- front tile: `92 x 72`, centered at offset `(10, 10)`;
- both tiles: radius `14`, white border width `4`;
- back fill: `0x8CB9FF` at `LV_OPA_60`;
- front fill: `0x355DA8` at `LV_OPA_COVER`;
- neither tile is scrollable or clickable.

### 4.2 Pomodoro

The icon is the Simulator tomato-ring tile, not the large `25` timer
preview:

- outer tile: `112 x 112`, radius `34`, fill `0x17243A`, border width
  `2`, border color `0xFF6B4A`;
- progress ring: `58 x 58`, range `0..100`, rotation `270`, value `76`,
  arc width `7`;
- ring base color: `0x24354F`;
- ring indicator color: `0xFF6B4A`;
- leaf: `16 x 8`, center offset `(9, -34)`, radius `8`, fill
  `0x66E3A4`;
- the decorative objects are not clickable or scrollable.

### 4.3 Codex Usage

The icon is the Simulator blue usage tile, not the text `< >`:

- outer tile: `112 x 112`, radius `34`, fill `0x202A44`, border width
  `2`, border color `0x74A7FF`;
- center circle: `42 x 42`, fill `0x74A7FF`, no border;
- both objects are decorative and not clickable or scrollable.

## 5. Long-press interaction contract

Wallpaper, Pomodoro, and Codex Usage use the same interaction semantics:

1. `LV_EVENT_PRESSED` posts `APP_UI_CMD_HOLD_BEGIN`.
2. The business runtime advances the active hold from its monotonic
   clock and publishes `hold_active` and `hold_percent`.
3. The View displays a `420 x 420` foreground progress arc while the
   hold is active and updates it from `0` through `100`.
4. Reaching `100` does not exit immediately. Exit is confirmed only by
   a subsequent release.
5. `LV_EVENT_RELEASED` posts `APP_UI_CMD_HOLD_RELEASE`.
6. `LV_EVENT_PRESS_LOST`, `LV_EVENT_INDEV_RESET`, and
   `LV_EVENT_CANCEL` post `APP_UI_CMD_HOLD_CANCEL`.
7. Releasing before 2,000 ms or cancelling at any time resets progress
   to zero and remains inside the App.
8. Releasing at or after 2,000 ms sets the App snapshot
   `exit_requested` flag.

The View must not replace this lifecycle with
`LV_EVENT_LONG_PRESSED`. Interactive child objects must preserve their
normal click behavior without emitting a second hold command through
event bubbling.

The existing Domain state machines and typed command values are retained.
The repair wires them through the UI; it does not move timing or exit
decisions into the View or animation modules.

## 6. Direct exit contract

Normal Launcher-to-App navigation and normal page-to-page navigation
continue to use animated `pm_goto()`.

The Page Manager exposes a separate immediate navigation operation:

```c
esp_err_t pm_goto_direct(const char *name);
```

`pm_goto_direct()` resolves the same registered page table but loads the
destination without `lv_screen_load_anim()`. It still performs the
non-animated EEBadge lifecycle sequence:

```text
destination build -> current on_leave -> immediate load ->
current destroy -> destination on_enter
```

When a Wallpaper, Pomodoro, or Codex Usage snapshot reports
`exit_requested != 0`, its Controller calls
`pm_goto_direct("launcher")`. No Controller calls the direct operation
for card swipes, App opening, Weather scene changes, or other ordinary
navigation.

Returning to Launcher preserves the Launcher card index that opened the
App. There is no left/right screen movement during this return.

## 7. Layer and data flow

```text
LVGL input
  -> App View callbacks
  -> App Controller
  -> APP_UI_CMD_HOLD_BEGIN / RELEASE / CANCEL
  -> app runtime task
  -> App Domain hold state
  -> APP UI state snapshot
  -> App Controller
  -> View progress update or pm_goto_direct("launcher")
```

Required boundaries:

- View includes no task, Domain, Provider, Wi-Fi, Bluetooth, or page
  manager internals.
- Controller uses only typed events, read-only snapshots, public View
  functions, and the public Page Manager API.
- Task and Domain include no LVGL objects, fonts, images, or animation
  symbols.
- Animation modules consume presentation values and never decide page
  routing.

## 8. Test strategy

Implementation follows a red-green sequence.

### 8.1 Source-parity architecture test

A PowerShell regression test must fail against the simplified
implementation and assert:

- the three target icon renderers contain the reviewed Simulator object
  dimensions and colors;
- the three Views register pressed, released, press-lost, input-reset,
  and cancel paths;
- the three Views do not use `LV_EVENT_LONG_PRESSED` for App exit;
- the three Controllers consume `hold_active`, `hold_percent`, and
  `exit_requested`;
- completed exit uses `pm_goto_direct("launcher")`.

### 8.2 Domain and task tests

Host tests cover each App:

- begin at `0%`;
- update at `1,999 ms` remains below completion;
- release at `1,999 ms` does not request exit;
- update through `2,000 ms` reaches `100%`;
- release at `2,000 ms` requests exit;
- cancel clears active, percent, and pending exit state.

### 8.3 Page Manager test

The Page Manager fake records animated screen loads. Tests prove:

- `pm_goto()` still uses the configured move animation;
- `pm_goto_direct()` performs no animated load;
- both routes preserve `on_leave`, `on_enter`, and `destroy` ordering.

### 8.4 Full verification

Before completion:

1. run the new focused regression tests;
2. run `esp32/tests/run-tests.ps1`;
3. run a clean ESP-IDF build;
4. record firmware size and SHA-256;
5. flash the current local commit to `COM3`;
6. monitor startup for reset, watchdog, stack, and LVGL errors;
7. hand off the three icons, early-release cancellation, completed
   long-press, and direct Launcher return for physical-device
   acceptance.

## 9. Acceptance criteria

- Wallpaper, Pomodoro, and Codex Usage icons visually match their
  Simulator renderers.
- All three Apps show continuous hold progress for 2,000 ms.
- Early release and interrupted press remain in the App and clear the
  overlay.
- Completed hold exits only on release.
- Completed exit returns directly to the same Launcher card without a
  slide transition.
- Launcher card swipes and App opening retain their intended animation.
- All architecture and host tests pass.
- ESP-IDF clean build succeeds.
- The flashed device boots without reset loops or runtime fault logs.
- Simulator files remain unchanged.
- No remote push occurs without separate user confirmation.
