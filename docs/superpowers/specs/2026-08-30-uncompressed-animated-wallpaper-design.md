# Uncompressed Animated Wallpaper Design

**Status:** Approved design, pending written-spec review

**Date:** 2026-08-30

**Firmware baseline:** `origin/main@8137385162698cc261f4cb12bd58c2bb821caca8`

**Integration branch:** `codex/integrate-main-dev-hybrid`

## 1. Goal and authority

Replace the existing compressed EEPA v1 animated-wallpaper path with one new,
uncompressed format. Every animation frame must have exactly the same pixel
layout used by the built-in wallpapers on `origin/main`: 466 x 466,
RGB565 little-endian, row-major, 932-byte stride, and 434,312 bytes per frame.

`origin/main` is the architecture and behavior authority. This work must not
move animation policy into main's BSP display implementation, LVGL flush path,
hardware tasks, built-in wallpaper arrays, or static home-wallpaper flow. The
old beyond animation implementation is not protected: EEPA v1, PackBits,
tile/delta records, dense-path decoding, old fixtures, and compatibility logic
are removed rather than preserved.

The existing 5 MiB animation-package limit and 7 MiB SPIFFS partition remain
unchanged. Consequently, the new format supports 2 through 12 frames. The
formal maximum nominal frame rate remains 12 FPS.

## 2. Chosen architecture

Animation remains an add-on image source above main's display boundary.
Firmware validates and prefetches complete raw frames into PSRAM. On the UI
thread it exposes the current buffer through an ordinary `lv_image_dsc_t` with
the same color format, dimensions, stride, and data size as a main built-in
wallpaper. The existing LVGL image and BSP display paths remain unaware that
the source is animated.

The animation worker may use the public storage-reader and memory facilities,
but it must not call LVGL, access board pins, or depend on BSP-private display
implementation. The UI owns descriptor publication and navigation. The BSP
continues to own hardware display submission only.

Three frame slots are retained because a displayed frame can remain borrowed
by LVGL while the next frame is being read. A persistent read-only source,
asynchronous prefetch, absolute presentation deadlines, and late-deadline
reanchoring are retained. Record buffers, decoded-frame copies, tile scratch,
whole-package cache, RLE decoding, delta application, and dense/sparse
selection are removed. A raw frame is read directly into a free aligned PSRAM
slot, verified there, and published without a second pixel copy.

## 3. EEPA v2 byte-level contract

All multibyte integers are unsigned little-endian. CRC is CRC-32/ISO-HDLC with
reflected polynomial `0xedb88320`, initial and final XOR `0xffffffff`, reflected
input/output, and no augmented zero bytes. No native structure padding is
serialized.

### 3.1 Global limits

- Magic: ASCII `EEPA`.
- Format version: 2.
- Pixel format: 1, RGB565 little-endian.
- Canvas: exactly 466 x 466.
- Frame bytes: exactly 434,312.
- Frame count: 2 through 12 inclusive.
- Per-frame duration: at least 100 ticks.
- Total duration: at most 12,000 ticks.
- Tick rate: 1,200 ticks per second.
- Total package length: at most 5,242,880 bytes.
- Frames are complete, independent, row-major images. Compression, tiles,
  frame deltas, padding, and trailing bytes are forbidden.

### 3.2 Fixed 64-byte header

| Offset | Size | Field | Required value or rule |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPA` |
| 4 | 1 | format version | 2 |
| 5 | 1 | pixel format | 1 = RGB565_LE |
| 6 | 2 | reserved | 0 |
| 8 | 2 | width | 466 |
| 10 | 2 | height | 466 |
| 12 | 2 | frame count | 2..12 |
| 14 | 2 | directory entry bytes | 16 |
| 16 | 4 | total duration ticks | sum of entries, <=12,000 |
| 20 | 4 | directory offset | 64 |
| 24 | 4 | payload offset | `64 + frame_count * 16` |
| 28 | 4 | total length | exact package length |
| 32 | 4 | frame bytes | 434,312 |
| 36 | 4 | header CRC32 | `CRC32(bytes[0..35])` |
| 40 | 24 | reserved | all zero |

### 3.3 Fixed 16-byte frame directory entry

| Entry offset | Size | Field | Required value or rule |
| ---: | ---: | --- | --- |
| 0 | 4 | frame offset | canonical offset for this frame |
| 4 | 4 | frame length | exactly 434,312 |
| 8 | 2 | duration ticks | >=100 |
| 10 | 2 | reserved | 0 |
| 12 | 4 | frame CRC32 | CRC32 of all 434,312 frame bytes |

The directory begins at byte 64. The payload immediately follows the last
directory entry. Frame `i` starts at:

```text
64 + frame_count * 16 + i * 434312
```

The total package length is exactly:

```text
64 + frame_count * 16 + frame_count * 434312
```

Every directory offset and length must match these formulas. The last frame
ends at the end of the package. Any gap, padding, overlap, truncation, or
trailing byte is invalid.

## 4. Wallpaper Transfer contract

Wallpaper Transfer v2 retains its common frame header, DATA framing, logical
window, authoritative offset, duplicate-DATA handling, five-minute recovery,
Owner fencing, package SHA-256, COMMIT verification, idempotent commit, and
rollback behavior. The animation file remains an opaque blob during transfer.

Animation negotiation changes to the following single supported package:

- Capabilities reports maximum animation bytes 5,242,880, maximum frames 12,
  maximum nominal FPS 12, maximum duration 12,000 ticks, and package version 2.
- Capability bytes formerly named tile width and tile height are reserved and
  must both be zero.
- Animation BEGIN requires package version 2 and frame count 2..12.
- BEGIN bytes formerly named tile width and tile height are reserved and must
  both be zero.
- The existing outer SHA-256 must cover the complete EEPA v2 file.
- BEGIN metadata must exactly match the validated EEPA v2 header before commit.

Old applications reject the new capability values. New applications reject
old firmware that advertises EEPA v1 or nonzero former tile fields. This is a
fail-closed transition; there is no negotiated fallback.

## 5. Firmware data flow and failures

The playback sequence is:

```text
open immutable committed blob
  -> validate EEPA v2 header and complete directory
  -> reserve three aligned PSRAM frame slots
  -> read one complete raw frame into a free slot
  -> verify its frame CRC32
  -> publish its main-compatible lv_image_dsc_t on the UI thread
  -> release slots no longer borrowed by LVGL
  -> prefetch the next complete frame
```

Only CRC-verified ready slots can be published. A header, directory, length,
reserved-field, read, or frame-CRC failure stops the animation. The UI falls
back to a built-in main static wallpaper. Removal of a corrupt committed item
is scheduled through the existing storage worker; UI and playback callbacks do
not delete files or mutate manifests directly.

Playback teardown cancels pending work, stops timers, retires borrowed frames,
closes the persistent reader, and frees all slots. Navigation and UI ownership
remain single-owner and follow the integration branch's main-based command,
state, and lifecycle boundaries.

## 6. Data reset and compatibility

No EEPA v1 decoder, converter, migration, or stored-package compatibility is
retained. The animation/storage schema is advanced. On the schema transition,
firmware clears the complete custom-wallpaper repository, manifests, staging
files, and transfer recovery checkpoints using the storage-owned worker path.
Static and animated custom user content are both removed.

This schema cleanup does not add animation-specific writes to main-owned Owner,
settings, RTC, or unrelated NVS services. For device acceptance, a one-time
full user-data erase, including NVS and SPIFFS, is authorized before flashing
and testing the new firmware.

The companion application deletes old `.eepa`, `.part`, EEPA v1 fixtures, and
old animated-transfer recovery checkpoints on upgrade. It does not attempt to
convert or resume them.

## 7. Companion application

The companion application generates packages in this order:

```text
decode GIF or video timing frames
  -> center-crop and resize each frame to 466 x 466
  -> independently convert every frame to RGB565_LE
  -> write every complete raw frame to the EEPA v2 payload
  -> write directory and per-frame CRC values
  -> finalize the header and header CRC
  -> calculate the complete-file SHA-256
  -> atomically publish the .eepa file
  -> upload through Wallpaper Transfer v2
```

Every input timing frame produces one complete output frame. Identical adjacent
frames are not merged. The application performs no deduplication, delta,
tiling, PackBits, or other temporal or spatial compression.

Generation preflight enforces 2..12 frames before opening a transfer. Existing
5, 8, and 10 FPS editor options may remain, but the selected duration must be
bounded by `12 / FPS`; the application must not silently truncate, resample,
or drop frames. The 30 FPS experimental profile, build switch, capability
assumptions, documentation, and tests are removed.

The application requires EEPA v2 capabilities with maximum frames 12, maximum
FPS 12, and zero former tile fields before BEGIN. Pairing, Owner identity, MTU,
window credit, authoritative offsets, recovery, package SHA, and COMMITTED
success semantics remain unchanged. The MIME type is
`application/vnd.eepaki.eepa-v2`.

Companion implementation and review are coordinated in Codex task
`01a0526c-396e-7411-a9c7-8a521c01d48d` (`上位机动图开发`).

## 8. Verification

Implementation follows test-driven development. Every production behavior is
introduced by a focused test that is observed failing for the expected reason
before code is changed.

Firmware tests cover:

- valid deterministic 2-frame and 12-frame packages;
- rejection of 1 frame, 13 frames, wrong version, wrong dimensions, wrong
  frame bytes, bad directory offsets, bad lengths, nonzero reserved fields,
  header CRC mismatch, frame CRC mismatch, truncation, gaps, and trailing data;
- exactly one 434,312-byte raw read into the selected frame slot;
- no publication of a partially read or CRC-invalid frame;
- deadline, loop, cancellation, teardown, and borrowed-slot behavior;
- fallback to a main built-in static wallpaper on playback failure;
- Wallpaper ownership, Launcher navigation, BLE v2, commit/rollback, capacity,
  rebind, and storage regression gates;
- source gates forbidding PackBits, RLE, tile, delta, dense-path, EEPA v1,
  worker-to-LVGL calls, board-pin access, and BSP-private display coupling.

A deterministic two-frame EEPA v2 golden fixture is shared across the firmware
host validator, standard-library Python conformance tool, Flutter inspector,
and golden BLE trace. Companion-generated packages are accepted by the
firmware conformance tool. Firmware Capabilities, Flutter decoding, BEGIN, and
the golden transfer trace must match byte for byte.

Companion tests cover raw frame order and bytes, exact formulas, CRC/SHA values,
2/12/13-frame boundaries, duration limits, no identical-frame merging,
capability rejection, pre-BEGIN failure, cleanup of old cache/checkpoints, and
unchanged BLE recovery/COMMITTED behavior.

Completion verification includes `git diff --check`, the full firmware test
suite, ESP-IDF builds for `eebadge_v1` and `eebadge_s3`, Dart formatting,
Flutter static analysis and full tests, and application-scoped Android JVM
tests. Historical results cannot substitute for a current run.

## 9. Device acceptance

Before the first acceptance flash, erase authorized user data, NVS, and SPIFFS.
Flash the new firmware and verify 2-frame and 12-frame uploads, COMMITTED state,
loop timing, CRC rejection, disconnect recovery, leaving and re-entering
Wallpaper, and fallback behavior. Regress main static wallpapers, Launcher,
buttons, display, RTC, PMIC, and other hardware-platform paths. Record the exact
firmware and application commits, build hashes, raw Capabilities bytes, package
hashes, and observed test results.

No success claim is made from bytes sent, file creation, or average timing
alone. Upload succeeds only at COMMITTED, and playback succeeds only when every
presented frame was fully read, CRC-verified, and displayed through main's
existing image path.
