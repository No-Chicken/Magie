# Monochrome subapps implementation plan

> **For agentic workers:** Use superpowers:subagent-driven-development to implement and review the independent views; the coordinator owns integration and hardware validation.

**Goal:** Implement the approved Pencil design and validate it on the existing eebadge_v1.

**Architecture:** Keep MenuHost as sole navigation owner and each App as a child View. Retain value-only app_bridge commands, domain configuration and main UI helpers; use native LVGL geometry with local updates.

**Tech Stack:** ESP-IDF 5.5, LVGL 9, C, PowerShell, real-LVGL host tests.

## Global constraints

- Main Deng/Montserrat roles 18/24/36/48; no new font, navigation or configuration API.
- Black background, white primary controls, grey supporting text; no large bitmap, shader or perpetual decoration animation.
- Upward return and KEY use existing MenuHost lifecycle; duration rollers keep vertical gesture ownership.
- Preserve commands, ACK sequencing, 1–5999-second duration, phases, quota pages and bounded unavailable/demo states.
- Keep current partition/settings/content. Device validation precedes app-only flash at 0x10000, maximum 0x200000 bytes. Never erase, flash bootloader or partition table.
- No merge/push main. Do not commit cache, builds, binary previews or serial logs.

## Task 1: Pomodoro visible-state updates and approved dial

Files: `esp32/components/ui/subapps/pomodoro/ui_menu_pomodoro.c`, `esp32/components/app/tasks/task_pomodoro.c`, `esp32/tests/host/domain_models_test.c`, `esp32/tools/ui_tests/test_pomodoro_visual.c`.

- [x] Add and run failing regression: consume initial state/start ACK, tick at 20 ms increments; assert no state until visible second changes; pause ACK must still publish. Preserve domain millisecond clock semantics.
- [x] Implement publication filtering at the task boundary by comparing rounded visible seconds before/after advance; preserve phase, running, hold and command changes.
- [x] Replace coloured dial with 232 px arc, 14 px width and stationary 188 px white disk; timer 48 black at y219, ordinal at y280, title at y60, phase at y111. Primary 152×56 at (119,383), reset 56×56 at (287,383).
- [x] Render only changed label strings; cancel previous arc animation and resume current value for 180 ms. Build the editor as an opaque black child page with white selected rollers and existing main controls.
- [x] Run domain and real-LVGL tests covering duration, pause ACK, render, language change and navigation.

## Task 2: Quota view

Files: `esp32/components/ui/subapps/codex_usage/ui_menu_codex_usage.c`, `esp32/tools/ui_tests/test_codex_visual.c`.

- [x] Update visual regression for monochrome native 240×6 bar, existing 48 numeric role, white primary refresh and safe bounds. Verify empty/error data and both pages.
- [x] Replace large arc with bar, 220 ms local easing; deduplicate label updates and stop animation when quota page is hidden or View exits.
- [x] Preserve main title/fonts, demo/plan/status labels, horizontal gestures, refresh command and page taps. Keep absent values visibly unavailable.
- [x] Run real-LVGL quota and navigation tests.

## Task 3: Weather view

Files: `esp32/components/ui/subapps/weather/ui_menu_weather.c`, private `weather_art/`, `esp32/components/ui/CMakeLists.txt`, `esp32/tools/ui_tests/CMakeLists.txt`, `esp32/tools/ui_tests/test_weather_visual.c`.

- [x] Replace old image expectations with eight-condition native monochrome icon tests; verify status, bounded strings, clean transition and destruction.
- [x] Use 80 px native geometry icons; temperature 48, title 36, support 18; preserve existing data fields/demo marker without invented weather information.
- [x] Only type changes animate for 180 ms/8 px, at most two icons; no idle animation. Cancel previous transitions before switching and destroy all View-owned animations on exit.
- [x] Remove unused private weather-art sources/loaders and their build references. Run real-LVGL tests.

## Task 4: Integrated verification and app-only hardware test

- [ ] Review each view against the approved spec and review the complete diff for ownership, animation lifetime, ACK loss and fonts.
- [ ] Run `powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/run-tests.ps1 -Suite all` from esp32; require zero failures.
- [ ] Build both profiles sequentially with `tools/build.ps1 -Board eebadge_v1` and `-Board eebadge_s3`; inspect logs and image size. Rebuild affected output after fixes.
- [ ] Verify COM4 identity and read current partition table before choosing the existing factory-only route. Back up current app, flash only checked v1 image, verify hash and boot log.
- [ ] Gather available render/touch evidence and ask user to check the three visible Apps, timer/editor, paging and upward return. Do not substitute host performance for physical measurements.
- [ ] Record exact builds, tests, hashes, observed hardware results and remaining performance limits in the report; commit source/docs only.
