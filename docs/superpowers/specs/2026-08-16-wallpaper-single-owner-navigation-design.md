# Wallpaper Single-Owner Navigation Design

## Status and decision

This is the approved Phase 3 correction to the implementation at
`4ab6afe718c5e0daff775f04efd73e5fd56ed6df`. The user selected architecture
option A after the second physical swipe still locked the carousel. This
document supersedes only the horizontal navigation transaction described by
`2026-08-15-launcher-root-single-wallpaper-design.md`; all other accepted
Launcher, Wallpaper, Settings, delete, native-image, and lifecycle behavior in
that design remains current.

Three successive timing fixes proved that the present navigation is not one
state machine. View, Runtime, and Task each infer whether a move is previewed,
accepted, selected, or cancellable. In the physical failure, Task had accepted
selection of item 101 while its catalog projection was still outstanding, and
a second `PRESSED` caused View to post selection of item 100 as a rollback.
Task correctly rejected that obsolete rollback, leaving Runtime permanently in
`CANCEL_POSTED`.

The correction removes that ownership split:

- Task is the sole authority for committed Wallpaper selection.
- Controller is the sole UI-side serializer of navigation intents and the only
  UI component allowed to post a committed navigation command.
- View owns only pointer tracking, native-image preview positions, and local
  settle animations. It cannot accept, cancel, or roll back business
  navigation.
- Runtime owns image/cache/player/frame resources and read-only neighbor
  resolution. It has no navigation transaction phase and posts no navigation
  command.
- A catalog result projects the committed selection into the current,
  previous, and next slots. It never authorizes View or Runtime to reverse a
  committed selection.

## Goals

- Every release that crosses the 80-pixel horizontal threshold has exactly one
  observable outcome: submitted, queued, or explicitly rejected. No gesture is
  silently lost.
- Starting another contact before the prior 220 ms animation, Task admission,
  or catalog result completes cannot generate a rollback command or fence later
  gestures permanently.
- Rapid same-direction and alternating gestures work with 2, 3, and 4-or-more
  item catalogs.
- Every admitted Task commit reaches a terminal projected or degraded state.
  UI-only queue entries also terminate by submission, explicit rejection,
  expiry, preemption, or visit teardown.
- The correction preserves the accepted Launcher-root, one-Wallpaper-page,
  global Settings, non-top delete, native `lv_image`, and Back behavior.

## Non-goals and preserved behavior

The following are not redesigned:

- Launcher remains the startup and only resident root. Wallpaper remains one
  ordinary page opened from Launcher. Back returns to Launcher with its
  selection preserved.
- The existing global top-edge Settings Sheet remains the sole brightness,
  volume, battery, Bluetooth, and power UI on Launcher and every app.
- A non-top downward Wallpaper gesture retains the existing 12-pixel axis lock
  and 72-pixel delete reveal. Exact diagonal equality remains horizontal-first.
- The Wallpaper page retains the three-entry paced cache, native
  `lv_image_create()` / `lv_image_set_src()` presentation, source-clear-before-
  release rule, and draw/delete/timeout frame retirement.
- BLE formats, repository/storage policy, rebind protocol, partition layout,
  board profiles, Launcher visuals, and unrelated apps are unchanged.
- This design does not restore Home, a Wallpaper root, a second Wallpaper page,
  an RGB565 submission compositor, or a second cache/surface/player.

## Ownership model

### Task: authoritative committed navigation

`task_wallpaper` owns the committed item identity and visible index. It admits
one navigation command at a time, records the admitted command sequence, and
publishes an immediate typed result before waiting for the worker catalog. On
admission it updates the Task's committed item identity atomically; the old
three-slot carousel remains a projection until the worker publishes the new
neighborhood.

Task alone may change the committed identity. View interruption, animation
completion, Settings, modal preemption, cache failure, and catalog timing do
not change it. If neighborhood projection fails after bounded retries, the
committed identity remains the admitted target and Task publishes a degraded
terminal result. A later catalog request or a fresh visit projects that same
committed target; no old-item select is synthesized.

### Controller: UI serializer

`wallpaper_controller` owns one visit-scoped navigation serializer:

- at most one posted command awaiting Task admission or projection;
- a fixed FIFO of at most 32 unposted directional intents;
- monotonic command identities and timer identities;
- the presentation anchor used while Task's three-slot projection lags;
- command-post retry, admission deadline, queue deadline, and explicit
  rejection feedback.

Controller never directly mutates Task state. It submits the first resolvable
intent, observes the typed Task result, and drains the next FIFO entry only
after the preceding command reaches a terminal projection. A queued entry is
resolved relative to that terminal projection, not relative to the stale
catalog that existed when the finger was released.

### Runtime: resources and pure lookup

`wallpaper_runtime` retains accepted state sequence fencing, the three-entry
image cache, paced materialization, native surface binding, fallback cover,
animation player, preview polling, borrowed frame tokens, and retirement
timers. It no longer owns `MOVE_PENDING`, `ACKNOWLEDGED`, `SELECT_POSTED`,
`CANCEL_PENDING`, or `CANCEL_POSTED`.

Runtime exposes pure lookup operations for the Controller:

- resolve the ready descriptor and identity at a visible index;
- resolve a ready previous/next neighbor from a projected anchor;
- report loading, failed, fallback, and obscured conditions.

Those operations perform no post and create no transaction. Runtime may defer
cache reconciliation while View holds an interaction, as it does today, so an
LVGL image never observes released descriptor storage. The typed navigation
result itself is still observed immediately by Controller; only descriptor
reconciliation is deferred until the View reports its local interaction
complete.

Runtime fallback is visual only. The current fallback path that posts
`APP_UI_CMD_WALLPAPER_SELECT` is removed. A failed custom image may retain the
last durable cover and report a local error, but it cannot change Task
selection.

### View: local preview and animation

`wallpaper_view` owns gesture origin, axis lock, drag distance, two native image
positions, 220 ms settle animations, and animation generation fences. A
horizontal press asks Controller only for a read-only preview. Crossing the
direction lock does not post a business command.

On release:

- below 80 pixels, unsupported direction, unavailable neighbor, cancellation,
  or lost input settles locally to the current image and emits no navigation
  command;
- at or above 80 pixels in the locked direction, View reports one commit intent
  to Controller and locally settles according to Controller's submitted,
  queued, or rejected result;
- if a preceding commit makes the requested 4-or-more-item neighbor
  temporarily unresolvable, Controller returns `QUEUED_DEFERRED`; View gives
  immediate elastic drag feedback, recenters the stable cover on release, and
  later runs the native 220 ms slide when that FIFO entry reaches the head and
  its target descriptor becomes ready;
- interrupting a committed settle promotes the shown neighbor to View's stable
  local cover before the new press proceeds; it does not invoke a cancel
  callback;
- an old animation completion callback is rejected by its settle generation
  and cannot finish a newer interaction.

View no longer receives or stores `transition_active`, `target_selected`, or a
business acknowledgement timer. It has no `transition_cancel` callback and no
code path that posts the old item.

## Typed command and state contract

The event ABI is deliberately migrated rather than overloading the obsolete
three-command protocol.

### Command

Add one command and remove the three old navigation commands after consumers
are migrated:

```c
APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT
```

Its payload is exact and pointer-free:

```c
typedef struct {
    uint32_t source_item_id;
    uint32_t target_item_id;
    uint32_t source_catalog_revision;
    uint16_t source_visible_index;
    uint16_t target_visible_index;
    int8_t direction;          /* exactly -1 or +1 */
    uint8_t reserved[3];       /* exactly zero */
} app_ui_wallpaper_navigation_command_t;
```

The command union member is named `wallpaper_navigation`. The type has
`sizeof(app_ui_wallpaper_navigation_command_t) == 20U`; an ABI test asserts
that size, every field offset, and zero reserved bytes on both host and ESP32.

`app_ui_command_t.sequence` is the nonzero Controller request identity. It is
monotonic with wrap-safe comparisons and is reused unchanged only for a retry
of the same byte-identical command. `source_*` identifies the projected state
against which the target was resolved. Task rejects a command if the revision,
source identity/index, direction, modulo-adjacent target index, or target slot
does not match its current terminal projection.

The app command ABI version increments once. The command router sends the new
command through the existing Wallpaper selection-overwrite lane; Controller
has only one posted command, so overwrite can replace only a byte-identical
retry. The normal queue never carries a second navigation commit concurrently.

### Navigation result in Wallpaper state

The Wallpaper state ABI gains this pointer-free member and increments once:

```c
typedef enum {
    APP_UI_WALLPAPER_NAV_NONE = 0,
    APP_UI_WALLPAPER_NAV_ACCEPTED,
    APP_UI_WALLPAPER_NAV_APPLIED,
    APP_UI_WALLPAPER_NAV_REJECTED,
    APP_UI_WALLPAPER_NAV_DEGRADED,
} app_ui_wallpaper_navigation_result_t;

typedef struct {
    uint32_t request_sequence;
    uint32_t committed_item_id;
    uint32_t source_catalog_revision;
    uint16_t committed_visible_index;
    int8_t direction;
    uint8_t projecting;
    uint8_t result;
    uint8_t reserved;          /* exactly zero */
} app_ui_wallpaper_navigation_state_t;
```

`app_ui_wallpaper_state_t` contains this value as `navigation`. The stored
`result` is the validated `uint8_t` representation of the enum, and
`sizeof(app_ui_wallpaper_navigation_state_t) == 20U`; ABI tests assert its size,
field offsets, legal enum range, `projecting` in `{0,1}`, and zero reserved
byte.

The state has these semantics:

| Result | `projecting` | Meaning |
| --- | ---: | --- |
| `NONE` | 0 | No navigation command has been handled since initialization. |
| `ACCEPTED` | 1 | Task committed the target identity and is loading its neighborhood. |
| `APPLIED` | 0 | The carousel projection is valid and its current slot equals the committed identity/index. |
| `REJECTED` | 0 | The named request was not committed; the prior committed identity remains authoritative. |
| `DEGRADED` | 0 | The target remains committed, but bounded neighborhood projection failed. |

Every handled navigation command dirties Task state, including rejection and
an idempotent duplicate. A duplicate with the same request sequence and exact
payload republishes the prior result and never enqueues a second worker load.
A duplicate sequence with different payload is rejected as invalid and cannot
replace the recorded command.

The existing carousel becomes projection-only. Its current slot always equals
the committed identity when `result == APPLIED`; while `ACCEPTED`, it may still
show the preceding three-slot projection. `transition_active`,
`transition_target_*`, and `transition_direction` are removed from the
carousel ABI. A worker catalog result is always terminal and contains a stable
current/previous/next projection; it never describes an intermediate move.

## Task admission and projection

Task admits a commit only when all of the following are true:

- Wallpaper's catalog is open and contains at least two visible items;
- no navigation is currently projecting;
- delete state is `CLOSED`, delete refresh is not pending, and the IO owner is
  not DELETE or LIFECYCLE;
- command version, size, reserved bytes, nonzero sequence, direction, source,
  revision, modulo-adjacent target index, and target identity are valid;
- one `LOAD_CAROUSEL` worker-command slot can be reserved before state changes.

Admission is atomic: Task records the command, committed target, and
`ACCEPTED/projecting=1`, stores the target in its atomic selected identity,
enqueues `LOAD_CAROUSEL` for that target, and marks state dirty. If any check or
reservation fails, Task leaves selection unchanged and publishes
`REJECTED/projecting=0` for that request.

The catalog worker request carries the navigation request sequence as well as
the catalog epoch and requested target. Task accepts only the current epoch,
current request identity, and latest load attempt. A valid final must select
the committed target and provide a valid 2/3/4+ neighborhood. Task then replaces
the projection and publishes `APPLIED/projecting=0`.

For a projection that produces no result, Task uses an explicit bounded
watchdog:

- `TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS == 1500U`;
- at most three `LOAD_CAROUSEL` attempts for the same navigation request;
- each retry receives a new worker request sequence, making older finals stale;
- after the third 1500 ms interval, Task publishes
  `DEGRADED/projecting=0`, retains the committed target identity, and stops
  retrying in that visit.

A later explicit catalog request, catalog invalidation, or fresh Wallpaper
entry requests the neighborhood around the committed target. Success converts
the degraded state to `APPLIED`; failure retains the durable cover and
`DEGRADED`. Task never restores the source identity merely because projection
failed.

## Controller queue and deadline semantics

### Capacity and ordering

The Controller has one in-flight slot and exactly 32 FIFO queue slots:

```text
WALLPAPER_NAVIGATION_QUEUE_CAPACITY == 32U
maximum outstanding user intents = 1 posted + 32 unposted
```

The first resolvable intent is posted immediately. A second rapid release is
queued. A third rapid release is appended behind it with the same FIFO rule;
this is the explicit third-intent policy. The same rule admits releases 4
through 33, counting the one in-flight request. A 34th release while all 32
queue entries plus the in-flight request are occupied is rejected
synchronously: Controller returns `REJECTED_FULL`, View does not mark that
gesture committed, and the native preview bounces to its stable cover without
emitting a Task command. No latest-wins replacement, direction coalescing,
oldest-drop, or silent rejection is permitted. The queue records are fixed-size
and pointer-free; at no more than 32 bytes each, the complete FIFO occupies at
most 1024 bytes of visit-scoped memory.

Same-direction and reverse-direction intents use the same FIFO. Directions are
never algebraically cancelled. After an in-flight projection applies,
Controller resolves the queue head against the new committed projection:

- same direction advances one more modulo item;
- reverse direction returns one modulo item in the opposite direction;
- with two items, both directions may name the same neighbor but retain their
  gesture direction for native animation;
- with three items, the projected triple resolves either direction;
- with four or more items, an unresolved two-ahead target waits for the first
  projection rather than guessing from the old triple.

Each queued record contains direction, local gesture identity, visit token,
release timestamp, and the presentation anchor identity at release. It does
not contain a guessed target. Target identity/revision/index are filled only
when that entry reaches the head and the current authoritative projection can
resolve it.

Controller's preview reply is one of `READY`, `DEFERRED`, or `REJECTED`.
`DEFERRED` is valid only while an earlier submitted/queued commit is still
awaiting projection and the requested neighbor lies outside the current
three-slot projection. View caps the current image's elastic movement at 40
pixels, binds no fabricated image, and may enqueue the direction at a qualifying
release. Once the entry becomes the resolvable head, Controller obtains a real
READY descriptor and asks View to present that queued commit with the ordinary
native 220 ms slide. Controller does not drain the next FIFO entry until both
the Task result is `APPLIED` and this presentation settle completes. An absent
neighbor with no earlier commit, or a cache entry in FAILED state, is
`REJECTED`, not `DEFERRED`.

### Posting and deadlines

All timers carry both an immutable monotonic timer identity and the full
64-bit visit token. Timer identities never wrap or reuse; exhaustion rejects
new local intents for that visit.

- A failed `app_ui_command_post()` is retried after exactly 20 ms, with at most
  three total post attempts. Exhaustion explicitly rejects that head and then
  rejects the remaining queue, because their source projection may no longer
  match the user's visible anchor.
- After a successful post, Controller waits exactly 500 ms for a matching
  `ACCEPTED`, `APPLIED`, `REJECTED`, or `DEGRADED` result. The 500 ms timer is
  an admission-observation deadline, not a MOVE or visual acknowledgement
  fence. On expiry it clears unposted queue entries, marks the posted request
  transport-uncertain, and posts one ordinary state/catalog request. A late
  matching Task result is still authoritative and is applied; no old-item
  command is generated.
- Each unposted queue entry expires 10000 ms after its release. Expiry removes
  it with explicit local rejection. It was never a Task commit and therefore
  cannot alter committed selection.
- Once Task publishes `ACCEPTED`, Controller cancels the 500 ms admission
  timer and relies on Task's bounded projection watchdog. It keeps the queued
  intents but does not drain them until `APPLIED`, `REJECTED`, or `DEGRADED`.
- `APPLIED` advances the presentation anchor and drains the FIFO.
  `REJECTED` restores the Task-projected stable cover and rejects queued
  entries derived from the rejected anchor. `DEGRADED` keeps the committed
  target cover when available and rejects the queue because the next
  neighborhood cannot be proven.

This replaces the old 500 ms behavior completely. The constants
`WALLPAPER_RUNTIME_ACK_TIMEOUT_MS` and `WALLPAPER_VIEW_ACK_TIMEOUT_MS`, the
Runtime MOVE expiry, and the View ACK timer are deleted. No timer changes a
business selection or posts a cancellation.

## Gesture and visual flow

### Ordinary successful swipe

1. Non-top `PRESSED` reserves Wallpaper-local ownership.
2. At the shared 12-pixel horizontal lock, View asks Controller for a pure
   neighbor preview. Controller reads Runtime cache state; no command is sent.
3. View binds the ready native neighbor image and follows the finger.
4. A release below 80 pixels settles locally to the current image.
5. A release at or above 80 pixels reports direction and preview identity to
   Controller once.
6. Controller returns submitted-ready, queued-ready, queued-deferred, or
   rejected synchronously for visual treatment. Ready releases use the native
   commit settle. Deferred releases recenter after elastic feedback and retain
   a FIFO direction for later native presentation. Rejection settles back and
   is never shown as committed.
7. Task publishes `ACCEPTED` immediately after admission, and later publishes
   `APPLIED` with the refreshed neighborhood.
8. Controller advances its anchor and submits the next resolvable FIFO entry.

### Press during a preceding settle

A new `PRESSED` invalidates the old animation generation. If the preceding
release crossed the commit threshold and Controller returned submitted or
queued, View promotes the shown neighbor to its stable local cover and ends
only the old visual interaction. If Task's final projection has already been
deferred, Controller applies it before resolving the new preview. If no final
exists, Controller records the next direction in its FIFO. Neither case posts
the old item or changes Task's admitted request.

### Direction reversal inside one press

Before release, reversal remains a local preview decision. View clears the old
neighbor binding and requests the neighbor for the new locked direction. Only
the direction and identity present at the single qualifying release can become
a Controller intent. There is no business cancellation because no business
command exists before release.

## Interaction with Settings, modal, delete, and lifecycle

### Global Settings

Top-edge Settings arbitration is unchanged. When Settings obscures Wallpaper:

- View cancels the current uncommitted drag and freezes or promotes any already
  committed local settle without a rollback callback;
- Controller explicitly rejects and clears all unposted queue entries;
- a Task-accepted in-flight commit remains authoritative and may finish in the
  background;
- Runtime pauses animation presentation while retaining the stable native
  cover and descriptor lifetime;
- closing Settings renders the latest Task result on the same page and does not
  push, pop, build, destroy, activate, or deactivate it.

### Rebind modal

Rebind modal preparation follows the same navigation rule as Settings. It
clears local drag and unposted intents, but never cancels an accepted Task
commit. The old MOVE-cancel branch, retry timer, runtime phase inspection, and
`CANCEL_POSTED` barrier disappear from modal settlement. The existing typed
DELETE_CLOSE settlement remains: modal construction still waits for local
delete visuals to clear and for a strictly newer authoritative `CLOSED` state.

A modal allocation failure releases capture and leaves the latest committed
cover interactive. It does not replay the preempted press or restore a prior
selection.

### Non-top delete

Delete admission is mutually exclusive with navigation serialization:

- View cannot begin delete while a navigation command is projecting or the
  Controller queue is nonempty;
- Controller cannot submit or queue navigation while delete is revealed,
  armed, pending, closing, or held by the delete IO owner;
- a queued-but-unposted navigation intent is explicitly rejected before a
  delete reveal can be admitted;
- Task rejects navigation unless delete is fully `CLOSED` and delete refresh is
  idle.

The existing reveal/arm/delete/close protocol and 72-pixel visual behavior are
otherwise unchanged.

### Cache and fallback failures

If the preview neighbor is not READY and no prior commit can legitimately make
it a deferred two-ahead target, View performs a resisted local drag and
Controller rejects release without posting. A temporarily unresolved neighbor
behind an earlier commit uses `QUEUED_DEFERRED` as defined above. If a
descriptor fails after Task accepts its target, Runtime retains the previous
durable cover, Controller continues to follow Task navigation state, and the
page reports the local image error. The failure cannot synthesize a different
target.

If projection applies but the queue head's next target is not materialized,
the head remains queued until cache READY or its 10000 ms deadline. Cache FAILED
or deadline expiry explicitly rejects that queued entry and all later entries
derived from it.

### Leave, Back, destroy, and re-entry

Back and leave use the current page-manager behavior and return to Launcher.
Teardown order is:

1. stop new input and invalidate View animation generations;
2. reject and clear unposted navigation entries and cancel Controller timers;
3. retain no UI cancel for a Task-accepted commit;
4. clear Runtime observers, stop preview, obscure/detach Runtime;
5. clear native image sources and destroy View;
6. deinitialize Runtime cache/player/frame ownership;
7. post existing terminal radio/close commands as today.

Late Controller timers require the old visit token and are inert. Late Task or
worker results remain sequence/epoch fenced in Task. A fresh entry allocates a
new visit token, posts one catalog request around Task's committed identity,
and accepts only state newer than the prior visit floor. No queued direction,
presentation anchor, animation callback, or admission timer crosses visits.

## Failure convergence invariants

- No View or Runtime path can post a navigation command.
- No production navigation command can name an old item as cancellation.
- Task has at most one projecting navigation request.
- Controller has at most one posted request and 32 unposted intents.
- Every handled request sequence produces exactly one current result; retries
  are idempotent and do not enqueue duplicate worker work.
- `APPLIED` implies carousel current identity/index equals Task committed
  identity/index.
- `DEGRADED` retains the admitted target as committed and has no live projection
  retry timer.
- Queue expiry, Settings, rebind, delete, leave, build failure, catalog
  unavailable, cache failure, and post exhaustion leave no live queue timer or
  stale callback capable of submitting a later visit's command.
- An equal duplicate state may refresh presentation but cannot drain the same
  FIFO head twice. A stale state cannot change command ownership, anchor,
  cache, or View.
- Sequence comparisons are wrap-safe; zero is never a request or timer
  identity.

## Verification model

### Production-coupled two-contact ordering

The regression must use real `task_wallpaper`, domain state, command router,
Controller, Runtime, View, Surface, and LVGL fakes. For two contacts it explores
every topological ordering allowed by these constraints:

- first release precedes first Task admission;
- Task admission precedes its catalog final;
- each 220 ms animation completion may occur before or after admission/final;
- second press/release may occur before admission, between admission and final,
  or after final;
- equal duplicate and stale state deliveries may occur at every state boundary;
- an interrupted animation's captured completion callback may fire late.

Every trace proves zero old-item navigation posts, at most one command identity
per release, no stale callback mutation, eventual Task terminal state, and a
Controller queue that is empty or contains only explicitly unposted entries.

### Catalog-size matrix

Run the same model for:

- 2 items, where previous and next identities are equal but directions remain
  distinct;
- 3 items, where the entire ring is represented by the three slots;
- 4 items and at least one larger catalog, where a same-direction queued target
  is intentionally unresolved until the preceding final projection.

For each size run both of these 20-release scenarios:

- 20 same-direction swipes;
- 20 alternating NEXT/PREV swipes.

The worker cadence varies so finals occur after one, two, three, and 20
releases, exercising immediate submission, the first queue slot, the explicit
third-intent FIFO rule, and a long queue. All 20 releases must be admitted
without backpressure. Each accepted Task command must appear once in the
terminal applied order; each UI intent must be either applied or explicitly
rejected. Final selection must equal the modulo model, Task must not be
projecting, Controller must have no in-flight/queued intent, Runtime must have
no navigation phase, and View must be centered and interactive.

Hold the worker result beyond 33 outstanding releases in a separate overflow
case. Releases 1 through 33 preserve FIFO order. Release 34 must return
`REJECTED_FULL`, must not be shown as committed, and must emit no Task command.
Repeat with same and alternating directions. After results resume, all 33
admitted intents must apply in order.

### Deadline and failure matrix

Tests cover:

- command post succeeds immediately, succeeds on attempts 2/3, and exhausts;
- 499/500 ms Task admission observation;
- queue READY before 9999 ms and expiry at 10000 ms;
- projection result before 1499 ms, retry at 1500 ms, success on attempts 2/3,
  and degraded completion after attempt 3;
- late older worker finals, equal duplicate Task commands, duplicate/equal
  states, stale states, sequence wrap, timer identity reuse attempts, and an
  old-visit callback replayed against a new visit;
- cache loading/failure, visual fallback, catalog invalidation, delete pending,
  Settings open/close, rebind preemption/allocation failure, Back during every
  phase, partial build, repeated leave/destroy, and fresh re-entry.

The existing seven focused host targets, full host suite, both active Launcher/
Wallpaper architecture gates, V1 and S3 clean builds/manifests, matching V1
flash/verify/boot, and physical rapid-swipe acceptance remain mandatory. The
physical test performs at least 20 rapid same-direction and 20 alternating
swipes, including starting the second contact before the first settle ends.

## Protocol removal and migration boundary

The final production and active tests contain none of these navigation tokens:

```text
APP_UI_CMD_WALLPAPER_NEXT_PAGE
APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE
APP_UI_CMD_WALLPAPER_SELECT
WALLPAPER_TRANSACTION_MOVE_PENDING
WALLPAPER_TRANSACTION_ACKNOWLEDGED
WALLPAPER_TRANSACTION_SELECT_POSTED
WALLPAPER_TRANSACTION_CANCEL_PENDING
WALLPAPER_TRANSACTION_CANCEL_POSTED
wallpaper_runtime_move
wallpaper_runtime_transition
transition_complete
transition_cancel
target_selected
```

The removal boundary includes `ui_command.h`, `ui_state.h`, command validation
and routing, `task_wallpaper`, Wallpaper domain state, Controller, Runtime,
View, host fakes, simulator semantic entries, value/layout assertions, and
architecture gates. Frozen historical specs, plans, and evidence may retain
the names as history.

Playback request/stop, catalog request, radio start/stop, delete, hold, open,
and close commands remain typed and unchanged except for the single ABI version
bump required by the new navigation structs.

## Green migration sequence

Implementation is split so every task ends with a compiling, green tree and an
independent specification and quality review:

1. **Add the new ABI and model tests.** Add the navigation command/state,
   exact layout/value tests, pure Task/domain admission model, and command-router
   lane while leaving old callers temporarily available. No production caller
   emits the new command yet.
2. **Make Task authoritative.** Implement idempotent admission, committed
   identity, worker projection sequence, 1500 ms/three-attempt watchdog,
   APPLIED/REJECTED/DEGRADED results, and projection-only carousel. Retain the
   old handler only as a test-covered compatibility adapter; new Task tests use
   only the new command.
3. **Add Controller serialization.** Implement the one-plus-32 FIFO, post and
   admission timers, presentation anchor, state-result handling, Settings/
   modal/delete/lifecycle clearing, and production-coupled model. At this
   boundary Controller may adapt its old View callbacks to the serializer, but
   only Controller emits the new commit command.
4. **Make View and Runtime local-only.** Replace Runtime move/transition with
   pure neighbor lookup, remove fallback selection posts and navigation phases,
   replace View transition/ACK callbacks with preview/commit-result callbacks,
   and remove every old-item rollback path and 500 ms MOVE/ACK timer.
5. **Delete compatibility and reverse contracts.** Remove old command values,
   carousel transition fields, Task/domain adapter, runtime phase fields, test
   fixtures, simulator entries, and active architecture allowances. Run the
   repository-wide retired-token audit outside frozen documents.
6. **Fresh verification and hardware acceptance.** Run fresh host and
   architecture suites, serial V1/S3 clean builds and manifest validation,
   matching COM4 V1 flash/verify/boot without erasing storage, then the physical
   20-swipe matrix. A hardware failure reopens diagnosis and cannot be reported
   as pass.

No task combines protocol deletion with an unreviewed simultaneous caller
rewrite. Temporary compatibility exists only across the named task boundary,
is absent from firmware navigation after Task 3, and is deleted in Task 5.

## Acceptance criteria

The correction is complete only when all of these are true:

- Launcher boots as resident root; Wallpaper is one Launcher-opened page; Back
  preserves Launcher selection.
- Global top-down Settings and non-top Wallpaper delete retain their accepted
  behavior on all apps.
- Wallpaper still renders through native LVGL images and retains exact source/
  frame lifetime guarantees.
- A second rapid swipe before the first animation or catalog final is accepted
  or explicitly queued and never posts a rollback.
- The 2/3/4+ item, 20 same-direction, 20 alternating, third-intent, long-queue,
  and 34th-intent overflow matrices pass with no silent loss.
- Settings, rebind, delete, cache failure, fallback, leave, and re-entry all
  converge with no live navigation timer, queue leak, descriptor misuse, or
  cross-visit command.
- Active production/tests contain none of the obsolete MOVE/SELECT/CANCEL
  protocol or Runtime transaction phases.
- Full verification, both clean board builds, matching flash verification,
  clean boot, and physical rapid-swipe acceptance pass at the exact reviewed
  commit.
