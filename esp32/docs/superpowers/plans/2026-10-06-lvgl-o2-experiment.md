# LVGL-only optimization experiment

Scope: first bounded experiment in the graphics roadmap. Later raster, worker,
cache and hardware stages have independent plans and measured entry criteria.

- [x] Add an opt-in CMake switch applying `-O2` only to the LVGL component.
- [x] Check the effective compiler arguments; leave global `-Os` unchanged.
- [x] Build baseline and candidate with identical temporary instrumentation.
- [x] Run the same automatic menu scrolling on S31, compare complete windows.
- [x] Repeat candidate measurement and check display errors and firmware size.
- [x] Build S3 for compatibility; do not claim S3 device FPS without hardware.
- [x] Remove temporary menu/test helpers and flash the selected clean build.
- [x] Record result and default decision; preserve UI source and icon fonts.

Hardware writes are authorized by the ongoing session. Push only when requested.

## Result and retention decision

Baseline -Os: 49.65 completed refreshes/s (3 complete 10-second windows).
LVGL -O2: 49.88 (4 windows), repeat 49.86 (3 windows). All display errors zero.
Each run: 45 seconds of 500 ms menu steps, same reset starting position; partial
and settling windows excluded by host timestamps. Same main 632011b source plus
identical temporary measurement helpers, same CPU/memory/display settings.
Effective flags: LVGL `-Os -O2` with experiment ON; TinyRT gfx and presenter
remain `-Os`. ON/OFF builds are recorded in tmp/build-s31-lvgl-o2.log and
build-s31-lvgl-os.log; raw samples in tmp/s31-config-lvgl-*.jsonl.

Bin size: baseline 3,280,896 bytes, candidate 3,411,968 (+131,072). S31 slot is
3,670,016 bytes: free space drops from 380 KiB to 252 KiB. S3 candidate compiled.
No S3 device measurement, optical FPS, render p95 or continuous minimum-heap
measurement was performed in this first probe. UI source/style/font changes
are excluded; final helpers are restored. Performance difference about 0.4%
does not justify the size growth, so the default and delivered build stay OFF.

Retention rule for future compile probes: gains must exceed observed workload
variation, repeat under identical conditions, preserve visual behavior and
memory headroom, and justify measured binary growth. No fixed hardware area
threshold is derived from this experiment. Partial results cannot clear the
full graphics-roadmap acceptance gate. The next scoped task is game profiling,
not speculative pack removal or PPA reintroduction.

Final: S31 normal -Os build flashed and hash verified; S3 ON and OFF builds passed.
Production test/performance flags are off, and UI/display source matches 632011b.
