# Graphics optimization and hardware acceleration

## Intent and constraints

Improve menu and game responsiveness without changing UI design, icon fonts,
guest drawing APIs or S3 compatibility. Target 60 displayed frames/s where the
measured workload and panel permit it; this is a target, not a promised result.
Keep CPU fallbacks and test one variable at a time. Use battery-backed power
for S31 BLE tests: USB-only initial RF calibration previously shut the board down.

## Verified baseline

- Main `632011b`: no PPA implementation, original two software draw units,
  32-row double internal buffers, display QSPI 80 MHz and 15 ms LVGL period.
- S31 uses Flash QIO 80 MHz and PSRAM instruction/rodata XIP at 100 MHz.
  The chip does not offer the S3 80 MHz PSRAM setting. Menu measured 49.35 and
  49.50 completed refreshes/s in repeated automated scrolling.
- `ui_app_present.c` rasterizes into alternating buffers, overlays HUD, packs
  cropped columns and swaps RGB565 bytes, waits for the preceding DMA transfer,
  then submits the current buffer. CPU work already overlaps previous transfer.
- `pack_pixels` already combines compaction and byte swap in one forward loop;
  removing it requires a raster output-format/stride contract and HUD agreement.
- App performance histograms report quantile bucket upper bounds. DMA wait time
  is not total bus transfer duration. Completed refreshes are not optical FPS.

## Budget and decisions

466 x 466 RGB565 is 434,312 bytes. Four data lines at 80 MHz give an ideal
10.86 ms full-frame payload time, before commands, gaps and synchronization.
Circular strip envelopes send more than the ideal geometric circle; measure
actual bytes. 16 ms is 62.5 Hz, not exact 60 Hz. Keep refresh timing unchanged
until its own experiment. Neither current game FPS nor a CPU-only bottleneck
has been established on S31.

## Staged roadmap

1. Compare LVGL-only `-O2` with existing `-Os`; retain only measured gains and
   acceptable firmware/heap budgets. Then measure raster/presenter optimization
   separately. Do not blanket-place kernels in IRAM or alter cache sizes blindly.
2. Profile installed S31 AOT Bird/Wave: displayed frames, DIRECT_CORE/HUD/PACK,
   DIRECT_TRANSFER wait, bytes and heap. Confirm backend=2 with no interpreter.
3. Prototype compact panel-order raster output. Validate clipping, damage,
   blending, font colors, HUD and odd alignment against reference rendering.
4. Consider a render worker only after profiling. Guest/runtime state is shared;
   workers consume immutable frame snapshots and cannot concurrently execute
   guest code. Fence ownership must protect reuse, cancellation and shutdown.
5. On S31, evaluate whole-image scaled RGB565 and large copies/fills. Hardware
   capabilities are verified in IDF SOC headers; exact format, swap, alignment,
   allocation and cache rules must be verified in driver APIs. Thresholds are
   measured per operation, not one guessed area constant.
6. Menu caches, transition snapshots and hardware JPEG are separate experiments.
   Preserve continuous animation and appearance. JPEG needs format/failure tests;
   SIMD and DMA2D capabilities do not imply drop-in replacement APIs.

## Accelerator contract for a later implementation

Use explicit surface stride, allocated bytes, dimensions and pixel format.
Submission returns status plus fence; fence completion includes errors.
No ambiguous zero fence, borrowed stack buffers or silent success after failure.
CPU fallback is allowed before submission; after partial asynchronous writes,
fallback requires exclusive ownership and a defined retry policy. Validate bounds,
overflow, overlap, cache-line ownership and buffer lifetime. Pending jobs are
bounded and drain/cancel before display/runtime teardown. S3 retains CPU paths.

## Acceptance

Report same-workload A/B refresh rate, render/callback quantiles, bus bytes,
DMA errors, internal free/largest block, firmware size and visual correctness.
60 Hz menu/game targets remain provisional; no S3 target is claimed without
an S3 board measurement. Do not trade correctness or UI style for a benchmark.
