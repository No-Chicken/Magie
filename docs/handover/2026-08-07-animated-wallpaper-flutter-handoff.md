# Animated wallpaper Flutter handoff

Implement against the frozen contracts
`wallpaper-animation-package-v1.md` and `wallpaper-transfer-v2.md`; do not
change v1 behavior or Device Info (`EEPaki Wallpaper Transfer v1`). This is an
implementation contract, not Flutter source code.

## GIF to EEPA

Decode GIF into a full RGBA canvas sequence, not independent image records.
Honor image offsets and disposal: 0/1 retain, 2 restores the affected rectangle
to transparent/black background, 3 restores the exact saved pre-frame canvas.
Apply transparency before compositing; after each composited display frame,
replace transparent pixels with opaque black. Apply EXIF/orientation before
geometry. Scale proportionally then center-crop-to-fill 466 x 466; no letterbox.

Resample display timing to a 1200 Hz tick clock. Each encoded frame is at least
100 ticks; merge unchanged adjacent frames by adding duration; never encode an
empty delta. Cap at 12 FPS, 120 frames, 12000 ticks and 5 MiB; lower frame rate
or shorten with an explicit preview before upload, and reject locally if still
outside a bound. Convert each RGB channel by RGB565 truncation, serialize each
pixel little-endian, split 16x16 row-major tiles, compare each tile to the prior
complete frame, and emit sorted changed tiles. First frame is all 900 tiles.
PackBits is canonical: repeat runs >=2, literal otherwise, maximal 128-pixel
runs. Use four-byte aligned frame record starts and zero alignment padding.

## Transfer interaction

Read Capabilities only after Windows/Android/iOS completes encrypted MITM Owner
pairing. Validate magic/schema/CRC, v2/media bits, 466 dimensions, RGB565,
limits and EEPA version. Send v2 QUERY, then the exact v2 BEGIN: package SHA-256
is raw SHA-256 over every EEPA byte and all metadata matches the EEPA header.
Before BEGIN, require the negotiated ATT MTU/PDU `M` to satisfy all whole-frame
minima: Status `M >=35`, BEGIN `M >=71 + UTF-8 name bytes` (maximum 134), and
DATA `M >=28`. Use their maximum as the actual session minimum; then derive
every DATA payload as `min(65523, M-27, remaining)`, never a hard-coded chunk.
Subscribe Status before BEGIN.

Use Status logical-window credits: send at most its grant of whole DATA frames,
then wait. Show byte and package-validation progress. After reconnect (up to 300
seconds), issue QUERY with the same transfer ID and resume at `next_offset`; an
exact duplicate last DATA is legal, other offset errors follow `next_offset`.
On BUSY stop sending and display “Wallpaper is busy; wait for playback/upload to
finish”; do not abort someone else. Stable error copy: INVALID_ANIMATION “The
animation package is invalid”, RESOURCE_LIMIT “The animation exceeds device
limits”, UNSUPPORTED_MEDIA “This device cannot accept this media”, AUTH_REQUIRED
“Pair with the owner device”, NOT_OWNER “This phone is not the owner”, and all
other stable errors use the frozen v2 retry table. COMMIT only after full
transfer; wait through VERIFYING and show COMMITTED item ID. ABORT on local
cancel/failure where ownership is known.

Gallery and fullscreen share the existing three-custom-item FIFO (static and
animated together). Gallery shows only animation frame 0; fullscreen loops
forever and exiting immediately stops playback and returns to frame 0. During
an active upload, show frame 0 and do not request playback. During playback,
BEGIN yields BUSY. Keep progress/resume/failed state in UI; no raw animation
pixels pass through UI event contracts.

## Acceptance and reproducibility

From `esp32`:

```powershell
python .\tools\wallpaper-animation\eepa_conformance.py inspect .\tests\fixtures\wallpaper-animation\eepa-two-frame-valid.bin
python .\tools\wallpaper-animation\eepa_conformance.py inspect .\tests\fixtures\wallpaper-animation\eepa-bad-frame-crc.bin   # nonzero
python .\tools\wallpaper-animation\eepa_conformance.py inspect .\tests\fixtures\wallpaper-animation\eepa-bad-rle.bin         # nonzero
python .\tools\wallpaper-animation\eepa_conformance.py verify-trace .\tests\fixtures\wallpaper-animation\transfer-v2-golden.json
.\tools\wallpaper-animation\ble_upload.ps1 -DeviceName EEPaki -Package .\tests\fixtures\wallpaper-animation\eepa-two-frame-valid.bin -WallpaperName Blink -DryRunTrace .\.cache\wallpaper-animation-trace.json
```

Acceptance: valid fixture inspects; both malformed fixtures fail at the named
target layer; golden and dry-run traces verify identically; GIF disposal and
transparent-black cases produce deterministic EEPA; unchanged durations merge;
oversize input is rejected before BLE; capability CRC/limits, pairing, MTU,
window, resume, BUSY, stable errors, gallery cover, fullscreen loop and exit are
all exercised.

## SHA-256 manifest (non-self-referential)

| Artifact | SHA-256 |
| --- | --- |
| `docs/protocols/wallpaper-animation-package-v1.md` | `5519ed85e6bae81894ea0bf8295bd545d5150557f34d980b68c7246177f46123` |
| `docs/protocols/wallpaper-transfer-v2.md` | `4c387c698b2ff2deaf1186bb94264daf3cbee9bc36a5aa2a9a1f0c324c428a07` |
| `esp32/tools/README.md` | `057723572ff8525eb28f0c34de17d0e2b09bc008f4278e307aff22f0cbd7c686` |
| `esp32/tools/wallpaper-animation/README.md` | `ee799df56bd035cc7bc06dc145c4b28607b6edd147818ac7fefa6911dab884b4` |
| `esp32/tools/wallpaper-animation/eepa_conformance.py` | `9c054582b4f303946acf8613a92d6df9423292b4a36db4684497ffd8bc935e6e` |
| `esp32/tools/wallpaper-animation/ble_upload.ps1` | `0c21adb330397f1b14c2dc3b2de559c2c586bc8d3a04d38d768990bd70e6734f` |
| `esp32/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin` | `5d8111cce0e6ebf48789513365c9ec9eacad2fdd462da42f1f96b209267062d3` |
| `esp32/tests/fixtures/wallpaper-animation/eepa-bad-frame-crc.bin` | `d4cc5760f4ae511708cea2bc03e6204de7b267271569567a0ae7a3d3fdd80a10` |
| `esp32/tests/fixtures/wallpaper-animation/eepa-bad-rle.bin` | `fa485b1e78e41beb25ff77de015fc175a21bfaf5eda86f2bd35ee3a3e55aa581` |
| `esp32/tests/fixtures/wallpaper-animation/transfer-v2-golden.json` | `ad9c7013f0c54b6c2a09db5ffd0c2fa619182affff3c8e08b5ac6b9a1c6dd668` |

This handoff deliberately does not hash itself.
