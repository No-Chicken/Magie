# Wallpaper Request-Driven Rebind Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add an unauthenticated, request-driven 30-second MITM pairing window that atomically replaces the single logical Wallpaper Owner while preserving the old Owner and all committed wallpapers on every unsuccessful path.

**Architecture:** Keep the byte codec and deadline/arbitration state machine pure and host-testable. The Wallpaper I/O worker remains the sole state owner; NimBLE callbacks only stamp and enqueue bounded events, while a narrow bond adapter snapshots/restores NimBLE security records and a CRC-protected NVS journal makes same-identity repeat pairing recoverable. UI receives value-only state and renders a dedicated input-blocking pairing modal.

**Tech Stack:** ESP-IDF 5.5.4, ESP32-S3, NimBLE, FreeRTOS, C11, LVGL, NVS, PowerShell architecture tests, CMake/MinGW host tests.

## Global Constraints

- Work only in `C:\Users\landin\Desktop\kingham\EEBadge-fw` on `feature/wallpaper-rebind`, based on `feature/animated-wallpaper@0f5b59bfd6de6051604ea00d82417166ebcd0aed`; never merge or push `main`.
- Preserve user-owned `README.md`, `docs/handover/2026-08-07-firmware-development-handover.md`, and `docs/superpowers/plans/2026-08-07-firmware-development-handover.md`; never stage, overwrite, or delete them.
- Rebind UUID is exactly `A7E50007-7D3B-4F62-8A71-42E0C6B2E001`; it is Write With Response plus Notify and is the only unauthenticated Wallpaper characteristic. Storage Info remains frozen at suffix `06`.
- Request frames are exactly 28 bytes; status frames are exactly 32 bytes; all multibyte fields are unsigned little-endian; CRC is CRC-32/ISO-HDLC.
- A valid first request starts one non-extendable 30,000 ms window immediately, including time before Flutter calls `createBond()`.
- The same connection/session/stamp and nonce may retry idempotently without extending the deadline; a different nonce on that connection returns `BUSY`; `CONFIG_BT_NIMBLE_MAX_CONNECTIONS` remains `1`.
- Any phone may request a window. Proximity denial of service is accepted, but only an authenticated, bonded LE Secure Connections candidate matching the active stamp may become Owner.
- The old Owner remains authoritative until the new Owner and bond are durably committed. Failure, timeout, cancel, disconnect, page close, session replacement, or reboot retains/restores the old Owner and bond.
- `CONFIG_BT_NIMBLE_MAX_BONDS` becomes `2`; logical Owner capacity remains exactly `1`.
- A same-identity repeat pairing must durably write and read back one fixed-size, versioned, generation-ordered, CRC-protected bond journal before deleting the old bond.
- Successful rebind preserves all committed static and animated wallpapers and clears only an unfinished staging transfer; unsuccessful rebind preserves both committed content and pre-existing staging.
- Static Wallpaper v1, animated Wallpaper v2, Capabilities, Control, Data, Status, and Device Info byte contracts remain frozen.
- The six-digit passkey is shown only in a dedicated Wallpaper modal for `ARMED`/`PAIRING`; it is never transmitted over BLE and no pointer crosses the UI event boundary.
- Flutter source is out of scope. Deliver exact protocol and interaction documentation for the Flutter owner.
- Development is test-driven: record the intended focused failure before production edits, make the smallest change, rerun focused tests, then commit one independently reviewable task.
- Whole-Flash erase, NVS erase, filesystem format, production signing, publishing, branch merge, push, and Pull Request creation are out of scope.

---

## File Map

| File | Responsibility |
| --- | --- |
| `esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.h/.c` | Exact EEPR v1 request/status codec and stable wire enums. |
| `esp32/components/app/services/wallpaper/wallpaper_rebind_session.h/.c` | Pure arbitration, stamp binding, countdown, and terminal state transitions. |
| `esp32/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.h/.c` | Portable fixed-size old-bond serialization and transactional NVS journal. |
| `esp32/components/app/services/wallpaper/wallpaper_rebind_service.h/.c` | Worker-owned transaction coordinator over Owner, journal, bond, staging, and disconnect ports. |
| `esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.h/.c` | Read/copy current Owner and compare-and-replace Owner persistence. |
| `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.h/.c` | Rebind GATT endpoint, stamped events, NimBLE bond snapshot/restore/delete, passkey gating, notifications. |
| `esp32/components/app/services/wallpaper/wallpaper_io_worker.c` | Single owner integrating session, service, transport, transfer staging, and UI results. |
| `esp32/components/app_events/include/eebadge/events/ui_state.h` | Versioned value-only rebind UI state. |
| `esp32/components/app/tasks/task_wallpaper.h/.c` and `esp32/components/app/domain/wallpaper/wallpaper_state.h/.c` | Result transport and business-state reduction. |
| `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`, `wallpaper_view.h/.c` | Dedicated modal, countdown, and interaction blocking. |
| `docs/protocols/wallpaper-rebind-v1.md` | Frozen byte-level Flutter/firmware contract. |
| `docs/handover/2026-08-07-animated-wallpaper-flutter-handoff.md` | Flutter call order, BUSY mapping, terminal behavior, and file hashes. |

## Shared Types Used by Later Tasks

The plan uses one common stamp and one portable bond record. Define these names exactly in the task that owns them; later tasks consume them without renaming:

```c
typedef struct {
    uint64_t session_epoch;
    uint64_t connection_incarnation;
    uint32_t transport_generation;
    uint16_t connection_handle;
    wallpaper_owner_identity_t peer;
} wallpaper_rebind_candidate_t;

typedef struct {
    uint8_t peer_address_type;
    uint8_t peer_address[6];
    uint16_t bond_count;
    uint8_t key_size;
    uint16_t ediv;
    uint64_t rand_num;
    uint8_t ltk[16];
    uint8_t irk[16];
    uint8_t csrk[16];
    uint32_t sign_counter;
    bool ltk_present;
    bool irk_present;
    bool csrk_present;
    bool authenticated;
    bool secure_connections;
} wallpaper_rebind_security_record_t;
```

---

### Task 1: EEPR v1 Wire Codec

**Files:**
- Create: `esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.h`
- Create: `esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.c`
- Create: `esp32/tests/host/wallpaper_rebind_protocol_test.c`
- Modify: `esp32/components/app/CMakeLists.txt`
- Modify: `esp32/tests/host/CMakeLists.txt`

**Interfaces:**
- Consumes: existing CRC-32/ISO-HDLC behavior from `wallpaper_protocol.c`; copy its small local CRC routine rather than coupling the frozen Wallpaper codec to EEPR.
- Produces:

```c
#define WALLPAPER_REBIND_REQUEST_BYTES 28U
#define WALLPAPER_REBIND_STATUS_BYTES 32U
#define WALLPAPER_REBIND_NONCE_BYTES 16U
#define WALLPAPER_REBIND_WINDOW_MS 30000U

typedef enum {
    WALLPAPER_REBIND_OPCODE_REQUEST = 1,
    WALLPAPER_REBIND_OPCODE_CANCEL = 2,
} wallpaper_rebind_opcode_t;

typedef enum {
    WALLPAPER_REBIND_STATE_IDLE = 0,
    WALLPAPER_REBIND_STATE_ARMED = 1,
    WALLPAPER_REBIND_STATE_BUSY = 2,
    WALLPAPER_REBIND_STATE_SUCCEEDED = 3,
    WALLPAPER_REBIND_STATE_EXPIRED = 4,
    WALLPAPER_REBIND_STATE_CANCELED = 5,
    WALLPAPER_REBIND_STATE_ERROR = 6,
} wallpaper_rebind_state_t;

typedef enum {
    WALLPAPER_REBIND_ERROR_NONE = 0x0000,
    WALLPAPER_REBIND_ERROR_BAD_FORMAT = 0x0001,
    WALLPAPER_REBIND_ERROR_UNSUPPORTED_VERSION = 0x0002,
    WALLPAPER_REBIND_ERROR_BAD_CRC = 0x0003,
    WALLPAPER_REBIND_ERROR_INVALID_NONCE = 0x0004,
    WALLPAPER_REBIND_ERROR_BUSY = 0x0005,
    WALLPAPER_REBIND_ERROR_NOT_ARMED = 0x0006,
    WALLPAPER_REBIND_ERROR_EXPIRED = 0x0007,
    WALLPAPER_REBIND_ERROR_SECURITY_FAILED = 0x0008,
    WALLPAPER_REBIND_ERROR_PERSIST_FAILED = 0x0009,
    WALLPAPER_REBIND_ERROR_INTERNAL = 0x000a,
} wallpaper_rebind_error_t;

typedef struct {
    wallpaper_rebind_opcode_t opcode;
    uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES];
} wallpaper_rebind_request_t;

typedef struct {
    wallpaper_rebind_state_t state;
    wallpaper_rebind_error_t error;
    uint16_t remaining_seconds;
    uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES];
} wallpaper_rebind_status_t;

wallpaper_rebind_error_t wallpaper_rebind_decode_request(
    const uint8_t *bytes, size_t length,
    wallpaper_rebind_request_t *request);
bool wallpaper_rebind_encode_status(
    const wallpaper_rebind_status_t *status,
    uint8_t output[WALLPAPER_REBIND_STATUS_BYTES]);
```

- [ ] **Step 1: Register a host executable that must actually run**

Add `wallpaper_rebind_protocol_test`, its production source, include path, `-Wall -Wextra -Werror`, and an `add_custom_target` named `wallpaper_rebind_protocol_test_run` with the `ALL` option, command `$<TARGET_FILE:wallpaper_rebind_protocol_test>`, and dependency `wallpaper_rebind_protocol_test`. Add `wallpaper_rebind_protocol.c` to the ESP component source list.

- [ ] **Step 2: Write golden and adversarial tests before the header exists**

Use fixed golden vectors and independent expected bytes:

```c
static const uint8_t REQUEST_GOLDEN[28] = {
    'E','E','P','R', 1, 1, 16, 0,
    1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
    0xde,0x82,0x72,0xb2
};

static const uint8_t STATUS_GOLDEN[32] = {
    'E','E','P','R', 1,1,20,0,
    1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
    0,0,30,0, 0x53,0xbb,0xf8,0xb5
};

static void test_request_rejects_without_state_output(void)
{
    wallpaper_rebind_request_t out;
    memset(&out, 0xa5, sizeof(out));
    uint8_t bad[28];
    memcpy(bad, REQUEST_GOLDEN, sizeof(bad));
    bad[8] ^= 1U;
    assert(wallpaper_rebind_decode_request(
        bad, sizeof(bad), &out) == WALLPAPER_REBIND_ERROR_BAD_CRC);
    for (size_t i = 0; i < sizeof(out); ++i) {
        assert(((const uint8_t *)&out)[i] == 0xa5U);
    }
}
```

Cover exact length 27/28/29, magic, version, opcode, payload length, all-zero nonce, CRC, null inputs, status enum bounds, `remaining_seconds` 0 and 30, and exact status CRC. Verify the frozen CRCs independently with Python `zlib.crc32` during review; do not derive expected bytes by calling production code.

- [ ] **Step 3: Run the focused test and record RED**

Run:

```powershell
cmake -S esp32/tests/host -B esp32/.cache/host-tests/rebind -G 'MinGW Makefiles' "-DEEBADGE_PROJECT_ROOT=$((Resolve-Path esp32).Path)"
cmake --build esp32/.cache/host-tests/rebind --target wallpaper_rebind_protocol_test_run
```

Expected: configure or compile fails because `wallpaper_rebind_protocol.h` and its functions do not exist.

- [ ] **Step 4: Implement the exact bounded codec**

The decoder checks arguments and exact length first, then magic/version/opcode/payload/nonce, then CRC; it writes `request` only after all checks pass. The encoder rejects invalid enums, errors above `INTERNAL`, and remaining seconds above 30, zeroes all 32 bytes, writes little-endian fields explicitly, then appends CRC32 over bytes 0..27. No packed C struct, heap allocation, unaligned cast, or frozen Wallpaper protocol change is permitted.

- [ ] **Step 5: Run focused GREEN and the frozen protocol regression**

Run the two commands from Step 3, then:

```powershell
& esp32/.cache/host-tests/rebind/wallpaper_protocol_test.exe
```

Expected: `WALLPAPER_REBIND_PROTOCOL_TESTS_OK` and the existing Wallpaper protocol executable exits 0.

- [ ] **Step 6: Commit the codec**

```powershell
git add esp32/components/app/CMakeLists.txt esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.h esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.c esp32/tests/host/CMakeLists.txt esp32/tests/host/wallpaper_rebind_protocol_test.c
git commit -m "feat(wallpaper): add rebind wire codec"
```

---

### Task 2: Pure 30-Second Candidate Session

**Files:**
- Create: `esp32/components/app/services/wallpaper/wallpaper_rebind_session.h`
- Create: `esp32/components/app/services/wallpaper/wallpaper_rebind_session.c`
- Create: `esp32/tests/host/wallpaper_rebind_session_test.c`
- Modify: `esp32/components/app/CMakeLists.txt`
- Modify: `esp32/tests/host/CMakeLists.txt`

**Interfaces:**
- Consumes: `wallpaper_rebind_request_t`, `wallpaper_rebind_status_t`, and `wallpaper_owner_identity_t`.
- Produces:

```c
typedef struct {
    uint64_t session_epoch;
    uint64_t connection_incarnation;
    uint32_t transport_generation;
    uint16_t connection_handle;
    wallpaper_owner_identity_t peer;
} wallpaper_rebind_candidate_t;

typedef enum {
    WALLPAPER_REBIND_DECISION_NO_CHANGE = 0,
    WALLPAPER_REBIND_DECISION_ARM,
    WALLPAPER_REBIND_DECISION_CANCEL,
    WALLPAPER_REBIND_DECISION_EXPIRE,
    WALLPAPER_REBIND_DECISION_ACCEPT_SECURITY,
    WALLPAPER_REBIND_DECISION_REJECT_SECURITY,
} wallpaper_rebind_decision_t;

typedef struct {
    wallpaper_rebind_candidate_t candidate;
    uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES];
    uint32_t passkey;
    uint64_t accepted_at_ms;
    uint64_t deadline_ms;
    wallpaper_rebind_state_t state;
    bool active;
} wallpaper_rebind_session_t;

void wallpaper_rebind_session_init(wallpaper_rebind_session_t *session);
wallpaper_rebind_decision_t wallpaper_rebind_session_request(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    const wallpaper_rebind_request_t *request,
    uint32_t passkey, uint64_t now_ms,
    wallpaper_rebind_status_t *status);
wallpaper_rebind_decision_t wallpaper_rebind_session_security(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    wallpaper_owner_security_t security, uint64_t now_ms,
    wallpaper_rebind_status_t *status);
bool wallpaper_rebind_session_matches_active(
    const wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    uint64_t now_ms);
wallpaper_rebind_decision_t wallpaper_rebind_session_poll(
    wallpaper_rebind_session_t *session, uint64_t now_ms,
    wallpaper_rebind_status_t *status);
wallpaper_rebind_decision_t wallpaper_rebind_session_disconnect(
    wallpaper_rebind_session_t *session,
    const wallpaper_rebind_candidate_t *candidate,
    wallpaper_rebind_status_t *status);
uint16_t wallpaper_rebind_session_remaining_seconds(
    const wallpaper_rebind_session_t *session, uint64_t now_ms);
void wallpaper_rebind_session_finish(
    wallpaper_rebind_session_t *session,
    wallpaper_rebind_state_t state,
    wallpaper_rebind_error_t error,
    wallpaper_rebind_status_t *status);
```

- [ ] **Step 1: Write the transition-table tests**

Create table-driven fixtures with two different stamps, peers, and nonces. The central boundary test is:

```c
assert(wallpaper_rebind_session_request(
    &session, &a, &request_a, 4207U, 1000U, &status) ==
    WALLPAPER_REBIND_DECISION_ARM);
assert(status.remaining_seconds == 30U);
assert(wallpaper_rebind_session_poll(&session, 30999U, &status) ==
       WALLPAPER_REBIND_DECISION_NO_CHANGE);
assert(status.state == WALLPAPER_REBIND_STATE_ARMED);
assert(status.remaining_seconds == 1U);
assert(wallpaper_rebind_session_poll(&session, 31000U, &status) ==
       WALLPAPER_REBIND_DECISION_EXPIRE);
assert(status.state == WALLPAPER_REBIND_STATE_EXPIRED);
assert(status.remaining_seconds == 0U);
```

Also cover monotonic overflow rejection, passkey 000000 and 999999, same nonce idempotence with unchanged `deadline_ms`, different nonce BUSY, CANCEL match/nonmatch, encrypted-but-not-authenticated, bonded-but-not-SC, stale session/generation/incarnation/handle/peer, disconnect match/nonmatch, and terminal clearing.

- [ ] **Step 2: Run RED**

Run the Task 1 configure command and:

```powershell
cmake --build esp32/.cache/host-tests/rebind --target wallpaper_rebind_session_test_run
```

Expected: compile fails because the session contract is missing.

- [ ] **Step 3: Implement the pure state machine**

Use fixed-size copies only. Candidate equality compares every stamp field and the identity length plus exactly `length` identity bytes. Compute remaining seconds as `(deadline_ms - now_ms + 999U) / 1000U`, capped at 30. Treat `now_ms >= deadline_ms` as expired before processing a request, cancel, or security event. A retry is idempotent only when both candidate and nonce match.

- [ ] **Step 4: Run GREEN and sanitizer-friendly repetition**

```powershell
cmake --build esp32/.cache/host-tests/rebind --target wallpaper_rebind_session_test_run
1..100 | ForEach-Object { & esp32/.cache/host-tests/rebind/wallpaper_rebind_session_test.exe; if ($LASTEXITCODE -ne 0) { throw "iteration $_ failed" } }
```

Expected: each run prints `WALLPAPER_REBIND_SESSION_TESTS_OK` and exits 0.

- [ ] **Step 5: Commit**

```powershell
git add esp32/components/app/CMakeLists.txt esp32/components/app/services/wallpaper/wallpaper_rebind_session.h esp32/components/app/services/wallpaper/wallpaper_rebind_session.c esp32/tests/host/CMakeLists.txt esp32/tests/host/wallpaper_rebind_session_test.c
git commit -m "feat(wallpaper): add bounded rebind session"
```

---

### Task 3: Atomic Owner Replacement and Recoverable Bond Journal

**Files:**
- Modify: `esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.h`
- Modify: `esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.c`
- Create: `esp32/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.h`
- Create: `esp32/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.c`
- Modify: `esp32/tests/host/wallpaper_owner_test.c`
- Create: `esp32/tests/host/wallpaper_rebind_journal_test.c`
- Modify: `esp32/components/app/CMakeLists.txt`
- Modify: `esp32/tests/host/CMakeLists.txt`

**Interfaces:**
- Consumes: `eebadge_kv_store_t`, `wallpaper_owner_identity_t`.
- Produces:

```c
#define WALLPAPER_REBIND_JOURNAL_KEY "wp_rebind_v1"
#define WALLPAPER_REBIND_SECURITY_RECORD_BYTES 77U
#define WALLPAPER_REBIND_JOURNAL_BYTES 234U

typedef struct {
    uint8_t peer_address_type;
    uint8_t peer_address[6];
    uint16_t bond_count;
    uint8_t key_size;
    uint16_t ediv;
    uint64_t rand_num;
    uint8_t ltk[16];
    uint8_t irk[16];
    uint8_t csrk[16];
    uint32_t sign_counter;
    bool ltk_present;
    bool irk_present;
    bool csrk_present;
    bool authenticated;
    bool secure_connections;
} wallpaper_rebind_security_record_t;

typedef struct {
    uint32_t generation;
    wallpaper_owner_identity_t owner;
    wallpaper_owner_identity_t candidate_owner;
    wallpaper_rebind_security_record_t our_sec;
    wallpaper_rebind_security_record_t peer_sec;
    bool our_sec_present;
    bool peer_sec_present;
} wallpaper_rebind_journal_record_t;

bool wallpaper_owner_store_get(
    const wallpaper_owner_store_t *store,
    wallpaper_owner_identity_t *owner);
bool wallpaper_owner_store_replace(
    wallpaper_owner_store_t *store,
    const wallpaper_owner_identity_t *expected_owner,
    const wallpaper_owner_identity_t *new_owner,
    wallpaper_owner_security_t security);
bool wallpaper_rebind_journal_open(
    const eebadge_kv_store_t *kv,
    wallpaper_rebind_journal_record_t *record, bool *present);
bool wallpaper_rebind_journal_write_verified(
    const eebadge_kv_store_t *kv,
    const wallpaper_rebind_journal_record_t *record);
bool wallpaper_rebind_journal_clear(const eebadge_kv_store_t *kv);
```

- [ ] **Step 1: Replace the single-key fake KV with a bounded two-key fake**

In the tests, store independent fixed buffers for `wp_owner_v1` and `wp_rebind_v1`, plus failure injection counters for `set`, `get`, `commit`, `erase`, and `discard_pending`. Unknown keys fail. This makes partial-write and read-back failures observable without weakening existing Owner tests.

- [ ] **Step 2: Write RED tests for compare-and-replace Owner behavior**

Cover no-owner initial claim (`expected_owner == NULL`), exact expected-owner replacement, stale expected-owner rejection without NVS writes, new security requiring encrypted/authenticated/bonded/SC, set/commit failure retaining in-memory old Owner, read-after-commit verification, and reboot readback.

- [ ] **Step 3: Write RED tests for the exact 234-byte journal**

Freeze this layout: bytes 0..3 `EERJ`, 4 version 1, 5 flags (`bit0=our_sec_present`, `bit1=peer_sec_present`, all others zero), 6 owner length, 7 reserved zero, 8..11 generation LE, 12..43 owner bytes zero-padded, 44..120 our record, 121..197 peer record, 198..201 CRC32 over 0..197. Each 77-byte security record is: address type at 0, address at 1..6, bond count at 7..8, key size at 9, ediv at 10..11, rand at 12..19, LTK at 20..35, `ltk_present` at 36, IRK at 37..52, `irk_present` at 53, CSRK at 54..69, `csrk_present` at 70, sign counter at 71..74, `authenticated` at 75, and `secure_connections` at 76. Every boolean byte is exactly 0 or 1; unused tail bytes do not exist.

Tests reject wrong total length, magic/version/reserved, owner length 0 or >32, invalid address type, key size outside 7..16, absent records containing nonzero key material, invalid flags, CRC corruption, generation 0, write-without-commit, and write/readback mismatch. Corrupt records are reported absent only after an attempted erase+commit; storage failure returns false.

- [ ] **Step 4: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/rebind --target wallpaper_owner_test_run wallpaper_rebind_journal_test_run
```

Expected: compile fails on the new APIs and missing journal module.

- [ ] **Step 5: Implement transactional persistence**

Serialize every integer explicitly; never persist `struct ble_store_value_sec` or any compiler-layout struct. `wallpaper_owner_store_replace` saves the old in-memory fields, performs set+commit+readback, and restores memory on every failure. `wallpaper_rebind_journal_write_verified` performs set+commit+get+byte equality. `clear` performs erase+commit, and calls `discard_pending` when a staged KV mutation fails.

- [ ] **Step 6: Run GREEN and corruption matrix**

```powershell
cmake --build esp32/.cache/host-tests/rebind --target wallpaper_owner_test_run wallpaper_rebind_journal_test_run
& esp32/.cache/host-tests/rebind/wallpaper_owner_test.exe
& esp32/.cache/host-tests/rebind/wallpaper_rebind_journal_test.exe
```

Expected: `WALLPAPER_OWNER_TESTS_OK` and `WALLPAPER_REBIND_JOURNAL_TESTS_OK`.

- [ ] **Step 7: Commit**

```powershell
git add esp32/components/app/CMakeLists.txt esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.h esp32/components/app/providers/ble/wallpaper/wallpaper_owner_store.c esp32/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.h esp32/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.c esp32/tests/host/CMakeLists.txt esp32/tests/host/wallpaper_owner_test.c esp32/tests/host/wallpaper_rebind_journal_test.c
git commit -m "feat(wallpaper): persist recoverable owner rebinds"
```

---

### Task 4: Rebind Transaction Coordinator

**Files:**
- Create: `esp32/components/app/services/wallpaper/wallpaper_rebind_service.h`
- Create: `esp32/components/app/services/wallpaper/wallpaper_rebind_service.c`
- Create: `esp32/tests/host/wallpaper_rebind_service_test.c`
- Modify: `esp32/components/app/CMakeLists.txt`
- Modify: `esp32/tests/host/CMakeLists.txt`

**Interfaces:**
- Consumes: Tasks 1–3 public types and APIs.
- Produces:

```c
typedef struct {
    bool (*snapshot_owner_bond)(
        void *ctx, wallpaper_owner_identity_t owner,
        wallpaper_rebind_journal_record_t *snapshot);
    bool (*delete_identity_bond)(
        void *ctx, wallpaper_owner_identity_t identity);
    bool (*restore_snapshot)(
        void *ctx, const wallpaper_rebind_journal_record_t *snapshot);
    bool (*candidate_bond_exists)(
        void *ctx, wallpaper_owner_identity_t identity);
    bool (*arm_passkey)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate,
        const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES],
        uint32_t passkey, uint64_t deadline_ms);
    void (*clear_passkey)(void *ctx);
    bool (*abort_staging)(void *ctx);
    void (*disconnect_candidate)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    void *ctx;
} wallpaper_rebind_ports_t;

typedef struct {
    wallpaper_rebind_status_t status;
    bool status_ready;
    bool ui_ready;
    bool disconnect_after_notify;
    bool authorize_candidate;
    uint64_t status_token;
    char passkey_text[7];
} wallpaper_rebind_result_t;

typedef struct {
    wallpaper_rebind_session_t session;
    wallpaper_owner_store_t *owners;
    eebadge_kv_store_t journal_kv;
    wallpaper_rebind_ports_t ports;
    wallpaper_owner_identity_t previous_owner;
    wallpaper_rebind_journal_record_t snapshot;
    uint32_t next_generation;
    bool previous_owner_present;
    bool snapshot_live;
    bool same_identity;
} wallpaper_rebind_service_t;

bool wallpaper_rebind_service_init(
    wallpaper_rebind_service_t *service,
    wallpaper_owner_store_t *owners,
    const eebadge_kv_store_t *journal_kv,
    const wallpaper_rebind_ports_t *ports);
wallpaper_rebind_result_t wallpaper_rebind_service_request(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    const wallpaper_rebind_request_t *request,
    uint32_t passkey, uint64_t now_ms);
wallpaper_rebind_result_t wallpaper_rebind_service_secured(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    wallpaper_owner_security_t security, uint64_t now_ms);
wallpaper_rebind_result_t wallpaper_rebind_service_pairing(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate,
    uint64_t now_ms);
wallpaper_rebind_result_t wallpaper_rebind_service_status_completed(
    wallpaper_rebind_service_t *service,
    uint64_t status_token, bool published);
wallpaper_rebind_result_t wallpaper_rebind_service_poll(
    wallpaper_rebind_service_t *service, uint64_t now_ms);
wallpaper_rebind_result_t wallpaper_rebind_service_disconnect(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_candidate_t *candidate);
wallpaper_rebind_result_t wallpaper_rebind_service_close(
    wallpaper_rebind_service_t *service);
bool wallpaper_rebind_service_reconcile_boot(
    wallpaper_rebind_service_t *service);
bool wallpaper_rebind_service_factory_reset(
    wallpaper_rebind_service_t *service);
```

- [ ] **Step 1: Build a deterministic fake port and operation log**

The fake records ordered operations (`JOURNAL_WRITE`, `DELETE_OLD`, `ARM`, `OWNER_REPLACE`, `DELETE_CANDIDATE`, `RESTORE_OLD`, `ABORT_STAGING`, `CLEAR_JOURNAL`, `DISCONNECT`) and supports fail-on-call injection. Tests assert the exact prefix and that forbidden operations never occur.

- [ ] **Step 2: Write RED transaction tests**

Cover:

- no Owner initial claim;
- distinct candidate using the second physical bond slot;
- accepted identity migration requiring `migrate candidate -> rewrite/verify
  PREPARED exact resolved Owner -> Owner commit`, including rewrite failure and
  crash-forward recovery;
- same-identity path requiring `snapshot -> verified journal -> delete old -> arm`;
- journal write/readback failure before old deletion;
- security failure, timeout, cancel, disconnect, and close restoring old bond and retaining Owner;
- candidate persistence failure deleting only the candidate and restoring old state;
- success ordering `verify candidate bond -> Owner replace -> authorize -> delete old bond -> abort staging -> clear journal -> SUCCEEDED`;
- staging abort failure after Owner commit mapping to `INTERNAL` while keeping the new Owner authoritative and retrying cleanup on boot;
- crash before Owner write restoring journaled old bond;
- crash after Owner write retaining new Owner and pruning old/candidate residue;
- corrupt journal, stale generation, and no-owner boot cleanup;
- same nonce retry never repeats snapshot/delete/arm side effects.
- ARMED publication failure rolls back bond/journal state, clears the passkey, and disconnects; a stale or duplicate status completion token is ignored.

- [ ] **Step 3: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/rebind --target wallpaper_rebind_service_test_run
```

Expected: compile fails because the coordinator contract is missing.

- [ ] **Step 4: Implement fail-closed orchestration**

Keep all ownership inside `wallpaper_rebind_service_t`. Do not call ports from a NimBLE callback. Give each status publication a nonzero monotonic token; only the matching one-shot completion can advance or roll back publication-dependent state. For terminal failure, clear the armed passkey first, restore/delete bond state, retain the old Owner, produce the terminal EEPR status, and request disconnect only after notification publication. On success, update logical Owner before deleting the old bond; if later cleanup fails, never roll logical Owner back to a security record that may already be obsolete.

- [ ] **Step 5: Run GREEN and Owner/journal regressions**

```powershell
cmake --build esp32/.cache/host-tests/rebind --target wallpaper_rebind_service_test_run wallpaper_owner_test_run wallpaper_rebind_journal_test_run
```

Expected: all three executables print their `_TESTS_OK` marker.

- [ ] **Step 6: Commit**

```powershell
git add esp32/components/app/CMakeLists.txt esp32/components/app/services/wallpaper/wallpaper_rebind_service.h esp32/components/app/services/wallpaper/wallpaper_rebind_service.c esp32/tests/host/CMakeLists.txt esp32/tests/host/wallpaper_rebind_service_test.c
git commit -m "feat(wallpaper): coordinate atomic owner rebinds"
```

---

### Task 5: GATT Rebind Endpoint and NimBLE Bond Adapter

**Files:**
- Modify: `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.h`
- Modify: `esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.c`
- Modify: `esp32/sdkconfig.defaults`
- Modify: `esp32/tests/architecture/wallpaper-v2-gatt.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-ble-layering.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-ble-review.test.ps1`
- Modify: `esp32/tests/architecture/display-performance.test.ps1`

**Interfaces:**
- Consumes: wire/status constants and portable security record from Tasks 1 and 3.
- Produces:

```c
/* Add WALLPAPER_BLE_EVENT_REBIND_FRAME before BUSY. */
bool wallpaper_ble_transport_set_candidate_passkey(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate,
    const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES],
    uint32_t passkey, uint64_t deadline_ms);
bool wallpaper_ble_transport_initiate_security(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate);
void wallpaper_ble_transport_clear_candidate_passkey(
    wallpaper_ble_transport_t *transport);
bool wallpaper_ble_transport_publish_rebind_status(
    wallpaper_ble_transport_t *transport,
    const uint8_t bytes[WALLPAPER_REBIND_STATUS_BYTES]);
bool wallpaper_ble_transport_snapshot_bond(
    wallpaper_ble_transport_t *transport,
    wallpaper_owner_identity_t owner,
    wallpaper_rebind_journal_record_t *snapshot);
bool wallpaper_ble_transport_restore_bond(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_journal_record_t *snapshot);
bool wallpaper_ble_transport_delete_bond(
    wallpaper_ble_transport_t *transport,
    wallpaper_owner_identity_t identity);
bool wallpaper_ble_transport_bond_exists(
    wallpaper_ble_transport_t *transport,
    wallpaper_owner_identity_t identity);
```

- [ ] **Step 1: Write static RED gates for the exact GATT surface**

The tests must require:

```text
UUID A7E50007-7D3B-4F62-8A71-42E0C6B2E001
flags BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_NOTIFY
no READ, READ_ENC, READ_AUTHEN, WRITE_ENC, or WRITE_AUTHEN on Rebind
all five old characteristics retain their existing flags and UUIDs
MAX_CONNECTIONS=1
MAX_BONDS=2
```

They must also reject Flash/NVS/Owner/UI calls in `gatt_access_callback`, reject callback blocking sends, require exact 28-byte bounded copy, require a distinct rebind notify subscription flag, and require every event stamp field.

- [ ] **Step 2: Add behavioral source gates for request-driven SMP**

Require no unconditional `ble_gap_security_initiate()` in CONNECT. Require passkey injection only after one lock-protected record containing the current candidate stamp, nonce, passkey, and absolute deadline is published; the callback compares connection/session/generation/incarnation/peer and rejects `now_ms >= deadline_ms`. Require `BLE_GAP_EVENT_REPEAT_PAIRING` to return RETRY only for that armed same-identity candidate after snapshot, verified journal, and worker-context old-bond deletion have completed; otherwise IGNORE. The callback never deletes a bond.

- [ ] **Step 3: Run architecture RED**

```powershell
& esp32/tests/architecture/wallpaper-v2-gatt.test.ps1
& esp32/tests/architecture/wallpaper-ble-layering.test.ps1
& esp32/tests/architecture/wallpaper-ble-review.test.ps1
& esp32/tests/architecture/display-performance.test.ps1
```

Expected: failures identify missing UUID/event/API and `MAX_BONDS=1`.

- [ ] **Step 4: Add the unauthenticated characteristic before the authorization gate**

In the GATT callback, identify the Rebind value handle first. Accept only `BLE_GATT_ACCESS_OP_WRITE_CHR`, flatten at most 28 bytes, reject any other length at ATT level, stamp the event with the active callback context, and enqueue it with zero ticks. Only then enter the existing encrypted/Owner gate for Control, Data, Status, Capabilities, and Device Info. If the zero-tick queue send fails, coalesce a BUSY event without publishing candidate/passkey state; the worker emits `ERROR/INTERNAL` for an unowned rebind connection and never arms it.

- [ ] **Step 5: Implement worker-context bond conversion and host locking**

Convert between `struct ble_store_value_sec` and `wallpaper_rebind_security_record_t` field by field. A persisted Owner used for bond operations must be exactly seven bytes: NimBLE address type followed by six address bytes; reject every other length without store access. Run `ble_store_read_*`, `ble_store_write_*`, and `ble_store_util_delete_peer` only in the worker-facing adapter under the NimBLE host lock required by ESP-IDF; callbacks only set bounded atomic request flags. Read/write both `our_sec` and `peer_sec`. After restoring, read both back and compare all canonical fields.

- [ ] **Step 6: Update configuration without broad warning suppression**

Set `CONFIG_BT_NIMBLE_MAX_BONDS=2` and keep `CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1`. Re-evaluate the existing one-bond `-Wno-error=array-bounds` workaround in `esp32/components/app/CMakeLists.txt`: remove it if the clean ESP build proves unnecessary at capacity two; otherwise retain it only for the vendored `ble_store_nvs.c` translation unit with a revised accurate comment.

- [ ] **Step 7: Run architecture GREEN**

Run the four scripts from Step 3.

Expected: each exits 0; the output confirms one logical Owner, two physical bonds, one connection, six fixed characteristics, and callback layering.

- [ ] **Step 8: Commit**

```powershell
git add esp32/sdkconfig.defaults esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.h esp32/components/app/providers/ble/wallpaper/wallpaper_ble_transport.c esp32/components/app/CMakeLists.txt esp32/tests/architecture/wallpaper-v2-gatt.test.ps1 esp32/tests/architecture/wallpaper-ble-layering.test.ps1 esp32/tests/architecture/wallpaper-ble-review.test.ps1 esp32/tests/architecture/display-performance.test.ps1
git commit -m "feat(wallpaper): expose request-driven rebind GATT"
```

---

### Task 6: Worker Integration, Staging Semantics, and Boot Recovery

**Files:**
- Modify: `esp32/components/app/services/wallpaper/wallpaper_io_worker.c`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_transfer_service.h`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_transfer_service.c`
- Modify: `esp32/tests/host/wallpaper_transfer_service_test.c`
- Create: `esp32/tests/host/wallpaper_rebind_worker_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/architecture/wallpaper-ble-review.test.ps1`

**Interfaces:**
- Consumes: Tasks 1–5 APIs.
- Produces one staging-only API and integrates EEPR events/results:

```c
void wallpaper_transfer_service_abort_staging_only(
    wallpaper_transfer_service_t *service);
```

- [ ] **Step 1: Write transfer RED tests for success-only staging cleanup**

Set `staging_live=true` with a fake storage abort counter and committed repository count. Assert `abort_staging_only` calls storage abort once, clears transfer metadata and grants, preserves `wallpaper_open`, `playback_active`, repository count/capacity, and committed items. Repeated calls are idempotent. Existing close/disconnect/timeout semantics remain unchanged.

- [ ] **Step 2: Write worker seam RED tests**

Compile `wallpaper_io_worker.c` through its host seam and prove:

- RADIO_START advertises without a passkey and publishes ADVERTISING even with no Owner;
- one valid REBIND_FRAME generates one passkey, starts at the event time, publishes exact ARMED status, and emits value-only UI state;
- callback queue overflow cannot arm;
- PASSKEY_DISPLAYED/SECURED from stale session, generation, incarnation, handle, peer, or an expired deadline cannot enter PAIRING or commit;
- at 29,999 ms ARMED remains; at 30,000 ms EXPIRED is published then candidate disconnect occurs after notify completion/guard timeout;
- matching cancel, candidate disconnect, RADIO_STOP, and worker stop restore the old state;
- only successful Owner replacement calls staging abort;
- factory reset clears Owner, journal, all bonds, staging, and committed repository as its existing product contract requires;
- boot calls reconciliation before advertising.

- [ ] **Step 3: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/rebind --target wallpaper_transfer_service_test_run wallpaper_rebind_worker_test_run
```

Expected: transfer test lacks `abort_staging_only`; worker test observes eager passkey generation and missing EEPR event integration.

- [ ] **Step 4: Implement worker ownership and ordering**

Add `wallpaper_rebind_service_t` to the worker. On RADIO_START, call `wallpaper_ble_transport_start_advertising(&worker->transport, false, 0U, epoch)` and publish ADVERTISING with empty passkey. On CONNECTED, compare the stamped peer to the persisted Owner: call `wallpaper_ble_transport_initiate_security` only for that Owner; leave an unowned candidate connected but unpaired until EEPR is armed and Flutter calls `createBond()`. On REBIND_FRAME, decode first, generate a uniform six-digit passkey with the existing hardware RNG only for an accepted new request, invoke the service, encode/publish EEPR status, then call `wallpaper_rebind_service_status_completed` with the matching token and publication result before enqueueing UI state. For a malformed exact-length frame, copy bytes 8..23 into the error-status nonce (all zero remains all zero) and return the decoder's stable error without changing session state. Poll every existing 10 ms worker iteration. PASSKEY_DISPLAYED calls the service pairing API and changes value-only UI state only after the active candidate and deadline check. A terminal result is published before arming the notify/disconnect guard. Never perform service side effects when `wallpaper_ble_transport_event_is_current` fails. Map a coalesced callback BUSY on an unowned connection to `ERROR/INTERNAL`, clear any candidate state, and disconnect after the guarded terminal notification; it must never arm a window.

- [ ] **Step 5: Implement boot and shutdown fences**

After Owner store and transport initialization but before accepting commands, run `wallpaper_rebind_service_reconcile_boot`. On RADIO_STOP/session close, restore any journal, clear candidate passkey, close transfer state, stop advertising, and disconnect. Deinit occurs only after queued teardown and notify/disconnect ownership have completed. Recovery failure publishes ERROR and leaves advertising disabled.

- [ ] **Step 6: Run focused GREEN**

```powershell
cmake --build esp32/.cache/host-tests/rebind --target wallpaper_transfer_service_test_run wallpaper_rebind_worker_test_run wallpaper_rebind_service_test_run
& esp32/tests/architecture/wallpaper-ble-review.test.ps1
```

Expected: all executables and the architecture gate pass.

- [ ] **Step 7: Commit**

```powershell
git add esp32/components/app/services/wallpaper/wallpaper_io_worker.c esp32/components/app/services/wallpaper/wallpaper_transfer_service.h esp32/components/app/services/wallpaper/wallpaper_transfer_service.c esp32/tests/host/wallpaper_transfer_service_test.c esp32/tests/host/wallpaper_rebind_worker_test.c esp32/tests/host/CMakeLists.txt esp32/tests/architecture/wallpaper-ble-review.test.ps1
git commit -m "feat(wallpaper): integrate transactional rebind worker"
```

---

### Task 7: Value-Only Rebind UI State

**Files:**
- Modify: `esp32/components/app_events/include/eebadge/events/ui_state.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.c`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.h`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.c`
- Modify: `esp32/tests/host/app_events_test.c`
- Modify: `esp32/tests/host/domain_models_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/architecture/wallpaper-value-contract.test.ps1`
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`

**Interfaces:**
- Consumes: stable rebind state/error values; no service header is included in public UI headers.
- Produces:

```c
#define APP_UI_MSG_VERSION 10U

typedef enum {
    APP_UI_WALLPAPER_REBIND_IDLE = 0,
    APP_UI_WALLPAPER_REBIND_ARMED = 1,
    APP_UI_WALLPAPER_REBIND_PAIRING = 2,
    APP_UI_WALLPAPER_REBIND_SUCCEEDED = 3,
    APP_UI_WALLPAPER_REBIND_TERMINAL = 4,
} app_ui_wallpaper_rebind_state_t;

/* Append to app_ui_wallpaper_state_t and task_wallpaper_ble_result_t. */
uint16_t rebind_error_code;
uint8_t rebind_state;
uint8_t rebind_seconds_remaining;
```

Keep the existing `passkey_text[7]`; it is nonempty only while rebind state is ARMED or PAIRING.

- [ ] **Step 1: Write ABI/value RED assertions**

Bump exact version assertions to 10, recalculate and freeze `sizeof`/`offsetof` after appending fields, assert no pointer in public value types, and assert enum numeric values. Add reducer tests that clamp seconds to 30, clear code on terminal/idle, reject non-six-digit passkeys, ignore stale session results, and preserve repository/playback state while rebind fields change.

- [ ] **Step 2: Run RED**

```powershell
& esp32/tests/host/app-events-host.test.ps1
& esp32/tests/architecture/wallpaper-value-contract.test.ps1
& esp32/tests/architecture/simulator-interaction-parity.test.ps1
```

Expected: version/size/field assertions fail because UI ABI 10 is absent.

- [ ] **Step 3: Append fields and reduce worker results**

Do not reorder old struct members. Extend `wallpaper_state_set_ble_status` with the three rebind values, validate them before mutating, and copy them into `app_ui_msg_t`. `task_wallpaper_tick` consumes the extended BLE result under the existing session epoch fence. IDLE/terminal states zero `passkey_text` and remaining seconds.

- [ ] **Step 4: Run GREEN**

Run all three commands from Step 2.

Expected: app-events host tests and both architecture scripts exit 0.

- [ ] **Step 5: Commit**

```powershell
git add esp32/components/app_events/include/eebadge/events/ui_state.h esp32/components/app/tasks/task_wallpaper.h esp32/components/app/tasks/task_wallpaper.c esp32/components/app/domain/wallpaper/wallpaper_state.h esp32/components/app/domain/wallpaper/wallpaper_state.c esp32/tests/host/app_events_test.c esp32/tests/host/domain_models_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/architecture/wallpaper-value-contract.test.ps1 esp32/tests/architecture/simulator-interaction-parity.test.ps1
git commit -m "feat(wallpaper): publish value-only rebind state"
```

---

### Task 8: Dedicated Pairing Modal and Input Blocking

**Files:**
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/architecture/display-performance.test.ps1`

**Interfaces:**
- Consumes: `app_ui_wallpaper_state_t.rebind_*` and existing passkey text.
- Produces appended render data:

```c
typedef struct {
    bool visible;
    uint8_t seconds_remaining;
    char passkey[APP_UI_WALLPAPER_PASSKEY_BYTES];
} wallpaper_view_pairing_t;

/* Append to wallpaper_view_render_data_t. */
wallpaper_view_pairing_t pairing;
```

- [ ] **Step 1: Add fake-LVGL observability and RED tests**

Expose object creation/deletion counts, visible text, clickable flags, and top-layer ordering. Drive real controller updates and assert:

- opening Wallpaper alone never creates/shows the modal;
- ARMED shows exactly `Pair new device`, zero-padded six digits, `30s`, and `Confirm this code on your phone`;
- updates 30 -> 29 -> 1 without recreating the modal or leaking timers/objects;
- gallery tap, swipe, delete, hold, preview, and transfer actions produce no command/callback while visible;
- terminal, disconnect, session replacement, and page exit remove it exactly once and clear code;
- back/exit still initiates the existing fenced RADIO_STOP path;
- stale UI sequence cannot resurrect a dismissed modal.

- [ ] **Step 2: Run RED**

```powershell
& esp32/tests/host/app-events-host.test.ps1
```

Expected: modal object/text/input assertions fail because pairing is still rendered inline.

- [ ] **Step 3: Render one fixed modal subtree**

Create a full-page input-capturing overlay and centered pane during `wallpaper_view_render_carousel`, reuse it for updates, and hide it otherwise. Set title/code/countdown/instruction text from copied render values. Never retain a pointer into `app_ui_msg_t`. Route overlay events only to the existing exit/back behavior; suppress carousel gesture callbacks while visible.

- [ ] **Step 4: Remove inline pairing status**

In the controller, stop producing `Pairing` and `Code %.6s` in the ordinary status/detail lines. Set `data.pairing.visible` only for ARMED/PAIRING with a valid six-digit code and seconds 1..30. `input_enabled` becomes false whenever the pairing modal is visible.

- [ ] **Step 5: Run GREEN and lifecycle repetition**

```powershell
& esp32/tests/host/app-events-host.test.ps1
& esp32/tests/architecture/display-performance.test.ps1
```

Expected: host and performance tests pass, with five consecutive modal show/update/hide cycles producing balanced object/timer ownership.

- [ ] **Step 6: Commit**

```powershell
git add esp32/components/ui/apps/wallpaper/wallpaper_view.h esp32/components/ui/apps/wallpaper/wallpaper_view.c esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/fakes/fake_lvgl.c esp32/tests/host/fakes/include/lvgl.h esp32/tests/architecture/display-performance.test.ps1
git commit -m "feat(wallpaper): show dedicated rebind code modal"
```

---

### Task 9: Protocol Documentation and Flutter Handoff

**Files:**
- Create: `docs/protocols/wallpaper-rebind-v1.md`
- Modify: `docs/architecture/firmware-architecture.md`
- Modify: `docs/handover/2026-08-07-animated-wallpaper-flutter-handoff.md`
- Create: `esp32/tests/architecture/wallpaper-rebind-contract.test.ps1`
- Modify: `esp32/tests/architecture/project-structure.test.ps1`

**Interfaces:**
- Consumes: all frozen names, bytes, states, and UI behavior from Tasks 1–8.
- Produces: a self-contained Flutter contract; no Flutter source edits.

- [ ] **Step 1: Write a failing cross-source conformance gate**

The PowerShell test parses firmware headers, transport UUID/flags, `sdkconfig.defaults`, and the new Markdown tables. It must compare exact UUID, 28/32 byte sizes, opcodes, states, errors, 30,000 ms, `MAX_CONNECTIONS=1`, `MAX_BONDS=2`, and the statement that all old characteristics remain authenticated. It must also reject any documentation that says opening Wallpaper alone displays a code or that timeout removes the old Owner.

- [ ] **Step 2: Run RED**

```powershell
& esp32/tests/architecture/wallpaper-rebind-contract.test.ps1
```

Expected: test fails because `wallpaper-rebind-v1.md` is absent.

- [ ] **Step 3: Write the byte protocol document**

Include exact request/status tables, CRC algorithm, fixed golden request and status hex, malformed-frame behavior, idempotence, BUSY semantics under one connection, deadline rounding, subscription-before-write, terminal notification/disconnect behavior, security requirements, and absence-of-characteristic behavior. State explicitly that the passkey never appears in a GATT value.

- [ ] **Step 4: Update Flutter handoff with an executable interaction contract**

Specify this exact order:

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

Document that local `removeBond` does not change device Owner, a connection failure maps to `device busy or Wallpaper not open`, BUSY does not extend/reassign the window, and timeout/failure leaves the old Owner intact. Provide a Dart data model and codec pseudocode using `ByteData.setUint16(offset, value, Endian.little)` and `ByteData.setUint32(offset, value, Endian.little)` with the same CRC parameters, without editing the APP repository.

- [ ] **Step 5: Update architecture ownership and recovery text**

Document callback/worker boundaries, one logical Owner/two physical bonds, portable journal bytes, same-identity repeat pairing, boot reconciliation, success-only staging cleanup, and the accepted proximity availability risk.

- [ ] **Step 6: Freeze tracked handoff hashes**

Compute hashes only after all production and protocol files are final:

```powershell
Get-FileHash -Algorithm SHA256 esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.h,esp32/components/app/services/wallpaper/wallpaper_rebind_protocol.c,docs/protocols/wallpaper-rebind-v1.md | Format-Table Path,Hash
```

Add exact lowercase SHA-256 values to the tracked Flutter handoff and make the conformance test verify them.

- [ ] **Step 7: Run GREEN and commit**

```powershell
& esp32/tests/architecture/wallpaper-rebind-contract.test.ps1
& esp32/tests/architecture/project-structure.test.ps1
git add docs/protocols/wallpaper-rebind-v1.md docs/architecture/firmware-architecture.md docs/handover/2026-08-07-animated-wallpaper-flutter-handoff.md esp32/tests/architecture/wallpaper-rebind-contract.test.ps1 esp32/tests/architecture/project-structure.test.ps1
git commit -m "docs(wallpaper): hand off rebind protocol"
```

Expected: both scripts pass and the commit contains no Flutter source.

---

### Task 10: Full Verification, Clean Build, and Acceptance Handoff

**Files:**
- Create: `.superpowers/sdd/wallpaper-rebind-verification-report.md` (ignored evidence report; do not stage)
- Modify only if a verified failure exposes an in-scope defect: files already listed in Tasks 1–9, with a separate RED/GREEN fix commit.

**Interfaces:**
- Consumes: completed feature commits and repository scripts.
- Produces: reproducible automated evidence, clean ESP artifacts, and a physical acceptance checklist; no flash unless the user later gives explicit authorization.

- [ ] **Step 1: Verify branch and protected files before tests**

```powershell
git branch --show-current
git status --short
git diff --check
Get-FileHash -Algorithm SHA256 README.md,docs/handover/2026-08-07-firmware-development-handover.md,docs/superpowers/plans/2026-08-07-firmware-development-handover.md
```

Expected: branch is `feature/wallpaper-rebind`; only the three known user-owned paths are dirty/untracked; diff check is clean; hashes match the recorded pre-implementation values.

- [ ] **Step 2: Run every focused executable explicitly**

```powershell
& esp32/tests/host/app-events-host.test.ps1
& esp32/.cache/host-tests/rebind/wallpaper_rebind_protocol_test.exe
& esp32/.cache/host-tests/rebind/wallpaper_rebind_session_test.exe
& esp32/.cache/host-tests/rebind/wallpaper_owner_test.exe
& esp32/.cache/host-tests/rebind/wallpaper_rebind_journal_test.exe
& esp32/.cache/host-tests/rebind/wallpaper_rebind_service_test.exe
& esp32/.cache/host-tests/rebind/wallpaper_rebind_worker_test.exe
```

Expected: each exits 0 and prints its explicit OK marker.

- [ ] **Step 3: Run the complete suite from a fresh test process**

```powershell
& esp32/tests/run-tests.ps1 -Suite all
```

Expected: the final line begins `EEBADGE_TESTS_OK suite=all count=` and ends `failures=0`, and the log contains every new rebind executable marker. Record the actual count; do not predict or hardcode it.

- [ ] **Step 4: Run toolchain health and one clean firmware build**

```powershell
& esp32/tools/bootstrap.ps1
& esp32/tools/doctor.ps1 -RequireDevice:$false
& esp32/tools/build.ps1 -Clean
```

Expected: bootstrap and doctor report ESP-IDF v5.5.4/esp32s3; build reports `EEBADGE_BUILD_OK` and publishes a manifest whose Git commit and source digest match the current tree. If a generated source causes digest drift, diagnose it and fix only through a separate tested commit; never bypass manifest validation.

- [ ] **Step 5: Inspect build security and size evidence**

Verify the manifest contains exactly bootloader at `0x0`, partition table at `0x8000`, and app at `0x10000`; no command contains `erase_flash`, `erase-region`, or format operations. Record app size/hash and confirm NVS/SPIFFS regions are not build outputs.

- [ ] **Step 6: Perform final scope and history audit**

```powershell
git diff --name-status 0f5b59bfd6de6051604ea00d82417166ebcd0aed..HEAD
git diff --check 0f5b59bfd6de6051604ea00d82417166ebcd0aed..HEAD
git status --short
git log --oneline 0f5b59bfd6de6051604ea00d82417166ebcd0aed..HEAD
```

Expected: every changed path is listed in this plan or is the approved design/plan document; the index is empty; user files remain untouched; no merge/push/main commit exists.

- [ ] **Step 7: Write the ignored verification report**

Record command, UTC/local time, exit code, decisive output, commit hash, source digest, manifest/artifact hashes, protected-file hashes, and explicit `NOT RUN` rows for flash and two-phone physical acceptance. Do not claim physical success from host tests.

- [ ] **Step 8: Hand off the physical two-phone checklist**

After Flutter implements EEPR and the user separately authorizes a normal non-erasing flash, execute and record:

1. Owner phone A uploads one static wallpaper and one animation.
2. Candidate phone B requests a window and times out; A reconnects and both committed items remain.
3. Conflicting same-connection nonce returns BUSY; a competing phone connection is presented as busy/not-open.
4. B requests again, calls `createBond`, confirms the displayed code, and receives SUCCEEDED.
5. B becomes the only logical Owner; A is denied.
6. Pre-existing unfinished staging is gone only after success; committed items remain.
7. After reboot B remains Owner, A remains denied, and no code appears until another valid EEPR request.

No physical step uses factory reset or whole-Flash erase.

---

## Final Review Checklist

- Every approved behavior in `docs/superpowers/specs/2026-08-09-wallpaper-rebind-design.md` maps to a task and an automated or explicitly physical acceptance check.
- Wire values are defined once in Task 1 and consumed consistently thereafter.
- Deadline ownership is pure and monotonic; no SMP event can start or extend it.
- Same-identity recovery is protected by a verified portable journal before old-bond deletion.
- Distinct-identity flow uses physical bond capacity two but logical Owner capacity one.
- Existing Wallpaper media protocols and committed repository behavior remain frozen.
- The BLE callback remains bounded and side-effect-free with respect to Flash, NVS, Owner, and UI.
- All host targets use `*_run ALL`, so the full suite executes rather than merely compiles them.
- UI ABI changes append fields and bump `APP_UI_MSG_VERSION` to 10 without pointers.
- Documentation is sufficient for Flutter implementation without modifying the APP repository.
- Full verification stops before flash and records physical acceptance as not run until separately authorized.
