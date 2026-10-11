# tinyRT performance V1 / Wave 10 review checkpoint

Status: local review only; main has not been pushed. Firmware/SDK integration and
Wave changes await approval. Three core commits already exist locally on
`codex/perf-wave-v1`; none were pushed. The installed firmware is diagnostic,
not the final production release.

## Proposed versions

| Component | Before | Proposed |
|---|---:|---:|
| Firmware | 0.0.6 | 0.0.7 |
| Core | 0.0.4 | 0.0.5 |
| SDK | 0.0.5 | 0.0.6 |
| Wave integer release | 9 | 10 |
| Bird integer release | 5 | 5 (unchanged) |
| Guest ABI | 1 | 1 |

V1 names the capability design. Application package names derive only from
`app.json.version`, so the Wave ZIP will be `demo.wave-sim-v10-wasm-aot.zip`.
S31 and S3 AOT payloads are architecture-specific; a filename/version match
alone does not make them interchangeable.

## Implemented

- Permanent, runtime-disabled performance statistics; APP_PERF ON/OFF/STATUS,
  two-second reporting, callback p50/p95/max, draw/pack/DMA wait, actual panel
  completion rate, application progress rate, internal free/largest memory.
  Counter pools use PSRAM and the existing service task reports them.
- ABI 1 optional nonvisual STATE_STATS capability, bit 13, record 14; accepted
  application updates are counted before frame replacement. Old apps work
  unchanged. Uninstrumented apps have unavailable progress, not inferred physics.
- Manager callback observer, generated SDK contract synchronization, removal of
  temporary Wave metrics overlays. Histogram quantiles are bucket upper bounds.
- Full 466x466 3D balls, 600 particles, existing colors/input preserved.
  Gravity 360 -> 480 px/s^2; drag 0.8 -> 0.1 per second;
  per-60-Hz-substep velocity retain 0.97 -> 0.995;
  Q5 speed cap 19200 -> 30000 (600 -> 937.5 px/s).
  Relaxation limit stays 1.5 px and Q5 deadzone stays 1.2.
- Parameters are build defines. Test driver reads release manifest defines.
  No additional solver passes were retained in production sources.

## S31 hardware measurements

Synthetic motion inputs, 18-second measurement per pose after settling; complete
2-second windows only. Display rate counts completed panel frames, progress rate
counts completed 1/30-second app updates (each with two physical substeps).

| Version | Pose | Median display FPS | Median updates/s | DMA errors |
|---|---|---:|---:|---:|
| Wave 9 | flat | 29.90 | 29.80 | 0 |
| Wave 9 | tilt | 29.50 | 29.40 | 0 |
| Wave 9 | shake | 29.85 | 29.40 | 0 |
| Wave 10 candidate | flat | 29.90 | 29.90 | 0 |
| Wave 10 candidate | tilt | 29.40 | 29.40 | 0 |
| Wave 10 candidate | shake | 29.90 | 29.40 | 0 |

Short single-variable hardware comparisons were also run in order: gravity 600,
drag 0.1, retain 0.995, speed cap 30000, then gravity 480. Gravity 600 candidates
dropped to roughly 22-25 updates/s in tilt. The 3000-gravity/two-relaxation-pass
probe settled natively but produced only about 5.9 updates/s in tilt on S31;
it was rejected. Rejected solver changes were removed from production code.

Native functional/stability tests pass at 600/900/1200 particles. A native
fixed-input appearance/response experiment moved the center of mass 59.63 px
versus 121.56 px after one simulated second; this is not hardware performance
or human feel acceptance. Final hardware/user feel remains separate.

## Verification and limits

- Both S31 and S3 firmware builds pass; S3 hardware untested.
- Manager suite: 1426 checks passed; graphics record/pixel regressions passed.
- SDK full native suite, including original pixel implementation, passes.
- Wave 10 installed as S31 AOT, backend=2, fallback=0. Bird remains version 5.
- Counter enable/disable should not allocate internal histogram memory. Full
  before/after production-firmware SRAM comparison is pending; measured diagnostic
  internal free is about 151 KiB with largest block 34-57 KiB across installs.
- Sudden inversion/compression is a newly reported case, not covered by the three
  pose measurements. Synthetic 180-degree inversion reproduced a worst 2-second display window of
  14.9 FPS, callback max 40.632 ms, zero DMA errors; valid later windows
  draw in 6-8 ms. This points to Guest physical work as the main limitation.
  The first draw-time sample across enabling was invalid and excluded; a
  statistics-epoch guard was added to discard such partial frames. Both targets
  compile with this guard; its final hardware retest is pending approval.
- Host interpolation, instance layers, disc batches, native particle service,
  and the separate 2D experiment have not been implemented in this checkpoint.
- Main was not pushed. Pixel Wave 7 source/artifacts remain available for rollback.

## Hardware update incident

A monolithic ROM flash operation lost the USB connection during app-slot erase;
only ota_0 was targeted. Chunked recovery completed with per-chunk hash verification. Device booted,
reported both stored apps correctly, and launched Wave 10 successfully.
No bootloader, partition table, fuse, or app-store changes were requested by the
firmware flash. The prior application packages remain in their existing store.
