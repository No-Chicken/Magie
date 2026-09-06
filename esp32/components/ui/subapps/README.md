# Original apps inside the main Launcher

`ui_subapps.h` is the public host contract. `ui_subapps_entry(app_id)` returns
the existing MenuHost view for Pomodoro, Codex Usage, or Weather; unsupported
IDs return `NULL`. `ui_subapps_state()` validates and routes business messages.
The per-app headers are private implementation contracts, also used by focused
visual tests. Existing `ui_menu_*` symbols remain to keep this move mechanical.

The main Launcher and MenuHost own navigation, the parent widget tree, the
drawer handle, and back behavior. A subapp builds only below the supplied
parent. Pomodoro's duration editor is a child view within the same host. No
subapp registers global screens, recreates the old Launcher, or calls the old
page-manager navigation. UI calls run on the LVGL task or under the display
lock. Business tasks, domains, and providers remain in `components/app`.

## Existing configuration and session behavior

- Pomodoro retains its original 25-minute focus, 5-minute short break, and
  15-minute long break defaults. Its four-digit editor changes the current
  phase from 00:01 through 99:59. The task owns the three configured durations
  in RAM. Leaving the UI preserves them and any running timer; reboot restores
  defaults. Editing pauses the timer, confirmation resets that phase's remaining
  time, and cancellation leaves the duration unchanged. This migration neither
  creates NVS keys nor claims to import persisted Pomodoro settings.
- Codex Usage retains its existing fake provider, two pages, and demo refresh
  sequence. The selected page and demo snapshot belong to the running task.
  There is no implemented account, API credential, or endpoint setting to
  migrate. Domain cache structures are in-memory data, not persistent storage.
- Weather retains its random provider. Opening creates one session snapshot;
  closing clears it, and reopening generates another. There is no implemented
  location, API key, or provider preference to migrate. Its cache is also RAM.
- Shared language, brightness, and volume continue to belong to main's settings
  service. Their existing storage namespace and values are not re-owned here.

The UI implementations keep the original colors, geometry, and duration limits.
Pomodoro and Codex send the existing open/close commands without reinitializing
their tasks; these tasks do not consume those commands. Weather does consume
them, so its open/close lifecycle must remain paired.

## Fonts, pictures, and lifetime

Subapps use the dedicated `fonts/ui_app_visual.h` / `ui_app_font()` typography
contract and shared language notifications. Each build first calls the
idempotent `ui_app_fonts_init()` and returns `ESP_ERR_NO_MEM` if initialization
fails. Independent zlib glyph assets are expanded before rendering; immutable,
uncompressed glyph data remains alive for the UI lifetime, including outgoing
screen transitions. They do not select main font roles or use
main's `ui_helpers` widgets. Changing subapp typography must not replace the
Launcher, Home, or system-page font roles.

`weather/weather_art` contains only Weather's original pixel assets, stored as
independent lossless zlib streams. Weather owns decoded pixels for each view;
they remain alive until the actual LVGL deletion callback, including outgoing
screen animations. Animations stop on destroy. No other subapp or main page
owns these buffers.

Run `python path/to/subapps/weather/weather_art/generate.py --check` from any
directory to verify the checked-in streams and manifest against source revision
`88c6ab1`. The script locates its assets with `__file__` and runs Git from that
directory, so the source lookup remains valid after this move.
