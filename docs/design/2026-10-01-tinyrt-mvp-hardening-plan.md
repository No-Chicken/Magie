# TinyRT MVP protection and playable game implementation plan

**Goal:** strengthen the existing install/run/save path and deliver a playable round-screen Snake guest, verified through real BLE installation and guest input.

**Architecture:** Keep package v1 and the current bounded store layout. The core owns package trust, storage policy and isolation. SDK games only use the public ABI; EEBadge owns physical pairing recovery and rendering. Work continues in the existing product checkout/feature branch requested by the user; unrelated `.gitignore` and `esp32/tests/spikes/` edits stay untouched.

**Spec:** [current handoff and risk register](2026-10-01-tinyrt-handoff.md). User has authorized implementing the suggested MVP improvements, a small playable game, device trials, and commit/push. Master integration remains a later acceptance step.

## Contracts and review focus

- Preserve signed package v1 and existing guest ABI 1. No Flash partition changes, automatic formatting, device key/fuse writes or bootloader replacement.
- Device writes use the already authorized identified board, temporary OTA1 and reserved package/data area, with fresh backup verification and restoration; hardware identity must be rechecked.
- Physical bond recovery is a local UI operation with deliberate confirmation; it must never become an unauthenticated BLE opcode, and must only remove BLE bond records.
- Healthy applications remain discoverable when another installed package has a bad signature or corrupted bytes. IO/low-memory failures must not be mistaken for corrupt data. Preserve the newest structurally valid directory to avoid silently resurrecting uninstalled apps.
- Write throttling must retain changes in RAM, flush on normal stop, handle clock wrap and save failures, and avoid resetting its effective allowance merely by starting/stopping a guest.
- Trust restrictions must compare namespace boundaries (including the dot); an empty restriction preserves the current single publisher compatibility path. Revocation remains product-provisioned, not an unsigned remote command.
- Snake must use actual elapsed time, bounded commands/budget, touch release only, safe round-screen geometry and host-owned top return area. Native, real Wasm and device evidence remain distinct.

## Task 1: core protection (tinyrt only)

Files: `runtime/package/package.c`, `runtime/include/tinyrt_package.h`, `runtime/store/`, `runtime/manager/`, and associated core tests/docs.

- [x] Add failing tests for key namespace boundaries and acceptance/rejection with multiple keys; extend trusted-key policy without changing signed package encoding.
- [x] Add failing tests for high-frequency KV writes, delayed persistence, normal stop, failure, wrap and restart churn; implement bounded write policy with documented durability semantics.
- [x] Add failing tests for one corrupt app alongside one healthy app, reboot/uninstall/update, no accidental rollback, and IO/NO_MEMORY; implement quarantine without silently formatting or losing healthy apps.
- [x] Run existing complete core suite and new targeted tests; report API changes and review limitations. Root integrates product callers.

## Task 2: playable guest (SDK only)

Files: new `examples/snake/`, `tests/snake/`, SDK documentation. Keep contracts snapshots unchanged until core commit is finalized.

- [x] Implement test-driven classic Snake with score/best score, food, collision/game-over, pause/resume/restart, direction reversal protection and bounded elapsed-time catch-up.
- [x] Use 466x466 round-safe layout and existing ABI only; no external copyrighted assets/ROM and no new host shortcuts.
- [x] Test native logic and real WAMR draw/input/lifecycle/resource budgets; build deterministic signed development package for explicitly configured test trust.
- [x] Document play controls and durable best-score semantics, report package sizes and input coordinates for device acceptance.

## Task 3: physical pairing recovery (product BLE/receive UI only)

Files: `components/ble_ota/`, `svc_apps_receive.c`, relevant svc declarations, `ui_page_app_install.c`, i18n and targeted tests.

- [x] Add failing tests for local recovery refusal during transfer, failed radio stop, stale callbacks, clearing only BLE ownership records, and retry after failure.
- [x] Implement an explicit local confirmation flow in the existing receive page, with cancellation leaving bindings unchanged. No remote reset command.
- [x] Test real LVGL interaction and stop/forget/restart error paths; update fonts together if introducing CJK text.

## Task 4: root integration and acceptance

- [x] Configure product signing scope explicitly, document production trust provisioning versus public test keys; do not generate or commit production private keys.
- [x] Review all three diffs; run product service/UI/tool checks, SDK/core compatibility checks, Windows preview and firmware build.
- [x] Confirm device identity and original restore baseline; install Snake through the real BLE sender, send gameplay input and verify score, pause/restart, exit, persisted best score, duplicate install and recovery. Restore original firmware/data after authorized temporary trial.
- [x] Record measurements and unresolved items without claiming phone, NES, random physical power-cut or production security certification.
- [x] Commit and push submodules first, synchronize SDK contract provenance if needed, then commit product references and acceptance docs. Keep master unchanged pending user acceptance.

## Follow-on architectural work

R5 needs package health state plus a data snapshot/migration contract before automatic rollback is safe. R6 needs a versioned partition/store migration and read-only resource API before arbitrary capacity growth. This iteration documents these constraints and strengthens current failure handling; it does not silently reinterpret old Flash data, promise a full FS, or call a diagnostic NES a playable game.
