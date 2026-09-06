> 历史文档：本文件描述 main 合并前的 EEPA/SPIFFS/独立 Launcher 实现。2026-09-06 起当前固件按用户决定采用 main UI、EEGF/EENV 和裸 asset_store；现行合同见 [main 实现合同](../handover/2026-09-06-main-compressed-animation-app-brief.md)，集成取舍见 [清单](../handover/2026-09-06-main-alignment-inventory.md)。旧协议不进入当前固件运行时。

# Wallpaper Rebind v1

Wallpaper Rebind v1 is the request-driven Owner claim and replacement contract
for EEPaki firmware. It adds one narrowly scoped unauthenticated entry to the
existing Wallpaper service; every existing media characteristic remains
encrypted, MITM-authenticated, and restricted to the single logical Owner.

Opening Wallpaper alone never displays a code. A client must explicitly write
a valid request. The first accepted requester owns one fixed window. The
six-digit passkey is device-display-only and never appears in a GATT request,
status, read, write, or notification value.

## GATT endpoint and security

- Service: `A7E50000-7D3B-4F62-8A71-42E0C6B2E001`
- Storage Info: `A7E50006-7D3B-4F62-8A71-42E0C6B2E001`
- Rebind: `A7E50007-7D3B-4F62-8A71-42E0C6B2E001`
- Rebind properties: Write With Response and Notify
- Connection limit: `CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1`
- Physical bond limit: `CONFIG_BT_NIMBLE_MAX_BONDS=2`
- Logical Owner limit: one

Rebind is the only Wallpaper characteristic whose request write is accepted
before encryption/authentication and Owner authorization. Control, Data,
Status, Device Info, and Capabilities retain their encrypted,
MITM-authenticated, Owner-only access. A successfully queued Rebind write gets
the normal ATT acknowledgement; the semantic result arrives by notification.
Queue overflow fails closed and does not arm a window.

The device uses LE Secure Connections, bonding, MITM, and Display Only I/O. The
APP must observe and confirm the code shown on the device. The code is not a
shared secret carried by this protocol.

## Integer and CRC encoding

Every multibyte integer is unsigned little-endian. CRC-32/ISO-HDLC parameters
are width 32, polynomial `0x04c11db7` (reflected implementation
`0xedb88320`), initial value `0xffffffff`, input reflected, output reflected,
final XOR `0xffffffff`, and check value `0xcbf43926` for ASCII `123456789`.
The stored CRC integer is little-endian.

## Request frame: exactly 28 bytes

| Offset | Size | Field | Value / rule |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPR` |
| 4 | 1 | version | `1` |
| 5 | 1 | opcode | `REQUEST=1`, `CANCEL=2` |
| 6 | 2 | payload length | `16`, unsigned little-endian |
| 8 | 16 | client nonce | Cryptographically random; not all zero |
| 24 | 4 | CRC-32/ISO-HDLC | `CRC32(bytes[0..23])`, unsigned little-endian |

Golden REQUEST uses nonce `01 02 ... 10`:

```text
45455052010110000102030405060708090a0b0c0d0e0f10de8272b2
```

Golden CANCEL for the same nonce differs at opcode and CRC:

```text
45455052010210000102030405060708090a0b0c0d0e0f1077042411
```

The frame has no reserved bytes. Any added/trailing byte, truncation, wrong
total or payload length, wrong magic, reserved/unknown opcode, or otherwise
malformed envelope maps to `BAD_FORMAT`. Unknown version maps to
`UNSUPPORTED_VERSION`; an all-zero nonce maps to `INVALID_NONCE`; a CRC
mismatch maps to `BAD_CRC`. A non-28-byte value is rejected at ATT before a
semantic notification can be produced. Exact-length semantic errors do not
arm, cancel, replace, or extend a window.

## Status notification: exactly 32 bytes

| Offset | Size | Field | Value / rule |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPR` |
| 4 | 1 | version | `1` |
| 5 | 1 | state | `IDLE=0`, `ARMED=1`, `BUSY=2`, `SUCCEEDED=3`, `EXPIRED=4`, `CANCELED=5`, `ERROR=6` |
| 6 | 2 | payload length | `20`, unsigned little-endian |
| 8 | 16 | client nonce | Echoes available request bytes for the decision; structurally always 16 bytes |
| 24 | 2 | stable error | Unsigned little-endian |
| 26 | 2 | remaining seconds | `0..30`, rounded up, unsigned little-endian |
| 28 | 4 | CRC-32/ISO-HDLC | `CRC32(bytes[0..27])`, unsigned little-endian |

Golden `ARMED/NONE/30s` echoes nonce `01 02 ... 10`:

```text
45455052010114000102030405060708090a0b0c0d0e0f1000001e0053bbf8b5
```

State meanings:

| Value | State | Meaning |
| ---: | --- | --- |
| 0 | IDLE | No active request window |
| 1 | ARMED | This nonce owns the active request window |
| 2 | BUSY | A different request already owns the window |
| 3 | SUCCEEDED | Authenticated Owner replacement committed |
| 4 | EXPIRED | Original monotonic deadline reached |
| 5 | CANCELED | Matching cancel, disconnect, or close ended the attempt |
| 6 | ERROR | Terminal or request error; inspect stable error |

Stable errors are fixed even when a particular release does not emit every
code on every route:

| Value | Name |
| ---: | --- |
| 0x0000 | NONE |
| 0x0001 | BAD_FORMAT |
| 0x0002 | UNSUPPORTED_VERSION |
| 0x0003 | BAD_CRC |
| 0x0004 | INVALID_NONCE |
| 0x0005 | BUSY |
| 0x0006 | NOT_ARMED |
| 0x0007 | EXPIRED |
| 0x0008 | SECURITY_FAILED |
| 0x0009 | PERSIST_FAILED |
| 0x000a | INTERNAL |

Clients must validate magic, version, payload length, state/error ranges,
remaining seconds, nonce, exact total length, and CRC before using a status.
Unknown/reserved state or error values are incompatible with v1.

The status nonce field is structurally always 16 bytes, but it is not
universally nonzero or matching. A matching `REQUEST` or `CANCEL` result echoes
the request nonce. A branch that constructs a direct decision status echoes the
nonce selected by that branch; for example, `BUSY` for a conflicting `REQUEST`
copies the incoming request nonce. During an active session, an ordinary stale
or nonmatching `CANCEL` returns the current active status with the active
transaction nonce, not the incoming `CANCEL` nonce. The APP must correlate the
state and active-attempt nonce instead of treating that result as
acknowledgement of the stale cancel. Without an active session, current-status
nonce semantics also do not promise an echo of the incoming `CANCEL`. An
exact-length malformed request may produce an error status whose echoed nonce
is all zero. Treat such an error as diagnostic only; it cannot identify or arm
an attempt.

## Arbitration, deadline, and cancellation

Generate a cryptographically random nonzero 16-byte nonce for each new
attempt. A same-connection, same-nonce REQUEST retry is idempotent. It returns
the current `ARMED` state and remaining time without changing the passkey,
request owner, accepted time, or deadline.

A conflicting request returns BUSY and never extends or reassigns the active
window. Because there is only one connection, another phone will normally be
unable to connect while the candidate occupies it; `BUSY/BUSY` covers a
conflicting nonce on the active connection. The APP maps the competing
connection failure to `device busy or Wallpaper not open`.

The existence of a persisted Owner is not a BUSY condition. With no active
Rebind window, a new phone's REQUEST may arm a replacement when media upload
staging and staging cleanup are both inactive. While either is active, the
firmware returns `BUSY/BUSY` with the incoming REQUEST nonce and does not create
a passkey window, mutate Owner state, or disturb the transfer. Animation
playback by itself is not a Bluetooth-transfer BUSY condition.

The original deadline is accepted-at plus 30,000 ms and is never extended.
The countdown is `ceil((deadline-now)/1000)` clamped to `0..30`. At 29,999 ms
the request is still live; at exactly 30,000 ms it is expired. The countdown
continues before and during `createBond()`.

A `CANCEL` ends the window only when the current connection/candidate and
nonce match. Outside pending-terminal and identity-collision barriers, a stale
or nonmatching `CANCEL` that reaches ordinary active-session arbitration
returns the current active status unchanged. A pending terminal result is
handled first as `BUSY`; during the identity-collision rollback fence, an exact
matching `CANCEL` requests disconnect/rollback, a `REQUEST` returns `BUSY`, and
other requests may be suppressed before session arbitration. Leaving
Wallpaper, session replacement, disconnect, SMP failure, timeout, close, or
reboot cancels or recovers the attempt.

The device UI also exposes a compact passkey popup with ×. Tapping × performs a
local close equivalent for the active transaction: it publishes `CANCELED`,
disconnects that exact candidate, and leaves scoped advertising enabled for a
later attempt.

Before durable Owner commit, timeout, cancel, disconnect, pairing/security
failure, and persistence/authorization failure preserve or restore the old
Owner and bond. After the new Owner is durably persisted, authorized, and
marked `OWNER_COMMITTED`, cleanup failure may report `ERROR/INTERNAL` while the
new Owner remains authoritative. Therefore `ERROR` alone is not proof of which
Owner is authoritative; see Owner replacement and recovery below.

## Notification and pairing sequence

Subscribe to Notify before writing REQUEST with response. Then:

1. Write the exact 28-byte REQUEST and receive its ATT acknowledgement.
2. Wait for a valid 32-byte `ARMED` notification with the same nonce.
3. Call `createBond()` on that same connection without restarting the timer.
4. Confirm the device-displayed code before the original deadline.
5. Wait for matching `SUCCEEDED/NONE`.
6. Disconnect, reconnect, rediscover the encrypted characteristics, read
   Capabilities, and issue the existing v1/v2 QUERY.

For `EXPIRED`, `CANCELED`, or terminal `ERROR`, firmware first attempts the
matching notification and then disconnects the unowned candidate through the
notification/disconnect guard. If the terminal notification cannot be
published, firmware disconnects immediately. If the candidate disconnects
first, no terminal notification is required.

## Owner replacement and recovery

The old Owner record stays authoritative until the exact candidate is bonded,
encrypted, authenticated with MITM, using LE Secure Connections, and the new
Owner is persisted and authorized. A distinct candidate uses the second
physical bond slot while the old bond remains. A same-identity repeat pairing
first writes and exactly reads back a versioned, generation-ordered,
CRC-protected snapshot of the old NimBLE security records; only then may the
old physical record be replaced.

Production preflight rejects an existing recovery journal; an accepted request
then advances generation and writes/verifies `PREPARED` before arming the
passkey. Production commits in this order: persist the new Owner, authorize the
exact candidate, verify `OWNER_COMMITTED`, clean up the distinct old bond,
abort staging, clear the journal, then report success. Every old-bond, staging,
or journal cleanup failure after verified `OWNER_COMMITTED` reports
`ERROR/INTERNAL` through `committed_failure` and never rolls the new Owner back.

Failure before Owner commit removes only candidate residue and restores or
retains the previous Owner/bond. Once the Owner write, current-connection
authorization, and verified `OWNER_COMMITTED` transition have completed, the
transaction is not rolled back. Failure to delete the distinct old bond,
abort staging, or clear the journal then yields terminal `ERROR/INTERNAL`; the
new Owner remains the single logical Owner.

Boot reconciliation treats the persisted Owner plus journal phase as truth: a
prepared transaction restores the old Owner; a committed phase retains the new
Owner and retries old-bond reconciliation, staging abort, and journal cleanup.
Staging abort is attempted only after `OWNER_COMMITTED`; failure of that abort
is a post-commit cleanup error and does not roll the Owner back.
Committed static and animated wallpapers are preserved on every path.

Local phone-side `removeBond` changes only that phone. It does not change the
device Owner and does not authorize a new phone.

If no Owner exists, this same request-driven, display-confirmed MITM flow
performs the initial claim; opening Wallpaper by itself still claims nothing.

## Compatibility

If the Rebind characteristic is absent, this firmware is unsupported for
request-driven rebind. The APP must show an upgrade requirement and must not
fall back to an unauthenticated Control write. Production capability
negotiation after successful encrypted reconnection replaces all local default
capabilities.

## Companion implementation contract

The companion must execute this exact order:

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
requirement and do not fall back to unauthenticated Control. Map connection
failure to `device busy or Wallpaper not open`. Local `removeBond` does not
change the device Owner. Production capability negotiation replaces local
defaults after encrypted/MITM reconnection and handle rediscovery.

When decoding a CANCEL result during an active session, do not require every
status nonce to equal the just-sent CANCEL nonce: an ordinary stale or
nonmatching CANCEL returns the active transaction nonce. Do not interpret every
ERROR as proof that the old Owner remains authoritative. A matching SUCCEEDED
proves the new Owner; after ERROR/INTERNAL, reconnect and probe Owner-only
Capabilities and QUERY access before reporting authority.

Wire values must remain independent of widget state. Map semantic opcodes
explicitly and never serialize an enum's numeric index. The following Dart-shaped codec
is normative for byte offsets and endian operations:

```dart
enum RebindOpcode { request, cancel }

void putU16(ByteData b, int offset, int value) =>
    b.setUint16(offset, value, Endian.little);
void putU32(ByteData b, int offset, int value) =>
    b.setUint32(offset, value, Endian.little);

const int rebindOpcodeRequest = 0x01;
const int rebindOpcodeCancel = 0x02;

Uint8List encodeRebindRequest(RebindOpcode opcode, Uint8List nonce) {
  if (nonce.length != 16 || nonce.every((byte) => byte == 0)) {
    throw ArgumentError('nonce must be 16 bytes and nonzero');
  }
  final request = ByteData(28);
  final bytes = request.buffer.asUint8List();
  bytes.setAll(0, const [0x45, 0x45, 0x50, 0x52]);
  request.setUint8(4, 0x01);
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

Encoder fields use `ByteData.setUint16(offset, value, Endian.little)` and
`ByteData.setUint32(offset, value, Endian.little)`; decoding uses matching
little-endian getters. The request encoder must produce exactly 28 bytes. The
status decoder accepts exactly 32 bytes only after validating magic, version,
payload length 20, state/error ranges, remaining seconds `0..30`, and CRC over
bytes 0 through 27.
