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

Subapps use main's `ui_label`, `ui_button`, `ui_apply_font`, `ui_i18n_tag` and
`ui_retranslate`. They select existing font roles instead of private font
sizes or families. Dynamic state remains local to each App; notifications
refresh static tagged labels first, then re-render dynamic values. The roller
uses `ui_font_get(BODY)` for both main and selected parts. No private font API,
font resource loader or allocation remains. English uses Montserrat and CJK
uses Deng, exactly as main selects them.

Weather uses eight small native LVGL icons made from circles, rounded shapes
and lines. The private `weather_art` pixel assets and zlib loader are removed.
Only condition changes animate, for 180 ms and 8 px, with at most two 80 px icon
containers. Icon deletion clears View pointers; destroy cancels every icon
animation before the Host eventually deletes its widgets. There is no idle
decoration animation or decoded image buffer.

Pomodoro uses a 232 px progress ring with 14 px width and a static 188 px white
dial. Quota uses a 240 x 6 progress bar. Both deduplicate label writes and stop
their finite animations when paused, hidden or destroyed as appropriate.
The Pomodoro task keeps millisecond time internally but publishes ticks only
when visible seconds or phase/running/hold state changes. Commands, including
an already-paused editor ACK, remain independently publishable.

Run `tests/run-tests.ps1 -Suite all` from esp32 for the real-LVGL visual,
navigation, duration/ACK and domain regressions. The generated snapshots are
verification artifacts, not assets consumed by firmware.
