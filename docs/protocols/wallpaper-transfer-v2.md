> 历史文档：本文件描述 main 合并前的 EEPA/SPIFFS/独立 Launcher 实现。2026-09-06 起当前固件按用户决定采用 main UI、EEGF/EENV 和裸 asset_store；现行合同见 [main 实现合同](../handover/2026-09-06-main-compressed-animation-app-brief.md)，集成取舍见 [清单](../handover/2026-09-06-main-alignment-inventory.md)。旧协议不进入当前固件运行时。

# EEPaki Wallpaper Transfer v2

Status: current normative transfer extension. Wallpaper Transfer v1 remains
frozen for existing static-media callers; Service, Control, Data, Status and
Device Info UUIDs remain unchanged, and Device Info remains exactly
`EEPaki Wallpaper Transfer v1`. Closing/reopening Wallpaper returns initial v1
READY. Transfer v2 is selected after authenticated Capabilities discovery and a
v2 QUERY. Animation media is accepted only as the raw package defined by
`wallpaper-animation-package-v2.md`; there is no legacy animation-package
negotiation or fallback.

All multibyte values are unsigned little-endian. CRC-32/ISO-HDLC uses polynomial
`0x04C11DB7` / reflected `0xEDB88320`, init/final XOR `0xffffffff`, reflected
input/output and no augmented zeros. Common header, opcode values, DATA framing,
logical-window credits, exact duplicate DATA acceptance, five-minute resume, and
Owner fencing are byte/behavior compatible with frozen v1.

## Discovery and security

Capabilities UUID is `A7E50005-7D3B-4F62-8A71-42E0C6B2E001`: Read only,
encrypted + MITM, same authenticated Owner access as Device Info. The OS pairing
UI performs LE Secure Connections passkey pairing. Unauthenticated peers are
rejected; the first paired Owner is fenced from other peers. Advertising exists
only while Wallpaper is open. No protocol/transfer error deletes a committed item.

Capabilities is exactly 32 bytes:

| Offset | Size | Value |
| ---: | ---: | --- |
| 0 | 4 | ASCII `EEPC` |
| 4 | 1 | schema 1 |
| 5 | 1 | transfer mask `03` (v1, v2) |
| 6 | 1 | media mask `03` (static, EEPA) |
| 7 | 1 | RGB565_LE = 1 |
| 8 | 2 | width 466 |
| 10 | 2 | height 466 |
| 12 | 4 | max animation bytes 5242880 |
| 16 | 2 | max frames 12 |
| 18 | 2 | max nominal FPS 12 |
| 20 | 4 | max duration ticks 12000 |
| 24 | 1 | reserved 0 |
| 25 | 1 | reserved 0 |
| 26 | 1 | EEPA version 2 |
| 27 | 1 | flags 0 |
| 28 | 4 | `CRC32(bytes[0..27])` |

## Common frame header and v2 BEGIN

Every Control, Data, and Status frame has this **total 12-byte common header**
(the four magic bytes are included in the 12, not prepended to it). Length must
equal `12 + payload_length` exactly; one frame is one complete attribute value.

| Frame offset | Size | Field | Rule |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPW` |
| 4 | 1 | version | 2 |
| 5 | 1 | opcode | value below |
| 6 | 2 | payload length | exact bytes after offset 12 |
| 8 | 4 | transfer ID | client-chosen, little-endian |

Opcode values are BEGIN=01, QUERY=02, COMMIT=03, ABORT=04, DATA=05, READY=80,
ACCEPTED=81, PROGRESS=82, COMMITTED=83, ABORTED=84, ERROR=ff. QUERY/COMMIT/ABORT
have no payload. v2 BEGIN totals `68 + name_length` bytes: its 56-byte payload
starts at frame offset 12:

| Payload offset | Frame offset | Size | Field | Required value/rule |
| ---: | ---: | --- | --- | --- |
| 0 | 12 | 2 | width | 466 |
| 2 | 14 | 2 | height | 466 |
| 4 | 16 | 1 | pixel format | 1 RGB565_LE |
| 5 | 17 | 1 | media kind | 2 EEPA animation |
| 6 | 18 | 1 | name bytes | 0..63 well-formed UTF-8 |
| 7 | 19 | 1 | reserved | 0 |
| 8 | 20 | 4 | package length | exact EEPA length, 1..5242880 |
| 12 | 24 | 2 | frames | 2..12 |
| 14 | 26 | 1 | package version | 2 |
| 15 | 27 | 1 | reserved | 0 |
| 16 | 28 | 4 | total ticks | <=12000 |
| 20 | 32 | 1 | reserved | 0 |
| 21 | 33 | 1 | reserved | 0 |
| 22 | 34 | 2 | reserved | 0 |
| 24 | 36 | 32 | SHA-256 | raw digest over entire EEPA package, byte 0 through final byte |
| 56 | 68 | N | name | UTF-8, no terminator |

The SHA input has no prefix, filename, length field, salt, or hexadecimal text.
Before COMMIT, BEGIN dimensions, package length, frame count, package version,
total ticks, and complete-file SHA-256 must match the validated raw EEPA v2
header and bytes. DATA has the
frozen 12-byte payload prefix: u32 offset, u16 data length (1..65523), u16 zero
reserved, u32 `CRC32(data)`, followed by data. Its payload is exactly
`12 + data_length`; `offset + data_length` cannot overflow or exceed package
length. For negotiated ATT MTU `M`, maximum data is
`min(65523, M - 27, package_length - offset)`. Status requires ATT MTU/PDU
`M >=35`; v2 BEGIN requires `M >= 71 + name_length` (maximum 134); DATA
requires `M >=28`. None of these frames are fragmented across characteristic
writes.

## Status, flow, retry, and errors

Status is exactly 32 bytes: common header plus this 20-byte payload.

| Payload offset | Frame offset | Size | Field | Rule |
| ---: | ---: | --- | --- | --- |
| 0 | 12 | 1 | state | IDLE=0, RECEIVING=1, VERIFYING=2, COMMITTED=3, ABORTED=4, ERROR=5 |
| 1 | 13 | 1 | reserved | 0 |
| 2 | 14 | 2 | stable error | 0 or frozen error code |
| 4 | 16 | 4 | next offset | next accepted DATA byte |
| 8 | 20 | 2 | logical window | DATA-frame credit grant |
| 10 | 22 | 2 | repository count | <= capacity |
| 12 | 24 | 2 | repository capacity | current capacity |
| 14 | 26 | 2 | reserved | 0 |
| 16 | 28 | 4 | item ID | nonzero only for COMMITTED |

States are IDLE=0, RECEIVING=1,
VERIFYING=2, COMMITTED=3, ABORTED=4, ERROR=5. READY is IDLE with transfer,
error, offset, window and item zero; ACCEPTED is RECEIVING; PROGRESS is
RECEIVING/VERIFYING; COMMITTED has nonzero item; ABORTED has zero error/item;
ERROR has nonzero error and zero item. Count never exceeds capacity.

After ACCEPTED/PROGRESS, send no more than `logical_window` whole DATA frames;
wait for the next Status grant. On reconnect within 300 seconds, issue QUERY
with the same transfer ID and resume at Status.next offset. A duplicate DATA is
accepted only if it exactly repeats the last accepted frame; otherwise use
INVALID_OFFSET.next offset. Stop on BUSY and QUERY/retry BEGIN only after the
operation ends. ABORT, authentication loss, timeout, factory reset, or leaving
Wallpaper invalidates staging.

Stable errors retain v1 `0001..000e`; v2 adds `000f UNSUPPORTED_MEDIA`,
`0010 INVALID_ANIMATION`, and `0011 RESOURCE_LIMIT`. Retry: CHUNK_CRC resend
the exact current offset; INVALID_OFFSET follow next offset; AUTH_REQUIRED pair;
NOT_OWNER never retry identity; BAD FORMAT/LENGTH/ANIMATION regenerate; SHA
mismatch regenerate; FLASH_FULL free space/new BEGIN; FLASH_IO bounded backoff
then one QUERY/new BEGIN; TIMEOUT/NOT_FOUND new BEGIN; UNSUPPORTED_VERSION use a
supported version; INTERNAL retry one fresh BEGIN after reconnect. UI-local
errors are not wire errors (`DELETE_FAILED=8001`, unavailable=8002).
