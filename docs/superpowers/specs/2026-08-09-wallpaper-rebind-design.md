# Wallpaper request-driven rebind design

Date: 2026-08-09
Status: approved written specification
Base: `feature/animated-wallpaper@0f5b59bfd6de6051604ea00d82417166ebcd0aed`

## 1. Goal and scope

An EEPaki displaying Wallpaper must not show a pairing code merely because the
page is open. Any phone may explicitly request a pairing/rebind window through
a new narrowly scoped GATT characteristic. The first accepted requester owns a
fixed 30-second window. The device displays a six-digit passkey in a dedicated
pane and accepts only that requester's SMP exchange. A successful exchange
atomically replaces the single logical Owner. Every failure path preserves the
old Owner and its bond.

This feature covers firmware, byte-level protocol documentation, automated
tests, ESP build verification, and an updated Flutter handoff. It does not
modify the Flutter application. Static Wallpaper v1, animated Wallpaper v2,
Capabilities, Control, Data, Status, and Device Info remain frozen.

## 2. Product behavior

- Advertising remains scoped to an open Wallpaper page.
- Opening Wallpaper alone does not display a passkey.
- The first valid rebind request immediately generates and displays a passkey
  and starts a non-extendable 30,000 ms deadline.
- The deadline continues whether or not the phone has called `createBond()`.
- A byte-for-byte retry with the same connection and nonce is idempotent and
  reports the remaining time. It never extends the deadline.
- A different nonce while a window is active receives `BUSY`.
- The current product remains single-connection. A second phone therefore
  cannot establish GATT while the candidate occupies the connection; the APP
  maps that connection failure to "device busy or Wallpaper not open". The
  explicit `BUSY` response covers conflicting requests on the active
  connection.
- The old Owner record and authorization remain authoritative until the new
  pairing is fully authenticated and persisted. Because the candidate occupies
  the sole connection, the old Owner cannot be concurrently online, but it can
  reconnect immediately after cancellation, timeout, or disconnect.
- Successful rebind preserves every committed static and animated wallpaper.
  It aborts and removes only an unfinished staging transfer.
- Timeout, cancel, SMP failure, candidate disconnect, leaving Wallpaper,
  closing the BLE session, or reboot cancels the candidate and preserves the
  old Owner, old bond, committed wallpapers, and pre-existing staging.
- If no Owner exists, the same request-driven flow performs the initial claim.
- A legacy APP that does not write the Rebind request no longer causes an
  initial or replacement passkey to appear. This compatibility break is
  intentional and requires the updated Flutter flow.

Allowing any nearby phone to arm the visible window intentionally permits a
proximity denial of service: an untrusted phone can occupy the single BLE
connection and repeatedly cause a 30-second pane. It still cannot become Owner
without observing and confirming the device-displayed passkey. This availability
risk is accepted by the product requirement; it does not weaken media or Owner
authorization.

## 3. GATT boundary

Add one characteristic to the existing Wallpaper service:

`A7E50007-7D3B-4F62-8A71-42E0C6B2E001`

Storage Info remains frozen at
`A7E50006-7D3B-4F62-8A71-42E0C6B2E001`.

Properties are Write With Response and Notify. The characteristic intentionally
permits an unauthenticated connection, but accepts only the fixed frames below.
All existing characteristics retain their current encrypted, MITM, and Owner
requirements. The passkey is never transmitted over BLE.

The APP subscribes to notifications before writing. A successfully queued
write receives normal ATT acknowledgement; the worker's semantic decision is
returned by notification. Callback queue overflow fails closed and does not
arm a window. Absence of this UUID means that the firmware does not support
request-driven rebind; the APP must not fall back to an unauthenticated Control
write.

### 3.1 Request frame

Every request is exactly 28 bytes. Multibyte values are unsigned little-endian.
CRC-32/ISO-HDLC uses the same parameters as Wallpaper Transfer v1/v2.

| Offset | Size | Field | Rule |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPR` |
| 4 | 1 | version | `1` |
| 5 | 1 | opcode | `REQUEST=1`, `CANCEL=2` |
| 6 | 2 | payload length | exactly `16` |
| 8 | 16 | client nonce | cryptographically random and not all zero |
| 24 | 4 | CRC | `CRC32(bytes[0..23])` |

Unknown versions/opcodes, wrong length, trailing or truncated bytes, zero
nonce, and CRC failure are rejected without changing state.

### 3.2 Status frame

Every notification is exactly 32 bytes.

| Offset | Size | Field | Rule |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `EEPR` |
| 4 | 1 | version | `1` |
| 5 | 1 | state | value below |
| 6 | 2 | payload length | exactly `20` |
| 8 | 16 | client nonce | echoes the decided request |
| 24 | 2 | stable error | value below |
| 26 | 2 | remaining seconds | `0..30`, rounded up |
| 28 | 4 | CRC | `CRC32(bytes[0..27])` |

States are `IDLE=0`, `ARMED=1`, `BUSY=2`, `SUCCEEDED=3`, `EXPIRED=4`,
`CANCELED=5`, and `ERROR=6`.

Stable errors are:

| Value | Name | Client action |
| ---: | --- | --- |
| `0000` | NONE | continue |
| `0001` | BAD_FORMAT | regenerate the frame |
| `0002` | UNSUPPORTED_VERSION | report incompatible firmware/APP |
| `0003` | BAD_CRC | regenerate and resend |
| `0004` | INVALID_NONCE | generate a new random nonce |
| `0005` | BUSY | wait for the current window to end |
| `0006` | NOT_ARMED | send a new REQUEST |
| `0007` | EXPIRED | request a new window |
| `0008` | SECURITY_FAILED | preserve old Owner and retry manually |
| `0009` | PERSIST_FAILED | preserve old Owner; report device storage error |
| `000a` | INTERNAL | reconnect and retry once |

A matching `CANCEL` closes the window immediately. A nonmatching cancel is
`ERROR/NOT_ARMED`. A same-nonce REQUEST from the bound candidate is idempotent;
a different request while armed is `BUSY/BUSY`.

After notifying `EXPIRED`, `CANCELED`, or a terminal `ERROR`, firmware uses the
existing notification/disconnect guard to terminate the unowned candidate and
free the single connection. If the candidate disconnects first, no terminal
notification is required and advertising resumes after fenced cleanup.

## 4. State and trust model

The Wallpaper I/O worker exclusively owns the rebind state. NimBLE callbacks
only validate bounded metadata, attach the existing session/transport/
connection stamps, and enqueue events. They never update UI, Flash, NVS, or
Owner state.

The candidate record contains fixed-size values only:

- session epoch;
- transport generation;
- connection incarnation and handle;
- peer identity/address from the active connection;
- 16-byte client nonce;
- six-digit passkey;
- accepted-at and absolute-deadline monotonic timestamps;
- current rebind state.

The state machine is:

```text
CLOSED -> ADVERTISING -> ARMED -> PAIRING -> COMMITTING -> SUCCEEDED
                     \-> EXPIRED/CANCELED/ERROR -> ADVERTISING
```

`ARMED` begins at acceptance of the request, not at SMP start. At exactly
30,000 ms the window is expired. An SMP passkey action is accepted only when
all session, generation, incarnation, connection, peer, nonce ownership, and
deadline checks match. Stale callbacks fail closed.

The current automatic `ble_gap_security_initiate()` behavior is retained for
the existing Owner and removed for an unpaired candidate until a rebind window
has been armed. After `ARMED`, the APP calls `createBond()` on the same
connection. `REPEAT_PAIRING` may retry only the armed candidate's stale bond;
it must never delete the current Owner's bond.

## 5. Atomic Owner replacement and recovery

`CONFIG_BT_NIMBLE_MAX_CONNECTIONS` remains `1`. Physical bond capacity becomes
`2` so distinct old and candidate identities can coexist during the
transaction. Logical authorization continues to accept exactly one persisted
Owner identity.

The important same-phone recovery case cannot rely on two slots: after Flutter
removes its local bond, the reconnecting peer may retain the exact identity of
the current Owner, and NimBLE repeat-pairing must replace the existing record.
Before deleting that record, firmware writes a fixed-size, versioned,
generation-ordered, CRC-protected rebind journal containing the complete old
NimBLE security record needed by the store API and the exact candidate Owner
identity. The journal has no heap-owned
data and is bounded to one Owner. It uses the same NVS protection posture as
the existing NimBLE bond store.

- For a distinct candidate identity, keep the old bond in slot one and allow
  the candidate in slot two.
- If an armed privacy/transient candidate resolves to a distinct durable
  identity, migrate the candidate descriptor, then rewrite and verify
  `PREPARED` with that exact resolved Owner before Owner commit. Rewrite
  ambiguity faults the journal service and rolls back fail closed.
- For the same identity, persist the journal, verify it by reading it back,
  then delete the old NimBLE bond and permit repeat pairing.
- If the journal cannot be written and verified, reject repeat pairing without
  deleting the old bond.
- On failure, timeout, cancel, disconnect, or reboot before Owner commit,
  restore the old bond from the journal before clearing candidate state.
- On successful same-identity pairing and Owner commit, delete the journal;
  the newly negotiated bond remains authoritative.

On authenticated, bonded LE Secure Connections success:

1. Verify that the secured peer is the unexpired bound candidate.
2. Persist the candidate as the new Owner.
3. Authorize the current connection as the new Owner.
4. Delete the old Owner bond.
5. Abort and remove unfinished staging, without deleting committed items.
6. Notify `SUCCEEDED/NONE`, close the pairing pane, and clear candidate state.

If candidate validation or Owner persistence fails, delete only the candidate
bond and retain or restore the old Owner record/bond. The persisted Owner
record plus an uncommitted rebind journal is the recovery source of truth. On
boot, first restore a journaled old bond when the Owner still names it, then
remove every other bond that does not match the Owner record. If no valid Owner
record exists, remove stale bonds and any journal. Consequently:

- a crash before the Owner write restores the old Owner bond, including the
  same-identity repeat-pairing case, and removes candidate residue;
- a crash after the Owner write retains the new Owner and removes the old bond;
- a crash after identity resolution compares against the journaled resolved
  candidate, never the superseded privacy/transient identity;
- a durable Owner that matches neither the journaled old Owner nor the exact
  candidate fails closed without changing Owner, bonds, staging, or journal;
- an old residual bond can encrypt transiently but cannot pass logical Owner
  authorization.

Bond cleanup failure after a committed Owner write is retried during startup;
it does not create a second logical Owner.

## 6. Device UI

Pairing uses a dedicated modal pane in Wallpaper rather than the existing
inline status text. The gallery remains visible behind it, but gallery tap,
delete, preview, and transfer interactions are blocked while the pane exists.

The pane displays:

- `Pair new device`;
- the six-digit code;
- a `30s` countdown rounded up from the monotonic deadline;
- `Confirm this code on your phone`.

The code is rendered only for `ARMED` or `PAIRING`. Back/exit, Wallpaper close,
or session replacement synchronously requests cancellation and removes the
pane after the worker confirms or the session fence invalidates it. No code or
candidate pointer crosses the value-only UI event contract.

## 7. Flutter interaction contract

Flutter implementation is handed off and remains outside this firmware task:

1. Enter Wallpaper and connect.
2. Discover the Rebind characteristic.
3. Subscribe to Notify.
4. Generate a random nonzero 16-byte nonce.
5. Send REQUEST and wait for matching `ARMED`.
6. Call `createBond()` on the same connection.
7. Ask the user to confirm the device-displayed code within 30 seconds.
8. Wait for matching `SUCCEEDED`.
9. Rediscover the encrypted service, read Capabilities, issue v1/v2 QUERY, and
   continue normal Wallpaper behavior.

Flutter must not assume that local `removeBond` changed the device Owner. On
timeout, cancel, failure, or disconnect it treats the old Owner as intact. A
connection failure while another candidate owns the single connection is shown
as "device busy or Wallpaper not open".

## 8. Verification

Automated tests must cover:

- exact request/status golden vectors and every malformed field;
- first-request arbitration, same-nonce idempotence, different-nonce BUSY, and
  a deadline that remains valid at 29,999 ms and expires at 30,000 ms;
- stale session/generation/incarnation/peer/nonce callbacks;
- SMP success requirements and all failure/cancel/disconnect/page-close paths;
- every Owner-persistence crash boundary and boot bond reconciliation;
- distinct-identity two-slot rollback plus same-identity journal write,
  read-back verification, restore, commit, corruption, and crash boundaries;
- candidate bond deletion without loss of the old bond on failure;
- committed wallpaper preservation and success-only staging cleanup;
- modal lifecycle, countdown, input blocking, and value-only UI events;
- static v1, animation v2, three-slot FIFO, gallery, preview, delete, transfer,
  BLE fence, architecture, and memory-budget regressions;
- the full host/BSP/architecture suite and an ESP clean build.

Physical acceptance uses an existing Owner phone A and candidate phone B:

1. A uploads a static wallpaper and an animation.
2. B requests a window, then times out or fails pairing; A reconnects and all
   committed items remain.
3. Conflicting requests report BUSY where the single active connection permits
   a protocol response; competing connection failure is mapped to busy.
4. B completes MITM pairing; B becomes the only logical Owner and A is denied.
5. A pre-existing unfinished staging transfer is absent after successful
   switch, while committed items remain.
6. After reboot B remains Owner, A remains denied, and no passkey appears until
   a new request.

No acceptance step may call whole-Flash erase. Owner replacement is exercised
through the rebind protocol, not factory reset.

## 9. Out of scope

- Flutter source changes;
- multiple simultaneous BLE connections;
- remote/cloud authorization;
- automatic Owner replacement without user visibility of the device screen;
- changes to Wallpaper v1/v2 media transfer bytes;
- factory-reset UI;
- production signing, store release, branch merge, push, or pull request.
