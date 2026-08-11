# Task 6 report: request-driven wallpaper Owner rebind merge

## Inputs and scope

- Integration base: `837e0681a8aa62d90dd3d1366778b13278e1161c`
- Fixed feature tip: `0256c02b292109ae31419ad97f32296f7e45a74a`
- Verified merge base: `0f5b59bfd6de6051604ea00d82417166ebcd0aed`
- Merge command: `git merge --no-ff --no-commit 0256c02b292109ae31419ad97f32296f7e45a74a`
- Task 6 amendments were treated as authoritative over the feature branch's
  stale suffix-06 and storage interfaces.
- Task 7 home/catalog and Task 8 navigation work were not entered.

Pre-merge baseline was clean. Host was 2/2, architecture was 15/15, and
porting was 4/4 before applying the fixed feature tip.

## Actual textual conflicts and resolution

The merge produced the ten predicted textual conflicts and no others.
No directory-level `ours` or `theirs` resolution was used.

| Conflict | Resolution |
| --- | --- |
| `wallpaper_ble_transport.c` | Kept Task 4/5 transport, Status and Storage Info behavior; integrated request-driven Rebind on independent suffix `07`, handles, CCCD, queue and lifecycle fences. |
| `wallpaper_ble_transport.h` | Preserved current transport and Storage Info interfaces; appended Rebind state without changing frozen transfer ABI. |
| `wallpaper_owner_store.c` | Kept current tri-state KV reads and added verified compare-and-replace with pending readback, commit, durable readback, discard and fault latch. |
| `wallpaper_io_worker.c` | Kept Task 5 repository/blob/auth-loss paths; integrated the request worker, staging-only success cleanup, exact reservation release and Storage Info refresh. |
| `eebadge_storage/include/eebadge/storage.h` | Kept `probe(ctx,key)` plus `PRESENT/ABSENT/ERROR`; rejected the feature's length-bearing probe interface. |
| `wallpaper-ble-layering.test.ps1` | Retained Task 5 gates and added request-driven Rebind/lifecycle checks. |
| `wallpaper-v2-gatt.test.ps1` | Froze `00..05`, Storage Info `06`, Rebind `07`, seven characteristics and independent subscriptions. |
| `tests/host/CMakeLists.txt` | Preserved all current host targets and added the Rebind, disconnect/readiness and transport fake dependencies. |
| `storage_adapter_test.c` | Kept current tri-state probe and operation-local blob error contracts. |
| `wallpaper_owner_test.c` | Combined current Owner authorization tests with compare-and-replace ambiguity/fault-latch coverage. |

Nineteen auto-merged paths modified by both histories were reviewed
semantically, especially transport, worker, UI state/view/controller, transfer
service, notification guard, architecture gates and host fakes.

## RED to GREEN ledger

| Gate | RED evidence/root cause | GREEN resolution and evidence |
| --- | --- | --- |
| KV interface | Feature restored a stale probe-with-length API and duplicate enums. | Removed the stale API from headers/NVS/tests; journal uses fixed bounded `get` then exact-length decode. Storage adapter host matrix passes 22 cases. |
| Owner replace | Feature changed RAM Owner without a fully verified durable CAS and could leak pending writes into a later shared commit. | Added set -> pending readback -> commit -> durable readback ordering. Every mutation ambiguity discards and latches `UNUSABLE` until reopen. Owner host cases 11 pass, including durable-absence erase verification. |
| Journal corruption | Feature treated some corrupt/wrong-length records as empty/clearable. | Absent is the only benign empty state. Probe/get/length/magic/version/CRC/sequence errors preserve durable bytes and fail closed. Journal host cases 19 with 34 corruptions pass. |
| Journal mutation latch | Review RED showed a committed-but-unreadable journal write could be followed by a clear in the same service instance. | Added service-owned journal fault latch. Any journal error discards pending state, blocks all later journal actions and requests until service reopen. Removed post-ambiguity PREPARED rewrite. Journal/Owner erase paths now probe durable absence after commit. |
| Durable Owner forward fence | New RED showed a distinct candidate Owner could commit durably, then an OWNER_COMMITTED journal-mark failure could roll back the old Owner. | Distinct durable Owner keeps PREPARED and both bonds; reboot detects the advanced Owner and completes forward. Same-identity pre-phase recovery remains snapshot-safe. |
| Exact reboot Owner identity | Independent review RED showed the journal stored only the old Owner, so any unrelated valid durable Owner could be mistaken for the candidate. A final review then showed an accepted identity migration changed only the runtime candidate, leaving the old transient identity durable. | Expanded the internal journal to 234 bytes with the exact candidate Owner identity. PREPARED/OWNER_COMMITTED forward recovery requires an exact candidate match; exact old Owner rolls back and any third identity remains fail-closed. Accepted identity migration now rewrites/verifies PREPARED with the resolved Owner before commit; rewrite failure latches the journal fault and rolls back. Rebind service cases increased to 37 and pass. |
| Rebind UUID collision | Feature allocated Rebind at suffix `06`, colliding with frozen Storage Info. | Storage Info remains `A7E50006`; Rebind moved in source, docs, tests and handoff to `A7E50007`. Actual registered values/CCCDs for `03/06/07` are dynamically checked. |
| Pre-auth request path | Rebind inherited normal Owner characteristic authorization. | Exact 28-byte suffix-07 REQUEST is accepted before Owner auth and copied to the queue; 27 bytes is rejected; the same connection remains blocked on suffix-01. |
| Request lifecycle | Feature RADIO_START could generate/display passkey without a request. | Normal start only initializes/advertises. Only exact suffix-07 REQUEST arms the 30-second session and creates a six-digit passkey. Faulted Owner stays closed. |
| Session fences | Stale handle/peer/generation and handle reuse were insufficiently tied together. | Requests and every side effect are fenced by nonce, epoch, transport generation, connection incarnation, handle and peer. `29,999 ms` is valid; `30,000 ms` expires; same nonce is idempotent and different nonce is BUSY. |
| Transport host link | Real transport could not initially link in the host harness because NimBLE bond-store, semaphore and timer seams were missing. | Added minimal deterministic fakes and Threads linkage. Transport runtime test passes exact-28, pre-Owner, queue-full, terminal-first and independent CCCD matrices. |
| Auth failure | ENC_CHANGE error handling could act without first resolving the exact descriptor peer and could regress Task 5 terminal-first behavior. | Exact connection descriptor/peer is resolved first; Owner loss latches the Task 5 terminal path, while non-Owner security is cleared without revoking the Owner. |
| Success cleanup | Feature used broad transfer cleanup and did not prove Task 5 reservation/cache refresh ordering. | Success calls staging-only abort, preserves committed/catalog/playback/open state, releases transfer reservation/owner exactly once, then refreshes Storage Info. Failure/cancel/timeout preserves staging. |
| Worker persistence namespace | Firmware compile RED found Rebind initialization using stale `worker->kv`. | Rebind Owner/journal uses `worker->auth_kv` (`wp_auth`); repository remains `wp_repo`; `app_main` remains sole NVS initializer and no production erase was introduced. |
| Bond capacity | Firmware static assertion RED found generated V1/S3 profiles still at one bond. | Defaults and both generated profiles use `CONFIG_BT_NIMBLE_MAX_BONDS=2`; architecture gates validate both profiles. |
| Architecture literals | Static gates still expected suffix `06`, six characteristics and direct journal primitives. | Updated gates to seven characteristics, suffix `07`, actual registered flags/handles and the fault-latching service journal wrappers. Architecture 17/17 passes. |
| Windows build encoding | Final V1 clean build reached i18n generation, then `idf.py` failed converting an Arabic glyph through the GBK console codec. | Repeated clean builds with `PYTHONUTF8=1`, `PYTHONIOENCODING=utf-8` and UTF-8 PowerShell output. Both pinned builds completed. This was an environment/output failure, not a compiler/source failure. |

## Post-merge hardening review from `22ad435`

The merge commit was independently reviewed again from clean HEAD
`22ad435ee8cae52b99a273283203eeab7d467590`. Every production-level finding
was first reproduced with a focused RED, then fixed without entering Task 7 or
Task 8. The resulting change remains an independent, intentionally uncommitted
fix set until the final pre-commit review is accepted.

| Area | Hardened behavior and regression coverage |
| --- | --- |
| Boot-forward authorization | PREPARED recovery now authorizes only the exact durable journal candidate in explicit boot-recovery context. Cold boot does not depend on transient runtime candidate state, while ordinary runtime authorization retains the exact epoch/generation/incarnation/handle/peer fence. |
| Journal/Owner ambiguity | A durable `OWNER_COMMITTED` mark followed by readback failure never performs destructive same-identity rollback. Rollback is allowed only after confirmed durable PREPARED. Journal faults and deauthorization failures preserve retry/fault evidence and fail closed. |
| Fault-stop recovery | Faulted disconnect recovery has a stop-only exact-candidate acknowledgement path. Both fault-before-stop and stop-before-fault orderings, transient acknowledgement refusal and replacement reconnect converge to quiescent shutdown without clearing durable fault evidence or admitting a new session. |
| Deadline event time | DISCONNECTED carries callback occurrence time. A request disconnected at 29,999 ms is CANCELED and at 30,000 ms is EXPIRED even when the event is consumed later, while all identity and connection fences remain exact. |
| Disconnect completion | ENOTCONN paths synthesize exactly one stamped DISCONNECTED for normal disconnect and auth-loss revoke. Tokenized immutable callback contexts, monotonic completion tombstones and single-producer claims prevent duplicate delivery, context ABA and recovery wedges. |
| Rejected CONNECT lifecycle | Rejected connections use provisional/confirmed raw intents, an in-flight terminate claim and observed completion. Initial and maintenance terminate calls share the same exact `(handle, token, generation)` state machine; post-close and normal-running rejects are retried autonomously, cannot kill a reused handle, and resume advertising only for the current active generation. START_CLAIMED completion remains a barrier until the start owner exits. |
| Lost-bond request window | The same-identity lost-local-bond flow records exact suffix-07 requests before auth-loss can win. A bounded per-candidate pending count survives queue receive/enqueue interleavings. Only exact Rebind requests bypass pre-auth gating; legacy CONTROL/DATA and stale SECURED events are rejected after auth loss. |
| Authorization generations | Auth-loss increments a stamped authorization generation and keeps the old generation tombstoned. A successful exact re-authorization admits only new-generation legacy events. Duplicate failures between terminal dequeue and revoke do not generate a second terminal. Live-security rechecks close the SECURED-to-commit downgrade window. |
| Physical staging cleanup | Storage abort, stream close, blob removal and reservation release return confirmed results. Failure preserves staging and `OWNER_COMMITTED` journal state for boot/poll retry. `cleanup_pending` is terminal: DATA/QUERY/COMMIT/grant publication cannot revive the transfer, and successful later cleanup releases owner/reservation and refreshes dynamic Storage Info for every terminal kind. |
| RADIO_START/stop compensation | Core currentness is rechecked at advertising and each outer mutation boundary. Success/error UI publication uses a valid command epoch. Stale-start compensation is driven by the transport epoch, accepts exact teardown events even when the outer epoch is zero, and leaves teardown/epoch ownership to the outer finalizer. A failed-start cleanup with pending status or staging work therefore completes on later polls instead of deadlocking shutdown. |

The final independent read-only reviews reported **Critical 0, Important 0**.
Their last analyzer runs covered transport, disconnect recovery and Rebind
worker state machines; the architecture contract/layering/review/GATT gates
and `git diff --check` were also green on the frozen candidate.

## Protocol and compatibility results

- Frozen transfer characteristics `00..05` remain unchanged.
- Task 4 Status remains exact 32 bytes with negotiated v1/v2 identity and its
  malformed/BUSY/overflow/reconnect vectors green.
- Storage Info remains exact 56-byte EEPS on suffix `06`, encrypted + MITM +
  Owner, Read + Notify.
- Rebind is exact EEPR request/status protocol on suffix `07`; REQUEST is 28
  bytes and status is 32 bytes.
- Suffix `03` Status, suffix `06` Storage Info and suffix `07` Rebind have
  independent value handles, CCCDs, subscription state and both-direction
  non-interference coverage.
- UI ABI appends Rebind fields without reordering battery, wallpaper or Task 5
  fields. The modal remains in the wallpaper UI for Task 6.
- Protocol/handoff hashes were regenerated after the suffix allocation update.

## Final verification

Focused host outputs:

- `WALLPAPER_OWNER_TESTS_OK cases=11 compare_replace=verified durable_erase=verified fault_latch=closed`
- `WALLPAPER_REBIND_JOURNAL_TESTS_OK cases=19 corruptions=34`
- `WALLPAPER_REBIND_SERVICE_TESTS_OK cases=37 fixed_heap=none`
- `WALLPAPER_REBIND_SESSION_TESTS_OK`
- `WALLPAPER_REBIND_WORKER_TESTS_OK`
- `WALLPAPER_BLE_TRANSPORT_TESTS_OK ... cccds=03+06+07-independent rebind07=exact28+pre-owner auth_loss=terminal-first...`
- Disconnect recovery, readiness, radio start, protocol, transfer service,
  repository, storage adapter and auth-loss focused targets all pass.

Suites after the post-merge hardening fixes:

| Command | Result |
| --- | --- |
| `run-tests.ps1 -Suite host` | PASS, 2/2 scripts and all host C targets |
| `run-tests.ps1 -Suite architecture` | PASS, 17/17 |
| `run-tests.ps1 -Suite porting` | PASS, 4/4 |
| Fresh `run-tests.ps1 -Suite all` after moving the old host cache aside | PASS, 31/31 (`EEBADGE_TESTS_OK suite=all count=31 failures=0`) |

Independent read-only review reported and re-reviewed the persistence edges:
the journal initially lacked the exact candidate Owner identity, erase success
did not prove durable absence, and the first exact-identity fix did not rewrite
PREPARED after privacy identity resolution. Each was reproduced with a focused
RED and fixed as described above. The final fresh run below includes all fixes.
The final independent re-review reported Critical 0, Important 0, Minor 0.

Pinned serial firmware builds used ESP-IDF `v5.5.4` at commit
`735507283d5b2f9fb363a1901172dbd9e847945d`:

| Board | Clean build result | Image / partition |
| --- | --- | --- |
| `eebadge_v1` | PASS | `4,254,480` bytes (`0x40eb10`); SHA-256 `e1279be20b26195d7b50dca7877a532eba5b80841eb46c16dea09f7fc13c9bf9`; 8 MiB app; `0x3f14f0` (49%) free |
| `eebadge_s3` | PASS | `4,255,248` bytes (`0x40ee10`); SHA-256 `3846175fb3036c6d4f3152b711c68f8713491ca095eee7b809244f2c2ee68214`; 8 MiB app; `0x3f11f0` (49%) free |

Both manifests identify base commit `22ad435ee8cae52b99a273283203eeab7d467590`
and the same dirty-tree source digest
`c334d87132425c97a65135d697e49503ab48005476ffd6505b12e440392b01ff`,
so the V1/S3 binaries were built from the same frozen fix candidate.

Physical BLE/display tests: **NOT RUN**. No hardware was exercised in this
task, so physical pairing, passkey display and radio interoperability remain a
hardware-validation follow-up rather than a claimed result.

## Commit audit checklist

- Original merge parents remain verified: base `837e068...`, fixed tip
  `0256c02...`, merge-base `0f5b59b...`; merge commit `22ad435...` has those
  exact parents.
- Independent hardening fix base: `22ad435ee8cae52b99a273283203eeab7d467590`.
- `git ls-files -u` is empty and no conflict markers remain.
- `git diff --check` passes on the unstaged hardening candidate; no files are
  staged before the requested pre-commit review.
- Original merge commit message: `merge: integrate wallpaper owner rebind`.
