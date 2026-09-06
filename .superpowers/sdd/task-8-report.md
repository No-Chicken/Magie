# Task 8 report: Home root and bottom-swipe Launcher

## Inputs and frozen scope

Task 8 was implemented from the clean authoritative base
`f493232e53e3e0eb2a88e124aacaff7abea3b997`.

The change owns navigation, gestures, page lifecycle handoff and runtime UI
metrics. Task 7's typed carousel, global Rebind modal, explicit BLE lifecycle
and global three-surface bound remain intact. The state ABI remains version 11,
the command ABI remains version 7, and `lv_lib_pm_page_t` remains exactly four
fields. Task 1-6 protocol, storage, transfer, BLE and authentication contracts
were not changed.

## Implemented result

| Area | Result |
| --- | --- |
| Sole resident root | Startup reaches `home` except for an explicit diagnostic-only compile-time autostart. Home is registered as the independent resident root policy, built once, never pushed beneath Launcher and not destroyed while apps open and close. Its widgets remain resident while `did_hide` releases wallpaper frame/cache resources only after the screen truly leaves LVGL's display pipeline. |
| Directional stack flow | Home bottom-up pushes Launcher with `MOVE_TOP`; Launcher down pops with `MOVE_BOTTOM`; app selection pushes with `MOVE_LEFT`; app exit pops with `MOVE_RIGHT`. Only `ESP_ERR_NOT_FOUND` falls back to `goto_root(home)`, so other failures do not silently clear the stack. Successful exits are one-shot. |
| Four-field page manager | The generic page descriptor stays at four fields. Directional root/push/pop APIs, stack rollback, same-page idempotence and failure-atomic timer allocation were added without moving app lifecycle callbacks into the generic descriptor. `flush_pending_destroy()` remains the rapid-navigation ownership mechanism. |
| Real LVGL rapid navigation | PM models LVGL's active/loading/previous screen states instead of assuming an animated target is active immediately. A public zero-time animation refresh establishes the pending target before rapid reverse/superseding navigation. Home-to-A-to-Home, Home-to-A-to-B, animated-to-direct and animated-to-none paths retain or release the resident root correctly. |
| Resident handoff fence | `transition_active()` covers both the PM completion timer and an outstanding resident hide. This closes the real ordering where the PM timer can run before LVGL's animation timer/`SCREEN_UNLOADED`, preventing management cache warm-up from exceeding the global three-surface bound while Home is still displayed. |
| Composite lifecycle | The existing Task 7 composite observer remains the only PM observer. `WILL_LEAVE` synchronously deactivates app/Home business work; `DID_ENTER` activates the accepted destination. Delayed controller `destroy()` paths release UI resources without posting duplicate CLOSE, HOLD_CANCEL, radio stop, playback stop or session-deactivate commands. |
| Single-owner gesture arena | One 12 px, tie-horizontal arena owns every press until RELEASE/PRESS_LOST/CANCEL/INDEV_RESET. Priority is modal/current capture, native sheet control, open/top-edge sheet, bottom-edge Launcher, horizontal wallpaper, page-local capture, then tap. Owners cannot be stolen, and a release causes at most one navigation. |
| Home and Launcher glue | Home alone drives passive Sheet dragging, carousel and bottom Launcher claims. Sheet controls are recognized only when they are descendants of the Sheet. Launcher uses the same arena, consumes all locked sequences to prevent trailing button clicks, and suppresses navigation during PM transitions. Wallpaper-build failure shows a visible fallback while preserving top/bottom shell navigation. |
| Runtime metrics | `ui_metrics` derives width, height, edge zones, transition distance and round safe size from the current LVGL display. Navigation and gesture code contains no literal 464/466; fixed 466 storage/decoder/BSP asset boundaries remain allowed. Host glue is exercised at 360x400. |

## RED to GREEN ledger

Every production behavior was preceded by a focused failing test or a
deterministic review reproduction.

| Behavior | RED evidence | GREEN result |
| --- | --- | --- |
| Root/stack contract | Startup and exits still used direct page cycling/Launcher clearing; no Home bottom-up route or directional stack API existed. | Architecture and true-source host gates now prove the four navigation directions, sole Home root, stack preservation and empty-stack Home fallback. |
| One-owner gestures | Home, Sheet and Launcher had independent threshold/event paths, allowing callback-order races and multiple actions. | Pure arena tests cover 11/12 px boundaries, horizontal ties, immutable ownership, edge direction, modal/sheet/transition/delete/preview suppression and all cleanup paths. True-source Home/Launcher/Sheet tests prove one action per release. |
| Sheet control membership | Any clickable object could be treated as a Sheet control before ancestry was established. | Outside clickables return false; only a clickable descendant whose ancestor chain reaches the Sheet captures the sequence. |
| Home residency | Initial PM animation still auto-deleted Home, and the old test incorrectly expected its destroy callback. | Independent resident registration retains the same screen/widgets; tests assert Home build once, runtime destroy zero and exact `did_hide` resource handoff. |
| Rapid active/loading race | In real LVGL, Home remained active before the first animation tick, so a rapid return could be ignored as `target == active`, while an animated-to-direct route could delete the wrong screen. | Fake LVGL now models active/loading/previous independently. PM synchronizes the pending screen before accepting a superseding route; rapid reverse/direct/none tests pass. |
| Completion allocation | A screen animation could be accepted before its cleanup timer was allocated; timer failure destroyed early or lost the transition guard. | Completion ownership is allocated before build, observer, current-page and stack mutation. Failure injection proves atomic rejection and stack preservation. |
| Timer/event reverse order | Fake LVGL originally always completed the screen transition before PM timers, hiding a real linked-list ordering window. | The test first fires PM timers and observes `did_hide=0` with transition still active, then completes `SCREEN_UNLOADED` and observes exact-once hide plus guard clear. |
| Legacy stack rollback | `next/prev` cleared the stack before a target screen was successfully created. | Allocation-failure tests prove the prior current page and back stack remain usable. |
| Launcher click-through | An upward page-owned swipe or single-app horizontal swipe could lock an owner but still fall through to the app button's CLICKED event. | Every non-NONE release consumes the trailing click before direction-specific action; real button event tests prove no accidental launch. |
| Home wallpaper failure | A failed wallpaper build fed `input_locked()` and could permanently block both root shell gestures. | A visible unavailable state disables only wallpaper preview/carousel work; Launcher and Sheet remain reachable. |
| App exit/lifecycle | Apps cleared to Launcher directly and delayed destroy repeated business CLOSE/cancel/stop work. | App exits pop right with NOT_FOUND-only Home fallback and one-shot guards. Dynamic command logs plus static gates prove leave owns business shutdown and destroy adds no command. |
| Runtime dimensions | Navigation, modal and outer app surfaces retained fixed 464/466 values, and older gates required those literals. | Consumers use `ui_metrics`; old gates now enforce runtime semantics while retaining fixed asset/BSP contracts. Exact 11/12 modal movement boundaries also match the shared lock. |

## Verification

The final candidate was verified without staging or committing it.

| Command/gate | Result |
| --- | --- |
| Focused PM, gesture arena, Home navigation, Home wallpaper, Rebind modal, LVGL timer ownership and app interaction targets | PASS |
| Final `run-tests.ps1 -Suite host` | PASS, 2/2 scripts; all host C targets built and executed |
| Final `run-tests.ps1 -Suite architecture` | PASS, 18/18 |
| `run-tests.ps1 -Suite porting` | PASS, 4/4 |
| `run-tests.ps1 -Suite bsp` | PASS, 4/4 |
| `run-tests.ps1 -Suite workflow` | PASS, 4/4 |
| Final fresh `run-tests.ps1 -Suite all` after moving the host build cache aside | PASS, 32/32 (`EEBADGE_TESTS_OK suite=all count=32 failures=0`) |

The true-source navigation target reported runtime display `360x400`, a
single owner and a 12 px lock. The app interaction target reported
`wallpaper_peak=3` and balanced `wallpaper_alloc=132 wallpaper_free=132`.

Pinned serial firmware builds used ESP-IDF `v5.5.4` at commit
`735507283d5b2f9fb363a1901172dbd9e847945d`, with UTF-8 Python/console output
and a full clean before each final build:

| Board | Clean build result | Image / partition |
| --- | --- | --- |
| `eebadge_v1` | PASS | `4,264,960` bytes (`0x411400`); SHA-256 `64c38759ab720fa8de7fef5909caca6f2e2307d78271e9545f66ea588cc0ecae`; 8 MiB app; `0x3eec00` (49%) free |
| `eebadge_s3` | PASS | `4,265,744` bytes (`0x411710`); SHA-256 `87c4772a4db8c83f20985257be85aeec181bf3ccb8a87d18d243b2ecc7237e09`; 8 MiB app; `0x3ee8f0` (49%) free |

The first V1 attempt reproduced the known Windows GBK output failure before
source compilation. Re-running with `PYTHONUTF8=1`,
`PYTHONIOENCODING=utf-8` and UTF-8 console streams completed. The partial
configuration directory was moved out of the repository to the system temp
backup area before final verification; it is not part of the candidate.

Physical display/touch/BLE tests: **NOT RUN**. No board was flashed or
exercised, so physical edge gestures, animation direction, display output and
radio behavior remain hardware-validation follow-ups rather than claimed
results.

## Static scope audit

- Authoritative HEAD remains
  `f493232e53e3e0eb2a88e124aacaff7abea3b997`.
- Unmerged paths: 0.
- Conflict markers: 0.
- Staged files: 0.
- Generated wallpaper assets, dependency locks and sdkconfig files changed: 0.
- Untracked files are only the five intended Task 8 sources/tests:
  `ui_metrics.c`, `ui_metrics.h`, `home-navigation-contract.test.ps1`,
  `gesture_arena_test.c` and `home_navigation_test.c`.
- `git diff --check`: PASS; only repository line-ending notices were emitted.
- Generic PM descriptor fields: exactly 4.
- UI state/command ABI: 11/7.
- Navigation/gesture literal 464/466: 0, enforced by architecture gate.
- Global uploaded wallpaper surface peak: 3, enforced dynamically and
  statically.

Final independent current-diff review results:

- LVGL/resident PM reviewer: **0 Critical / 0 Important** after verifying
  active/loading/previous rapid transitions, timer-before-unload ordering,
  `did_hide` exact-once cleanup and allocation failure atomicity.
- Full Task 8 reviewer: **0 Critical / 0 Important** after verifying root and
  stack flow, gesture ownership, lifecycle teardown, runtime metrics, frozen
  ABI/surface contracts and repository hygiene.

No files are staged and no Task 8 commit has been created. The candidate is
`PRECOMMIT_READY` pending the parent integration agent's authorization.
