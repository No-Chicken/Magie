# Animated wallpaper Flutter handoff

> Historical, non-normative snapshot. It is superseded by
> `docs/protocols/wallpaper-animation-package-v2.md` and must not be used by
> current tooling, builds, tests, or companion implementations.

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
| `esp32/tools/README.md` | `b119d9fcaa1d085ec7e3f9f92afcb79f5f58c7f4790ecc87d230d5a9b6fd722d` |
| `esp32/tools/wallpaper-animation/README.md` | `ee799df56bd035cc7bc06dc145c4b28607b6edd147818ac7fefa6911dab884b4` |
| `esp32/tools/wallpaper-animation/eepa_conformance.py` | `0700b772f7a46a558a95dd8a650ee64492c11d838369c2168763ac78686bfce9` |
| `esp32/tools/wallpaper-animation/ble_upload.ps1` | `0c21adb330397f1b14c2dc3b2de559c2c586bc8d3a04d38d768990bd70e6734f` |
| `esp32/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin` | `5d8111cce0e6ebf48789513365c9ec9eacad2fdd462da42f1f96b209267062d3` |
| `esp32/tests/fixtures/wallpaper-animation/eepa-bad-frame-crc.bin` | `d4cc5760f4ae511708cea2bc03e6204de7b267271569567a0ae7a3d3fdd80a10` |
| `esp32/tests/fixtures/wallpaper-animation/eepa-bad-rle.bin` | `fa485b1e78e41beb25ff77de015fc175a21bfaf5eda86f2bd35ee3a3e55aa581` |
| `esp32/tests/fixtures/wallpaper-animation/transfer-v2-golden.json` | `ad9c7013f0c54b6c2a09db5ffd0c2fa619182affff3c8e08b5ac6b9a1c6dd668` |

This handoff deliberately does not hash itself.

## Request-driven Owner rebind

Implement the byte contract in `docs/protocols/wallpaper-rebind-v1.md`; do not
change Wallpaper v1/v2 media bytes. Opening Wallpaper only makes scoped
advertising available. It does not arm pairing or display a passkey.

Execute this exact order:

```text
connect while Wallpaper is open
discover A7E50007-7D3B-4F62-8A71-42E0C6B2E001
subscribe Notify
generate a cryptographically random nonzero 16-byte nonce
write REQUEST with response
wait for matching ARMED
call createBond() on the same connection
confirm the device-displayed code before the original deadline
wait for matching SUCCEEDED
disconnect, reconnect, rediscover encrypted characteristics
read Capabilities and issue the existing v1/v2 QUERY
```

Missing Rebind characteristic means unsupported firmware; show an upgrade
requirement and never fall back to unauthenticated Control. A connection
failure maps to `device busy or Wallpaper not open`. A `BUSY` status never
extends or reassigns the active request window. Local `removeBond` does not
change the device Owner. Timeout, cancel, disconnect, security failure, and
pre-commit persistence/authorization failure preserve or restore the old Owner
and its bond.

An existing device Owner is not itself busy. A distinct phone may receive
`ARMED` and replace it whenever no media upload/cleanup is active; active media
transfer returns matching `BUSY/BUSY`. Playback alone remains eligible. The
six-digit code appears in a compact device popup. If the user taps its ×, the
device publishes `CANCELED` when possible and disconnects the candidate, so the
APP must terminate that attempt and may retry after reconnecting.

The six-digit passkey is visible only on the EEPaki display. Never expect it in
REQUEST, status, another read, or a notification. Start the 30-second UX timer
from matching `ARMED`, but treat the device's original monotonic deadline as
authoritative: `createBond()` does not pause or restart it. On a terminal
notification, validate its matching nonce before changing the attempt UI.
When decoding a `CANCEL` result during an active session, do not require every
status nonce to equal the just-sent `CANCEL` nonce: an ordinary stale or
nonmatching `CANCEL` returns the active transaction nonce. Correlate the
returned state and the active-attempt nonce; this current-status result is not
acknowledgement that the stale cancel closed the window. Without an active
session, do not assume a current-status nonce echoes the incoming `CANCEL`
either.

Do not interpret every `ERROR` as proof that the old Owner remains
authoritative. `SECURITY_FAILED` and `PERSIST_FAILED` are pre-commit failures;
the old Owner is preserved. `ERROR/INTERNAL` can occur either before commit or
after the new Owner was durably persisted, authorized, and marked
`OWNER_COMMITTED` but old-bond, staging, or journal cleanup failed. A matching
`SUCCEEDED` proves the new Owner is authoritative. For `ERROR/INTERNAL`, close
the attempt UI, disconnect, reconnect with the candidate bond, rediscover the
encrypted characteristics, and probe Capabilities plus the existing QUERY.
Successful Owner-only access identifies the candidate as the new Owner;
failure must be reported as indeterminate/retryable rather than blindly
claiming that the old Owner survived. Boot reconciliation retries any committed
cleanup.

Production capability negotiation replaces local defaults. After matching
`SUCCEEDED`, reconnect with encryption/MITM, rediscover all handles, validate
Capabilities, and send the existing static-v1 or animation-v2 QUERY before
resuming normal gallery/transfer behavior.

### Dart value model and codec pseudocode

Keep wire values independent of widget state:

```dart
enum RebindOpcode { request, cancel }
enum RebindState { idle, armed, busy, succeeded, expired, canceled, error }

final class RebindStatus {
  const RebindStatus(this.state, this.error, this.remainingSeconds, this.nonce);
  final RebindState state;
  final int error;              // uint16, stable wire value
  final int remainingSeconds;   // uint16, 0..30
  final Uint8List nonce;        // exactly 16 bytes, copied/immutable to caller
}
```

Use a 28-byte `ByteData` request buffer. The request has no reserved bytes.
Map semantic opcodes explicitly; never serialize `enum.index`. Write every
offset exactly as below:

```dart
void putU16(ByteData b, int offset, int value) =>
    b.setUint16(offset, value, Endian.little);
void putU32(ByteData b, int offset, int value) =>
    b.setUint32(offset, value, Endian.little);

const int rebindOpcodeRequest = 0x01;
const int rebindOpcodeCancel = 0x02;

int crc32IsoHdlc(Uint8List bytes) {
  var crc = 0xffffffff;
  for (final byte in bytes) {
    crc ^= byte;
    for (var bit = 0; bit < 8; bit++) {
      crc = (crc & 1) != 0 ? (crc >>> 1) ^ 0xedb88320 : crc >>> 1;
    }
  }
  return (crc ^ 0xffffffff) & 0xffffffff;
}

Uint8List encodeRebindRequest(RebindOpcode opcode, Uint8List nonce) {
  if (nonce.length != 16 || nonce.every((byte) => byte == 0)) {
    throw ArgumentError('nonce must be 16 bytes and nonzero');
  }
  final request = ByteData(28);
  final bytes = request.buffer.asUint8List();
  bytes.setAll(0, const [0x45, 0x45, 0x50, 0x52]); // EEPR, offsets 0..3
  request.setUint8(4, 0x01);                       // version
  final opcodeWire = switch (opcode) {
    RebindOpcode.request => rebindOpcodeRequest,
    RebindOpcode.cancel => rebindOpcodeCancel,
  };
  request.setUint8(5, opcodeWire);
  request.setUint16(6, 16, Endian.little);
  bytes.setRange(8, 24, nonce);
  request.setUint32(24, crc32IsoHdlc(bytes.sublist(0, 24)), Endian.little);
  return bytes;
}
```

The CRC implementation must use width 32, polynomial `0x04c11db7` (reflected
`0xedb88320`), init `0xffffffff`, refin/refout true, and xorout `0xffffffff`.
Its `123456789` check is `0xcbf43926`. Decode a notification only when it is
exactly 32 bytes, validates magic/version/payload length `20`, enum ranges,
remaining `0..30`, and the little-endian CRC at offset 28 equals
`crc32IsoHdlc(bytes[0..27])`. Use
`ByteData.setUint16(offset, value, Endian.little)` and
`ByteData.setUint32(offset, value, Endian.little)` for encoder fields; use the
matching `getUint16/getUint32(..., Endian.little)` calls when decoding.
The status nonce slot is always 16 bytes at offsets 8..23. Match it to the
attempt for valid decisions, but do not impose a universal nonzero rule: an
exact-length malformed request can yield a diagnostic error with sixteen zero
nonce bytes.

### Rebind source bindings

These hashes bind the Flutter implementation to the shipped firmware codec
and the complete protocol document. They are lowercase SHA-256 and must be
updated together only after the bound source is final.

| Source path | SHA-256 |
| --- | --- |
| `esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.h` | `8ea3ff91782b7ebed5a94356dd96e74643a29f087aa6c377cf30315f34174f38` |
| `esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.c` | `37e6c3aac0edfabb2cff7a7e14e26b6f5162f0c470c31d9d6f64d721c7587eba` |
| `docs/protocols/wallpaper-rebind-v1.md` | `d5b57bb66e2876661352d90335bc9300c75dc9df86da130e4dfc1a523eff49e2` |
