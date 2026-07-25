# Wallpaper BLE Transfer and Flash Repository Design

## Goal

Turn Wallpaper into a persistent product feature. The Flutter App sends either
a generated work or a phone-gallery image over authenticated BLE. Firmware
verifies and commits the image to local Flash, exposes it through a FIFO
repository, and renders it in the existing Wallpaper gallery and fullscreen
views.

The Flutter client is implemented by another engineer. This document and the
versioned protocol specification produced during implementation are the
authoritative integration contract.

## Product behavior

- The current gallery contains four visible entries.
- Entry zero is an immutable built-in image made from
  `codex-clipboard-595df5c4-3ef7-4e7d-ae43-2e3cae99157f.png`.
- The built-in image is resized with high-quality resampling to exactly
  `466 x 466`, preserving the white background and blue artwork.
- The remaining current capacity is three custom images.
- Custom images are appended in FIFO order.
- When custom capacity is full, a successfully committed new image evicts the
  oldest custom image.
- The built-in image is never evicted.
- Empty custom positions render a disabled card labeled `Add from EEPaki`.
- The repository exposes dynamic `count` and `capacity`; BLE commands and
  domain events do not expose fixed slot numbers. Future gallery expansion
  must not require a protocol change.

## Radio lifecycle

Firmware uses ESP-IDF NimBLE in BLE-only mode. Advertising starts only after
the Wallpaper App enters and stops when the App leaves or is destroyed.

Leaving Wallpaper:

- stops advertising;
- disconnects an active transfer session;
- invalidates an uncommitted transfer;
- preserves all committed custom images and the owner bond.

The display/render task cannot block on BLE writes or Flash I/O. Transport and
storage work runs outside the LVGL task and publishes typed progress/state
events.

## Owner pairing and persistence

The first phone uses LE Secure Connections Passkey Entry:

1. Wallpaper displays a newly generated six-digit passkey.
2. Flutter initiates pairing and the operating system asks the user to enter
   that passkey.
3. The GATT transfer characteristics require an encrypted,
   MITM-authenticated connection.
4. On successful pairing, that identity becomes the single device Owner.

The Owner bond and identity are stored in NVS. Later sessions from that phone
reconnect without another passkey. All other bonded or unbonded identities are
denied transfer access. The Owner remains until factory reset, NVS erase, or a
physical whole-Flash erase. A normal application/bootloader/partition-table
upgrade does not clear ownership.

The firmware exposes an internal factory-reset hook that removes the bond,
owner metadata, custom wallpaper index, staging transfers, and custom image
files. Adding a settings UI for that hook is outside this scope.

## Canonical image format

Flutter normalizes both supported input sources before transfer:

```text
width:        466
height:       466
pixel format: RGB565 little-endian
row order:    top to bottom
pixel order:  left to right
stride:       932 bytes
total bytes:  434,312
```

No JPEG, PNG, alpha, EXIF orientation, embedded thumbnail, or animation is
accepted by protocol version 1. Flutter applies orientation, center-crop, and
high-quality resize before RGB565 conversion. Firmware validates every format
field before allocating a staging transaction.

## GATT service

Protocol name: `EEPaki Wallpaper Transfer v1`.

Base service UUID:

```text
A7E50000-7D3B-4F62-8A71-42E0C6B2E001
```

Characteristics:

| Name | UUID | Properties | Security |
| --- | --- | --- | --- |
| Control | `A7E50001-7D3B-4F62-8A71-42E0C6B2E001` | Write, Indicate | encrypted + MITM |
| Data | `A7E50002-7D3B-4F62-8A71-42E0C6B2E001` | Write Without Response | encrypted + MITM |
| Status | `A7E50003-7D3B-4F62-8A71-42E0C6B2E001` | Read, Notify | encrypted + MITM |
| Device Info | `A7E50004-7D3B-4F62-8A71-42E0C6B2E001` | Read | encrypted + MITM |

All integers are little-endian. Every protocol frame begins with:

```c
struct wallpaper_frame_header_v1 {
    uint8_t magic[4];       /* "EEPW" */
    uint8_t version;        /* 1 */
    uint8_t opcode;
    uint16_t payload_length;
    uint32_t transfer_id;
};
```

Control opcodes:

```text
0x01 BEGIN
0x02 QUERY
0x03 COMMIT
0x04 ABORT
```

Response/status opcodes:

```text
0x81 ACCEPTED
0x82 PROGRESS
0x83 COMMITTED
0x84 ABORTED
0xFF ERROR
```

`BEGIN` payload:

```c
struct wallpaper_begin_v1 {
    uint16_t width;          /* 466 */
    uint16_t height;         /* 466 */
    uint16_t stride;         /* 932 */
    uint8_t pixel_format;    /* 1 = RGB565_LE */
    uint8_t name_length;     /* 0..63 UTF-8 bytes */
    uint32_t total_length;   /* 434312 */
    uint8_t sha256[32];
    uint8_t name[];
};
```

Data payload:

```c
struct wallpaper_data_v1 {
    uint32_t offset;
    uint16_t data_length;
    uint16_t reserved;       /* zero */
    uint32_t crc32;
    uint8_t data[];
};
```

The data size is derived from the negotiated ATT MTU; neither side assumes a
fixed MTU. The firmware accepts an offset only when it equals the next expected
offset. An exact retransmission of the last acknowledged frame is idempotent.
Other out-of-order frames return an error with the expected offset.

Status includes protocol state, error code, next expected offset, negotiated
logical window, repository count/capacity, and the committed item identifier
when applicable. A Flutter implementation must use Status flow control rather
than streaming without backpressure.

## Transfer lifecycle

```text
Device Info -> BEGIN -> ACCEPTED -> DATA/PROGRESS -> QUERY -> COMMIT
             -> COMMITTED
```

- `BEGIN` validates ownership, format, size, available Flash, transfer ID, and
  digest metadata before creating a staging file.
- `DATA` validates offset and CRC32 before appending.
- The firmware acknowledges logical windows through Status notifications.
- `QUERY` returns the next expected offset and supports reconnect/resume while
  Wallpaper remains open.
- `COMMIT` requires the complete length and matching SHA-256.
- `ABORT`, leaving Wallpaper, authentication failure, or timeout invalidates
  the staging transaction.
- A temporary disconnect may resume within five minutes if Wallpaper remains
  open and the same Owner reconnects.

## Flash repository and atomicity

The existing `storage` SPIFFS partition stores immutable RGB565 blobs and
staging files. NVS stores two alternating, generation-numbered repository
manifests with CRC protection.

Commit order:

1. finish and sync staging data;
2. verify total size and SHA-256;
3. rename staging data to a unique immutable blob name;
4. write and read-back the next manifest generation;
5. publish the new gallery snapshot;
6. delete an evicted blob only after the new manifest is durable.

On boot, firmware selects the highest valid manifest. It removes abandoned
staging files and unreferenced blobs after reconstructing the committed
repository. A power loss at any step must leave either the old gallery or the
new gallery valid; it must never expose a partially written image.

Normal firmware flashing writes only bootloader, partition table, and
application images, so NVS owner data and SPIFFS wallpapers survive.

## Rendering and memory

The repository provides metadata without loading image pixels. Opening a custom
wallpaper allocates one `434,312`-byte RGB565 buffer from PSRAM, reads the file,
and passes a bounded LVGL image descriptor to the View. Leaving fullscreen
releases that buffer. A failed allocation, short read, invalid file size, or
missing file produces a disabled/missing item rather than an LVGL pointer to
invalid memory.

The built-in `466 x 466` image is generated as a firmware asset during
implementation and does not depend on the writable storage partition.

## Layer ownership

- BLE transport: NimBLE lifecycle, pairing, connection, characteristics, MTU,
  and notifications.
- Transfer service: protocol parsing, transaction state, CRC32/SHA-256,
  backpressure, timeout, and resume.
- Wallpaper repository provider: SPIFFS blobs, NVS manifests, FIFO, recovery,
  and factory reset.
- Wallpaper task/Domain: gallery/page/selection state and typed transfer
  progress snapshots.
- Controller: typed command/state coordination.
- View: gallery, fullscreen image, pairing code, connection state, and transfer
  progress.

No BLE callback or Flash worker touches LVGL. The View never parses protocol
frames or opens files.

## Error model

Version 1 defines stable errors for at least:

```text
UNSUPPORTED_VERSION
NOT_OWNER
AUTH_REQUIRED
BUSY
INVALID_FORMAT
INVALID_LENGTH
INVALID_OFFSET
CHUNK_CRC_MISMATCH
IMAGE_SHA_MISMATCH
FLASH_FULL
FLASH_IO
TIMEOUT
TRANSFER_NOT_FOUND
INTERNAL
```

Errors do not delete committed wallpapers. Flutter may retry only according to
the returned expected offset or by issuing a new `BEGIN`.

## Verification and handoff

Firmware host tests use fake transport and storage ports to cover:

- first-owner pairing and non-owner rejection;
- bond persistence across normal reboot/upgrade;
- reset removal of owner and custom data;
- valid upload, CRC failure, SHA failure, duplicate chunk, invalid offset;
- disconnect/resume and timeout;
- Flash full and I/O failure;
- every commit interruption point and recovery;
- FIFO ordering and eviction;
- dynamic repository capacity;
- corrupt/missing manifest and blob recovery;
- no LVGL calls from transport/storage callbacks.

The protocol document must include byte-level golden frames that the Flutter
engineer can use in Dart tests. Physical verification includes Android pairing,
upload from generated work and phone gallery, progress, reconnect, reboot
persistence, FIFO eviction, fullscreen rendering, and normal firmware upgrade
retention.

The Simulator remains read-only for this firmware task.
