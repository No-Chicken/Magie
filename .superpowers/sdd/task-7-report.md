# Task 7 report: unified Home wallpaper catalog and carousel

## Inputs and scope

Task 7 was implemented from the clean authoritative base
`00ad629febb1e18bfc9a8362fef3b741a7e54048`.

The change intentionally migrates the typed UI state ABI to version 11 and
the command ABI to version 7. It unifies Home and the Wallpaper management
app on one repository-backed previous/current/next carousel, separates the
catalog and BLE radio lifecycles, and moves the Rebind code modal to the
global top layer.

Task 8 was not entered. The page-manager ABI and the implementation files for
`lv_lib_pm`, `gesture_router`, `app_registry`, `lv_lib_sheet`, startup,
launcher, root navigation and bottom-edge gestures remain unchanged. The
generated `wallpaper_assets.c`, `wallpaper_assets.h` and `assets-lock.json`
also remain unchanged.

Frozen Task 1-6 transfer, Status, Storage Info, Rebind, Owner/journal,
authentication-loss, capacity, NVS and animation-safety contracts were kept.
In particular, transfer GATT suffixes `00..05`, Storage Info `06`, Rebind
`07`, the 32-byte Status values, the 28-byte Rebind request, and request-only
passkey generation were not changed.

## Implemented result

| Area | Result |
| --- | --- |
| Typed catalog ABI | `app_ui_wallpaper_item_t` now carries pointer-free `byte_length`; the authoritative state is a three-slot `previous/current/next` carousel with stable selected ID/index, total count, catalog revision, and typed transition acknowledgement. Zero/one/two-item degeneracy and three-or-more wrap are deterministic. |
| Separate lifecycles | Atomic nonzero `catalog_epoch` and `radio_epoch` replace the old shared UI session epoch. `CATALOG_REQUEST`, `RADIO_START`, and `RADIO_STOP` are explicit commands. Home mount sends only `CATALOG_REQUEST`; management explicitly owns `OPEN_APP -> RADIO_START` and `RADIO_STOP -> CLOSE_APP`. Radio stop does not invalidate catalog or playback state. |
| Repository and builtins | EEPaki remains builtin index 0 / stable ID `BASE+1`; the three existing Home images use stable IDs `BASE+2..4`. The repository remains LVGL-free and publishes stable asset keys. Hidden bits and item IDs are based on durable builtin identity, not visible position. Custom storage capacity remains dynamic under the existing eight-item repository contract. |
| Asset resolution | `wallpaper_asset_registry` maps the four stable builtin keys to four distinct LVGL descriptors. Product builtins compile unconditionally; the obsolete demo-wallpaper Kconfig switch was removed without editing generated assets. |
| Shared Home/management model | Home no longer owns `WALLPAPER_COUNT`, `s_wallpaper_idx`, or `wallpaper_at()`. Both presenters consume the same typed carousel and asset registry. Static custom items use the bounded RGB565 BSP path; animation starts only after an exact playback-permission sequence and authoritative selected acknowledgement. |
| Bounded surfaces and frames | Only previous/current/next are materialized. Management defers custom warm-up during the Home-to-app transition, so live uploaded RGB565 surfaces peak at three across both presenters. Animation generations, semantic acknowledgement, deferred-latest state, draw-complete frame-token release and failure cover behavior remain fenced. |
| Home lifecycle | A UI-owned composite page observer preserves registered-app activate/deactivate behavior and adds an exact Home `WILL_LEAVE` stop hook without changing `lv_lib_pm` or `app_registry`. Drawer motion, global Rebind visibility and leaving Home stop preview; restart waits for settled current state and matching permission. |
| Global Rebind modal | The single modal is created on `lv_layer_top()`, consumes only typed wallpaper state, validates six-digit/1-30 second values, captures foreground input, and posts only hold begin/release/cancel commands. It contains no BLE, storage, provider or repository access and remains visible outside the Wallpaper management page. |
| Catalog invalidation | Repository content/order/availability mutations advance a nonzero revision. Reserve eviction and factory reset latch invalidation in the worker and retry publication under result-queue backpressure. The business task invalidates prior request sequence before scheduling refresh, preventing an older queued catalog result from reviving removed entries. |

## RED to GREEN ledger

Every behavior change was driven by a focused failing test or a deterministic
review reproduction before the production fix.

| Gate | RED evidence/root cause | GREEN resolution and evidence |
| --- | --- | --- |
| Four builtins and registry | Repository exposed only EEPaki; Home indexed three unrelated descriptors locally, and the management cache mapped every builtin to EEPaki. | Repository tests now prove four stable IDs/keys and hidden-position independence. Registry/Home/management tests prove four distinct descriptors and unconditional declarations. |
| Typed carousel | State and worker still exposed a four-item page window and a shared session epoch. | ABI v11/v7 tests prove pointer-free values, byte length, three typed slots, wrap/degeneracy, stable selection, request sequence, separate epochs and stale-result rejection. |
| Home command ownership | Old Home behavior owned a local index and had no typed mount contract. | Home host tests prove mount emits only `CATALOG_REQUEST`, never `OPEN_APP` or `RADIO_START`, and that background state received before build still schedules custom loading on entry. |
| Authoritative selection | Home initially committed the visual swap before enqueue/ACK and could restart the old animation immediately after a slide. | Failed SELECT enqueue now rolls the visual target back. Successful transitions wait for typed authoritative current/transition ACK before preview restart. |
| Animation token retirement | Stop with both current and retired frames could strand the current token; only the initially-current image owned DRAW_POST/DELETE callbacks. | Both image objects own the callback, stop retires/releases both bounded tokens, and host tests complete draw/delete after swaps with no token or player leak. |
| Terminal animation failure | A stopped/failed decoder returned no frame forever while Home retained its timer, player and permission. | Home detects terminal stop, releases tokens/player, retains the valid cover and can recover on a later matching permission. |
| Management radio ownership | Preview request cleared the controller's radio-requested flag, so leaving after animation preview could skip `RADIO_STOP`. | Preview no longer mutates radio ownership; management lifecycle tests prove explicit start/stop ordering across leave/destroy. |
| True Home `WILL_LEAVE` | Calling the stop hook only from delayed destroy allowed animation to run through the page transition. | The composite observer invokes Home stop at the page manager's real `will_leave` point while forwarding existing registered-app lifecycle exactly once. |
| Global surface bound | Independent Home and management caches could briefly hold three custom surfaces each during transition. | Management warm-up defers while `lv_lib_pm_transition_active()`; transition tests model Home's three live surfaces and prove a global peak of three, with allocation/free balance `132/132`. |
| Commit selection retention | Commit completion requested the newly uploaded item, implicitly changing selection. | Commit refresh requests the current stable selected ID; catalog task tests prove uploads do not auto-select. |
| Reserve eviction invalidation | FIFO eviction could occur during reserve before staging opened, but abort/failure then produced no commit result and no catalog refresh. | Storage begin compares repository revision and latches reserve-eviction invalidation immediately; retry survives publication backpressure. |
| Radio/error separation | Radio clear paths erased the shared UI error and could hide catalog/playback failures. | Radio reducers preserve catalog/playback error results; focused task tests prove `RADIO_STOP` leaves catalog and playback permission intact. |
| Factory reset invalidation | Repository reset could leave the task publishing an old carousel or playback permission, especially if a later reset step failed. | Successful repository reset immediately latches a dominating factory invalidation, clears task carousel/playback state, and schedules a new catalog request after invalidation delivery. |
| Stale DELETE backpressure | Result-slot reservation was checked before currentness, so a stale DELETE could block later teardown when the result queue was busy. | Only a current DELETE reserves result slots; stale DELETE is consumed immediately. |
| Invalidation/result race | With the command queue full, factory invalidation followed by an already-queued old catalog result could repopulate a cleared custom item. | Invalidation zeros the latest request sequence before retry scheduling; the old result is rejected and the later successful request owns a new sequence. |
| Transfer-owner release | `RADIO_STOP` released the TRANSFER owner before worker-side staging close completed. | Business stop retains ownership until worker cleanup confirms staging closure; the host test asserts ownership remains held until the simulated worker release. |
| Unknown lifecycle owner | Lifecycle acquisition had lost its fail-closed check and could accept an invalid enum owner. | Acquisition now accepts only IDLE or TRANSFER predecessor states; an adversarial owner value `99` is rejected. |
| Static contract migrations | Architecture/porting gates still named `LOAD_PAGE`, required a single EEPaki Controller descriptor, and asserted radio start stopped playback. | Gates now require `LOAD_CAROUSEL`, registry-only descriptor resolution, four builtin mappings and radio/playback independence. Focused gates and their full suites pass. |
| Runtime lifecycle overflow | `esp_event_post()` success did not guarantee delivery through the full runtime/worker chain; queue-full paths could discard page, selection, playback teardown, or radio intent. Separate STOP/START slots also initially reversed newer intent. | A bounded runtime router now owns page/selection and separately ordered playback/radio lifecycle mailboxes. Monotonic stamps preserve all four STOP/START orderings; task-side pending start retries survive worker backpressure, and factory/STOP cancel stale pending playback. |
| Commit result backpressure | A successful durable upload could fill the result ring and lose `COMMIT_COMPLETE`, leaving resident catalogs stale indefinitely. | Content mutation is latched by repository revision and retried through the existing worker invalidation path; selection-preserving refresh is proved with a saturated result ring. |
| Home frame ownership and async stop | A retired animation token could be released by the wrong image's draw, and a real asynchronous player stop could outlive the only timer that reaped it. | Tokens carry their owning image and release only on that object's DRAW_POST/DELETE. A bounded retirement timer waits for worker finalization before destroying the player, and both swapped images own identical callbacks. |
| Home cover lifetime | Stopping preview left the LVGL image source pointing into the soon-to-be-destroyed player descriptor. | Stop restores the durable cached cover before token retirement/player destruction; host tests redraw after stop and prove the source remains valid. |
| Home SELECT reliable cancel | NEXT/PREV could activate the authoritative transition while target SELECT or its cancel was rejected by the zero-wait event queue; a local timeout rollback alone left the domain transition active. | Target-post failure, ACK timeout failure and timer-allocation failure enter a bounded typed-cancel outbox. `pending` and `waiting authoritative ACK` are distinct states; both gate new gestures/preview until a typed `transition_active=0` state arrives, including destroy/rebuild. |
| Home playback teardown outbox | A failed Home `PLAYBACK_STOP` post immediately discarded item/sequence, allowing worker `playback_active` to survive and block later uploads. | Home persists the exact STOP tuple and retries it on a bounded timer across destroy/rebuild. New playback requests are gated until STOP is delivered; after delivery preview resumes in STOP-before-REQUEST order. |
| Cross-presenter cache replacement | A disjoint three-item window could retain one stale presented surface and silently omit the third desired item. | Cache reconciliation repopulates after stale-presented release; host coverage replaces A/B/C with disjoint D/E/F and proves all three desired entries become usable while the global live-surface peak stays three. |

## Verification

The final candidate was verified without staging or committing it.

| Command/gate | Result |
| --- | --- |
| Focused repository, catalog task, transfer, Home, global modal, page lifecycle, app interaction and Rebind worker host targets | PASS |
| Fresh `run-tests.ps1 -Suite host` after moving the old host build cache aside | PASS, 2/2 scripts; all host C run targets built and executed |
| `run-tests.ps1 -Suite architecture` | PASS, 17/17 |
| `run-tests.ps1 -Suite porting` | PASS, 4/4 |
| `run-tests.ps1 -Suite bsp` | PASS, 4/4 |
| `run-tests.ps1 -Suite workflow` | PASS, 4/4 |
| Final fresh `run-tests.ps1 -Suite all` after moving the host build cache aside again | PASS, 31/31 (`EEBADGE_TESTS_OK suite=all count=31 failures=0`) |

The app interaction target reported `wallpaper_peak=3` and balanced
`wallpaper_alloc=132 wallpaper_free=132`. Home reported four registry entries,
typed carousel state, three surfaces and retired-token completion.

Pinned serial firmware builds used ESP-IDF `v5.5.4` at commit
`735507283d5b2f9fb363a1901172dbd9e847945d` with UTF-8 Python and console
output:

| Board | Clean build result | Image / partition |
| --- | --- | --- |
| `eebadge_v1` | PASS | `4,262,016` bytes (`0x410880`); SHA-256 `e8bc272ae7dbbeab457385e5448c3ecb36b1d8ec49d3c0ba67316dc87ba030e0`; 8 MiB app; `0x3ef780` (49%) free |
| `eebadge_s3` | PASS | `4,262,816` bytes (`0x410ba0`); SHA-256 `039a90661cd8731b69dad2d8856a614291b5f8d9a29465551e5733552da07837`; 8 MiB app; `0x3ef460` (49%) free |

Both clean builds were run serially from the same unchanged Task 7 working
tree at base commit `00ad629febb1e18bfc9a8362fef3b741a7e54048` after the final 31/31 suite.

Physical display/BLE tests: **NOT RUN**. No hardware was flashed or exercised,
so physical carousel rendering, radio interoperability and Rebind input remain
hardware-validation follow-ups rather than claimed results.

## Static scope audit

- Unmerged paths: 0.
- Conflict markers: 0.
- Staged files: 0.
- Task 8 forbidden implementation files changed: 0.
- Generated wallpaper asset/lock files changed: 0.
- Home legacy identifiers `WALLPAPER_COUNT`, `s_wallpaper_idx`, and
  `wallpaper_at`: 0.
- Home/global modal provider, service, storage or repository include leaks: 0.
- Home mount radio/open-app reachability: prohibited by host and architecture
  gates.

Final independent current-diff review results:

- UI/Home reviewer: **0 Critical / 0 Important** after verifying reliable
  SELECT cancel/ACK gating, playback STOP outbox ordering, retry-timer
  lifetime, frame ownership and cross-rebuild behavior.
- Domain/runtime reviewer: **0 Critical / 0 Important** after verifying
  bounded ordered lifecycle routing, worker-backpressure retries, factory
  cleanup, critical reserve and frozen Task 1-6 contracts.
