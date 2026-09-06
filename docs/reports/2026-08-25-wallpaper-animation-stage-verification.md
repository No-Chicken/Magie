# Wallpaper animation stage verification — 2026-08-25

> Historical, non-normative verification record. Its animation format was
> retired and is superseded by `docs/protocols/wallpaper-animation-package-v2.md`.

## Scope

This stage keeps BLE v2 and EEPA v1 wire/storage formats unchanged while
hardening the end-to-end animated wallpaper path:

- strict idle `QUERY(0)` readiness and BLE 2M PHY request diagnostics;
- sequential buffered validation and bounded SPIFFS reclaim for upload safety;
- upload-capacity fail-closed behavior without blocking the Wallpaper catalog
  or already committed playback;
- shared RGB565 little-endian image submission for static and animated media;
- absolute 1200-tick/s presentation deadlines with overrun re-anchoring;
- dense-frame decode into PSRAM frame buffers and single full-frame display
  submission;
- a persistent read-only blob reader, two bounded record buffers and async
  prefetch, with generation/stop/OOM-safe fallback;
- package-cache and frame-count/duration/record-size capability gates that are
  independent of item ID, blob key and the observed sample geometry.

No BLE field, opcode, error code, EEPA record, manifest, or blob format was
changed.

## Automated verification

The animation-specific Host tests were configured with CMake/Ninja and the
installed Clang toolchain because this Windows host has no MinGW Makefiles
backend:

- `WALLPAPER_ANIMATION_PACKAGE_TESTS_OK`
- `WALLPAPER_ANIMATION_CORE_TESTS_OK cases=5`
- `WALLPAPER_ANIMATION_PLAYER_TESTS_OK`
- `EEBADGE_SPIFFS_RECLAIM_HOST_OK cases=3 step=65536
  target=3182572 fail_closed=1`
- `WALLPAPER_ANIMATION_PERFORMANCE_ARCH_OK cache=package-gated
  record_buffers=2 reader=persistent-ro dense_threshold=450 frames=2-120
  storage_usable=6353217 slots=3 deadline=reanchor`
- `EEBADGE_PROJECT_STRUCTURE_OK legacy_paths=0 animation_bsp=bounded`
- `git diff --check`: clean

The complete ESP-IDF 5.5.4 `eebadge_v1` build produced:

- application BIN: 4,292,256 bytes
- application BIN SHA256:
  `b3121ce98c5fe30caeded1367dcd1942350e37b115acfb87035f276f82414f13`
- ELF SHA256:
  `82325deca3a212e44512872eb6871f44bfd50a9e6e54ae6701e96eaf31e71438`
- runtime boot log ELF prefix: `82325deca...`

The repository-wide PowerShell suite was also attempted. It is not a clean
release signal on this host because its scripts require an unavailable MinGW
Makefiles backend, an external simulator revision/source checkout, and contain
a pre-existing reviewed SHA gate for `esp_lcd_touch_cst9217/CMakeLists.txt`
that does not match the current HEAD file. The animation-specific tests and
the real ESP-IDF build above are clean.

## Real-device verification

Device: ESP32-S3 USB serial `COM4`, BLE MAC `7C:4F:AD:BC:25:82`.

The preserved catalog opened item 9 / `wp_00000009.bin` (3,103,990 bytes).
The EEPA contains 11 frames, each 240 ticks, for a 2.2-second loop at 5 FPS.
Two measurement windows covered 398 presentations and at least 36 complete
loops:

| Metric | Result |
| --- | ---: |
| Mean frame period | about 199.98 ms |
| Effective frame rate | about 5.000 FPS |
| Period p50 / p95 | 200.0 / 212–213 ms |
| Record read p50 / p95 | 68.1 / 341–342 ms |
| Decode/apply p50 / p95 | 74.1 / 75.4 ms |
| LCD flush p50 / p95 | 111.5 / about 204 ms |
| Dropped / re-anchored | 0 / 0 |

All frames used `dense_prefetched_fullframe`; each record performed one
sequential read. The 3.1 MB package cache correctly failed its PSRAM capacity
gate (largest free block 2 MB) and safely fell back to the persistent reader
plus two-record async prefetch. There was no prefetch underflow or frame-order
failure.

During playback there was no WDT, panic, assert, brownout, reset, upload, GC,
staging, COMMIT, or Wallpaper storage write. The upload-space gate remained
closed while the catalog and existing item playback remained available.

## Excluded local artifacts

Diagnostic caches, extracted EEPA data, serial/storage captures, build trees,
generated SDK configuration and firmware binaries remain local and are not
part of the commit.
