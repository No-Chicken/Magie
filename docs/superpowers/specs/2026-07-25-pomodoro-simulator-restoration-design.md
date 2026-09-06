# Pomodoro Simulator Restoration Design

## Goal

Restore the complete Pomodoro design that exists in the current desktop
Simulator while preserving the EEBadge firmware layering and the already
accepted direct-exit hold behavior.

This is not a Git rollback. The simplified firmware View introduced during the
EEBadge migration is replaced with a faithful implementation of the current
Simulator contract so that later interaction and lifecycle fixes remain intact.

## Visual contract

The firmware Pomodoro App uses the Simulator geometry and colors:

- `466 x 466` physical canvas with a `464 x 464` circular surface;
- background `0x080D18`;
- track `0x24354F`;
- card `0x17243A`;
- focus accent `0xFF6B4A`;
- break accent `0x66E3FF`;
- secondary text `0xAAB8CC`;
- task text `0xD8E5F7`;
- `258 x 258` main arc aligned at y=92, width 16, rotation 270;
- title, state, timer, session ordinal, task label, primary button, reset button,
  and four session dots in the same positions as the current Simulator.

The Launcher icon remains the accepted tomato ring and green leaf. This task
does not alter Launcher geometry or navigation.

All firmware copy is English to avoid reintroducing missing-glyph corruption:

- `Pomodoro`
- `Ready to focus`, `Focusing`, `Short break`, `Long break`
- `Session N / 4`
- `Focus task`
- `Start`, `Pause`
- settings copy described below

## Persistent View structure

The View creates its stable LVGL object tree once during page build. State
updates change labels, colors, arc values, button states, and dots in place.
The per-second timer update must not clean and recreate the complete page.

Event callbacks are registered once on stable objects and removed during View
destruction. Re-render and settings transitions cannot accumulate descriptors
or heap-backed gesture bindings.

## Timer and phase behavior

The existing Domain remains the source of truth for:

- Focus, Short Break, and Long Break phases;
- configured duration per phase;
- running/paused state;
- remaining time;
- focus ordinal from 1 through 4;
- phase transition;
- reset behavior.

The primary button toggles running and paused state. The reset button restores
the current phase to its configured duration. The task label initially shows
`Focus task`; no new task-editing feature is added in this scope.

## Four-digit time settings

Clicking the central timer opens the Simulator-style modal settings overlay.
Opening it pauses the timer and cancels any active exit hold.

The overlay contains four independent inertial rollers:

```text
M1 M2 : S1 S2
```

- M1, M2, and S2 allow `0-9`.
- S1 allows `0-5`.
- The accepted range is `00:01` through `99:59`.
- Rollers use infinite mode, scroll momentum, elastic scrolling, and centered
  snap.
- The current phase's configured duration initializes the four digits.
- Confirm applies the duration to the current phase and closes the overlay.
- Cancel closes the overlay without changing the configured duration.
- `00:00` disables Confirm and shows `Set at least 1 second`.

Settings copy is English: `Set duration`, `Swipe digits to adjust`, `Cancel`,
and `Confirm`.

## Exit hold contract

The accepted embedded exit behavior is unchanged:

- holding an eligible App surface starts a 2,000 ms progress hold;
- the `420 x 420` white progress arc renders above App content;
- reaching 100% does not exit automatically;
- release after completion confirms exit;
- early release, `PRESS_LOST`, `INDEV_RESET`, `CANCEL`, settings open,
  lifecycle leave, and destroy cancel the hold;
- confirmed exit uses `pm_goto_direct("launcher")`;
- ordinary Launcher movement and App opening remain animated.

The settings overlay never starts an exit hold. Its interaction always cancels
an existing hold first.

## Layer ownership

- View: stable LVGL tree, local widget references, event callbacks, and
  in-place rendering.
- Controller: typed command publication and snapshot-to-View mapping.
- task/Domain: timer, phases, configured durations, hold timing, and
  release-confirmed exit.
- Page Manager: direct versus animated page lifecycle.

No Controller elapsed-time calculation or View business-state mutation is
allowed.

## Verification

Tests must cover:

- exact object geometry, colors, and text boundaries;
- focus/break color switching;
- four session-dot states;
- in-place per-second updates without object or callback growth;
- all roller digit limits and `00:00` rejection;
- Confirm and Cancel semantics;
- settings open pauses and cancels hold;
- the accepted 1,999/2,000 ms release-confirmed exit matrix;
- leave/destroy with queued UI work;
- no circular framebuffer pixels outside the physical disc.

Simulator screenshots are the visual reference, but the Simulator source stays
read-only. Completion requires a clean firmware build, COM3 flash, and physical
comparison of the restored App and settings overlay.
