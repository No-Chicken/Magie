> 历史文档：本文件描述 main 合并前的 EEPA/SPIFFS/独立 Launcher 实现。2026-09-06 起当前固件按用户决定采用 main UI、EEGF/EENV 和裸 asset_store；现行合同见 [main 实现合同](../handover/2026-09-06-main-compressed-animation-app-brief.md)，集成取舍见 [清单](../handover/2026-09-06-main-alignment-inventory.md)。旧协议不进入当前固件运行时。

# EEPaki Wallpaper Transfer v1

Status: frozen byte-level integration contract.

This document is authoritative for firmware and Flutter implementations of
`EEPaki Wallpaper Transfer v1`. All multibyte integers are unsigned and
little-endian. Frames are packed byte sequences; native C structure padding is
never sent.

## Canonical image

Version 1 accepts exactly:

| Field | Value |
| --- | --- |
| Width | 466 pixels |
| Height | 466 pixels |
| Stride | 932 bytes |
| Pixel format | `1`, RGB565 little-endian |
| Row/pixel order | top-to-bottom, left-to-right |
| Total length | 434,312 bytes (`0x0006A088`) |
| Name | 0..63 bytes of well-formed UTF-8 |

There is no PNG, JPEG, alpha, EXIF, thumbnail, or animation on the wire.
Orientation, center crop, resize, and RGB565 conversion happen before `BEGIN`.

## GATT service and security

| Attribute | UUID | Properties | Required security |
| --- | --- | --- | --- |
| Service | `A7E50000-7D3B-4F62-8A71-42E0C6B2E001` | primary service | — |
| Control | `A7E50001-7D3B-4F62-8A71-42E0C6B2E001` | Write, Indicate | encrypted + MITM |
| Data | `A7E50002-7D3B-4F62-8A71-42E0C6B2E001` | Write Without Response | encrypted + MITM |
| Status | `A7E50003-7D3B-4F62-8A71-42E0C6B2E001` | Read, Notify | encrypted + MITM |
| Device Info | `A7E50004-7D3B-4F62-8A71-42E0C6B2E001` | Read | encrypted + MITM |

The first successfully paired LE Secure Connections Passkey Entry peer becomes
the single Owner. Protected attributes reject unauthenticated and non-Owner
peers. The Owner bond persists across ordinary firmware upgrades and is
removed only by factory reset, NVS erase, or a physical whole-Flash erase.
Advertising exists only while Wallpaper is open.

## Common header

Every Control, Data, and Status frame begins with this 12-byte header:

| Offset | Size | Field | Value/rule |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPW`: `45 45 50 57` |
| 4 | 1 | version | `01` |
| 5 | 1 | opcode | table below |
| 6 | 2 | payload length | bytes after this header |
| 8 | 4 | transfer ID | client-chosen non-slot identifier |

The receiver requires the input length to equal `12 + payload_length` exactly.
It rejects truncation and trailing bytes. Arithmetic is validated before
forming offsets or pointers.

| Opcode | Name | Characteristic/direction |
| ---: | --- | --- |
| `0x01` | BEGIN | Control, client to firmware |
| `0x02` | QUERY | Control, client to firmware |
| `0x03` | COMMIT | Control, client to firmware |
| `0x04` | ABORT | Control, client to firmware |
| `0x05` | DATA | Data, client to firmware |
| `0x80` | READY | Status, firmware to client |
| `0x81` | ACCEPTED | Status, firmware to client |
| `0x82` | PROGRESS | Status, firmware to client |
| `0x83` | COMMITTED | Status, firmware to client |
| `0x84` | ABORTED | Status, firmware to client |
| `0xFF` | ERROR | Status, firmware to client |

The approved design listed a common header but omitted a numeric DATA opcode.
This v1 contract freeze assigns the next unoccupied request value, `0x05`.
That assignment is normative. A decoder rejects an otherwise valid opcode on
the wrong characteristic.

## Control frames

`QUERY`, `COMMIT`, and `ABORT` have payload length zero. `BEGIN` has:

| Payload offset | Frame offset | Size | Field |
| ---: | ---: | ---: | --- |
| 0 | 12 | 2 | width, exactly 466 |
| 2 | 14 | 2 | height, exactly 466 |
| 4 | 16 | 2 | stride, exactly 932 |
| 6 | 18 | 1 | pixel format, exactly 1 |
| 7 | 19 | 1 | name length, 0..63 |
| 8 | 20 | 4 | total length, exactly 434,312 |
| 12 | 24 | 32 | SHA-256 |
| 44 | 56 | name length | UTF-8 name bytes, no terminator |

The `BEGIN` payload length is exactly `44 + name_length`.

## Data frame

| Payload offset | Frame offset | Size | Field |
| ---: | ---: | ---: | --- |
| 0 | 12 | 4 | offset |
| 4 | 16 | 2 | data length, 1..65,523 |
| 6 | 18 | 2 | reserved, must be zero |
| 8 | 20 | 4 | CRC32 of data bytes only |
| 12 | 24 | data length | data |

The payload length is exactly `12 + data_length`. `offset + data_length`
must not overflow `uint32_t` and must be at most 434,312.

CRC32 is CRC-32/ISO-HDLC: polynomial `0x04C11DB7` (reflected implementation
`0xEDB88320`), initial value `0xFFFFFFFF`, input and output reflected, final
XOR `0xFFFFFFFF`, no augmented zero bytes. It covers only the `data` field.

For ATT MTU `M`, a Write Without Response carries at most `M - 3` attribute
value bytes. A v1 DATA frame consumes 12 common-header bytes and 12 fixed DATA
bytes, so:

```text
max_data_length = min(65523, M - 3 - 12 - 12, 434312 - offset)
                = min(65523, M - 27, remaining)
```

The subtraction is valid only when `M >= 28`. The client must negotiate an MTU
large enough to carry at least one data byte and must derive each chunk size;
it must not assume a fixed MTU.

One protocol frame occupies one complete characteristic value; v1 does not
fragment a frame across multiple characteristic writes. Consequently, the
32-byte Status value requires `M >= 35`, and BEGIN requires
`M >= 3 + 12 + 44 + name_length`, or `M >= 59 + name_length`. A maximum-name
BEGIN therefore requires `M >= 122`; an empty-name BEGIN requires `M >= 59`.
The client negotiates and verifies the required MTU before sending BEGIN.

## Status frame

Every Status frame has a 20-byte payload and total size 32 bytes:

| Payload offset | Frame offset | Size | Field |
| ---: | ---: | ---: | --- |
| 0 | 12 | 1 | protocol state |
| 1 | 13 | 1 | reserved, zero |
| 2 | 14 | 2 | stable error code |
| 4 | 16 | 4 | next expected offset |
| 8 | 20 | 2 | logical window, in DATA frames |
| 10 | 22 | 2 | repository count |
| 12 | 24 | 2 | repository capacity |
| 14 | 26 | 2 | reserved, zero |
| 16 | 28 | 4 | committed item ID |

Protocol states are `0 IDLE`, `1 RECEIVING`, `2 VERIFYING`, `3 COMMITTED`,
`4 ABORTED`, and `5 ERROR`.

| Opcode | Required state | Other invariants |
| --- | --- | --- |
| READY | IDLE | transfer ID, error, next offset, logical window, and item ID zero |
| ACCEPTED | RECEIVING | error and item ID zero |
| PROGRESS | RECEIVING or VERIFYING | error and item ID zero |
| COMMITTED | COMMITTED | error zero; item ID nonzero |
| ABORTED | ABORTED | error and item ID zero |
| ERROR | ERROR | error nonzero; item ID zero |

`repository_count` includes the immutable built-in item.
`repository_capacity` is the current total capacity and is not a fixed slot
protocol. `repository_count <= repository_capacity`.

`READY (0x80)` is the frozen-v1 erratum for the initial readable Status.
The original text defined IDLE but omitted its legal Status opcode, making an
exact initialized characteristic impossible. Firmware encodes READY through
the authoritative Status codec at initialization and each Wallpaper OPEN.
This correction predates the Flutter implementation and does not renumber any
existing opcode.

### Stable error codes

| Value | Name | Meaning |
| ---: | --- | --- |
| `0x0000` | NONE | no error |
| `0x0001` | UNSUPPORTED_VERSION | protocol version is not supported |
| `0x0002` | NOT_OWNER | authenticated peer is not the Owner |
| `0x0003` | AUTH_REQUIRED | encrypted MITM authentication is absent |
| `0x0004` | BUSY | another operation/transfer owns the service |
| `0x0005` | INVALID_FORMAT | canonical image fields do not match |
| `0x0006` | INVALID_LENGTH | a frame or transfer length is invalid |
| `0x0007` | INVALID_OFFSET | DATA is not the accepted next/duplicate frame |
| `0x0008` | CHUNK_CRC_MISMATCH | DATA CRC32 differs |
| `0x0009` | IMAGE_SHA_MISMATCH | completed-image SHA-256 differs |
| `0x000A` | FLASH_FULL | staging/commit space is unavailable |
| `0x000B` | FLASH_IO | persistent I/O failed |
| `0x000C` | TIMEOUT | resumable session expired |
| `0x000D` | TRANSFER_NOT_FOUND | transfer ID has no resumable transaction |
| `0x000E` | INTERNAL | invariant/unclassified firmware failure |

Errors never remove committed wallpapers.

## Integrity

The `BEGIN.sha256` is SHA-256 as defined by FIPS 180-4 over exactly the complete
434,312 raw canonical RGB565_LE bytes, from byte zero through byte 434,311.
There is no salt, prefix, filename, length field, or hexadecimal text in the
hash input. The 32 raw digest bytes are sent in normal SHA-256 display order.
`COMMIT` succeeds only after complete length and digest verification.

## Flow control, duplicates, and resume

`logical_window` is the maximum number of DATA frames the client may send
after the latest ACCEPTED/PROGRESS before waiting for another Status. A value
of zero grants no DATA frames. The client must not stream beyond that grant.
`next_expected_offset` cumulatively acknowledges durable sequential bytes.

Normal DATA is accepted only at `next_expected_offset`. If a Status is lost,
an exact retransmission of the most recently accepted DATA frame—same transfer
ID, offset, length, CRC, and bytes—is idempotent: firmware does not append it
again and repeats the current Status. Any other old, future, overlapping, or
changed frame produces `INVALID_OFFSET`; its ERROR carries the authoritative
`next_expected_offset`. The client then follows that offset or starts a new
BEGIN.

QUERY returns current Status and is the resume primitive. A temporary
disconnect is resumable for at most 300 seconds (five minutes) only while
Wallpaper remains open and the same Owner reconnects. Leaving Wallpaper,
ABORT, authentication failure, timeout, or factory reset invalidates staging.
A successful COMMIT is final and returns a stable repository item ID.

```mermaid
sequenceDiagram
    participant F as Flutter Owner
    participant W as EEPaki firmware
    F->>W: Read Device Info
    F->>W: BEGIN (Control Write)
    W-->>F: ACCEPTED (next=0, window=N)
    loop within each logical window
        F-)W: DATA (Write Without Response)
        W-->>F: PROGRESS (next offset, next window)
    end
    F->>W: QUERY
    W-->>F: PROGRESS (next=434312)
    F->>W: COMMIT
    W-->>F: PROGRESS (VERIFYING)
    W-->>F: COMMITTED (item ID)
```

### Client retry table

| Error/event | Client action |
| --- | --- |
| lost Status / temporary disconnect | reconnect same Owner within 300 s, send QUERY |
| INVALID_OFFSET | use ERROR.next_expected_offset; retransmit only the exact last frame or continue there |
| CHUNK_CRC_MISMATCH | recompute and resend the same offset within the current grant |
| BUSY | stop sending; QUERY current transfer or retry BEGIN after the active operation ends |
| AUTH_REQUIRED | complete encrypted MITM pairing, then retry |
| NOT_OWNER | do not retry from that identity |
| INVALID_FORMAT / INVALID_LENGTH | fix encoding and issue a new BEGIN |
| IMAGE_SHA_MISMATCH | regenerate canonical bytes/digest and issue a new BEGIN |
| FLASH_FULL | free device space; then issue a new BEGIN |
| FLASH_IO | stop; after a bounded backoff, QUERY once or issue a new BEGIN |
| TIMEOUT / TRANSFER_NOT_FOUND | issue a new BEGIN |
| UNSUPPORTED_VERSION | use a mutually supported protocol version |
| INTERNAL | stop the stream; retry a new BEGIN once after reconnect, then surface failure |

## Golden byte vectors

Spaces separate bytes. The example transfer ID `0x01020304` is encoded
`04 03 02 01`. The illustrative BEGIN digest is bytes `00` through `1F`.

```text
BEGIN name="A" (57 bytes)
45 45 50 57 01 01 2D 00 04 03 02 01
D2 01 D2 01 A4 03 01 01 88 A0 06 00
00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F
10 11 12 13 14 15 16 17 18 19 1A 1B 1C 1D 1E 1F 41

QUERY
45 45 50 57 01 02 00 00 04 03 02 01

COMMIT
45 45 50 57 01 03 00 00 04 03 02 01

ABORT
45 45 50 57 01 04 00 00 04 03 02 01

DATA offset=0, data=01 02 03 04, CRC32=0xB63CFBCD
45 45 50 57 01 05 10 00 04 03 02 01
00 00 00 00 04 00 00 00 CD FB 3C B6 01 02 03 04

ACCEPTED next=0, window=4, repository=1/4
45 45 50 57 01 81 14 00 04 03 02 01
01 00 00 00 00 00 00 00 04 00 01 00 04 00 00 00 00 00 00 00

PROGRESS next=4, window=4, repository=1/4
45 45 50 57 01 82 14 00 04 03 02 01
01 00 00 00 04 00 00 00 04 00 01 00 04 00 00 00 00 00 00 00

COMMITTED next=434312, repository=2/4, item_id=0x11223344
45 45 50 57 01 83 14 00 04 03 02 01
03 00 00 00 88 A0 06 00 00 00 02 00 04 00 00 00 44 33 22 11

ABORTED next=0, repository=1/4
45 45 50 57 01 84 14 00 04 03 02 01
04 00 00 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
```

ERROR golden frames below use state ERROR, next offset zero, logical window
zero, repository 1/4, and item ID zero. Only the two error-code bytes vary:

```text
UNSUPPORTED_VERSION
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 01 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
NOT_OWNER
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 02 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
AUTH_REQUIRED
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 03 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
BUSY
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 04 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
INVALID_FORMAT
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 05 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
INVALID_LENGTH
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 06 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
INVALID_OFFSET
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 07 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
CHUNK_CRC_MISMATCH
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 08 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
IMAGE_SHA_MISMATCH
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 09 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
FLASH_FULL
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 0A 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
FLASH_IO
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 0B 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
TIMEOUT
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 0C 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
TRANSFER_NOT_FOUND
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 0D 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
INTERNAL
45 45 50 57 01 FF 14 00 04 03 02 01 05 00 0E 00 00 00 00 00 00 00 01 00 04 00 00 00 00 00 00 00
```

For an `INVALID_OFFSET` response, replace bytes 16..19 with the actual
little-endian `next_expected_offset`; the zero in the generic golden frame is
not a reset instruction.

## Firmware codec ownership contract

The firmware codec allocates nothing and performs no BLE or storage access.
On successful decode, the name, SHA-256, and DATA pointers refer directly into
the caller-owned input buffer. The caller must keep those bytes alive and
unchanged for the complete use of the decoded frame; the codec never retains
them after the call. Decode failure leaves its output object unchanged.

Status encoding validates the entire value and output capacity before writing.
On any failure it returns zero and leaves every output byte unchanged.
