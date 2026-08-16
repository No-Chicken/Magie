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

- exactly one active user-intent head spanning post/admission/projection/
  presentation/uncertainty, independent of transport occupancy;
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

## Exact Controller, Runtime, and View interfaces

The implementation uses these public types and signatures; compatible naming
aliases are not left to implementation discretion.

```c
typedef enum {
    WALLPAPER_RUNTIME_NEIGHBOR_READY = 0,
    WALLPAPER_RUNTIME_NEIGHBOR_LOADING,
    WALLPAPER_RUNTIME_NEIGHBOR_FAILED,
    WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE,
} wallpaper_runtime_neighbor_result_t;

typedef struct {
    const lv_image_dsc_t *descriptor;
    uint32_t item_id;
    uint32_t catalog_revision;
    uint32_t cache_generation;
    uint16_t visible_index;
    int8_t direction;
    uint8_t reserved;
} wallpaper_runtime_neighbor_t;

wallpaper_runtime_neighbor_result_t wallpaper_runtime_resolve_neighbor(
    const wallpaper_runtime_t *runtime,
    uint32_t anchor_item_id, uint16_t anchor_visible_index,
    int8_t direction, wallpaper_runtime_neighbor_t *neighbor);

wallpaper_runtime_neighbor_result_t wallpaper_runtime_resolve_item(
    const wallpaper_runtime_t *runtime, uint32_t item_id,
    wallpaper_runtime_neighbor_t *item);
```

Both Runtime functions are pure: they do not post, allocate, start timers,
change cache state, or mutate a transaction. READY guarantees a non-NULL
descriptor owned by Runtime until the current View interaction completes or
Controller explicitly releases the presentation. LOADING and FAILED refer to
an identified cache entry; UNAVAILABLE means the requested index is outside the
current three-slot projection.

```c
typedef enum {
    WALLPAPER_NAV_PREVIEW_READY = 0,
    WALLPAPER_NAV_PREVIEW_DEFERRED,
    WALLPAPER_NAV_PREVIEW_REJECTED,
} wallpaper_navigation_preview_result_t;

typedef struct {
    wallpaper_navigation_preview_result_t result;
    wallpaper_runtime_neighbor_t neighbor;
    uint64_t session_epoch;
    uint32_t selection_generation;
} wallpaper_navigation_preview_t;

typedef enum {
    WALLPAPER_NAV_RELEASE_SUBMITTED_READY = 0,
    WALLPAPER_NAV_RELEASE_QUEUED_READY,
    WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED,
    WALLPAPER_NAV_RELEASE_REJECTED_FULL,
    WALLPAPER_NAV_RELEASE_REJECTED_BLOCKED,
    WALLPAPER_NAV_RELEASE_REJECTED_STALE,
} wallpaper_navigation_release_result_t;

typedef enum {
    WALLPAPER_NAV_PRESENTATION_COMPLETED = 0,
    WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED,
    WALLPAPER_NAV_PRESENTATION_ALLOCATION_FAILED,
    WALLPAPER_NAV_PRESENTATION_PREEMPTED,
    WALLPAPER_NAV_PRESENTATION_TIMEOUT_RECOVERED,
} wallpaper_navigation_presentation_result_t;

typedef enum {
    WALLPAPER_NAV_PREEMPT_SETTINGS = 0,
    WALLPAPER_NAV_PREEMPT_REBIND_MODAL,
    WALLPAPER_NAV_PREEMPT_DELETE,
    WALLPAPER_NAV_PREEMPT_LEAVE,
} wallpaper_navigation_preempt_reason_t;

typedef struct {
    uint64_t session_epoch;
    uint32_t gesture_id;
    uint32_t presentation_generation;
    wallpaper_runtime_neighbor_t target;
} wallpaper_view_navigation_presentation_t;

typedef struct {
    wallpaper_navigation_preview_result_t (*navigation_preview)(
        uint32_t gesture_id, int8_t direction,
        wallpaper_navigation_preview_t *preview, void *context);
    wallpaper_navigation_release_result_t (*navigation_release)(
        uint32_t gesture_id, int8_t direction,
        const wallpaper_navigation_preview_t *preview,
        uint32_t presentation_generation, uint64_t release_ms,
        void *context);
    void (*navigation_presentation_terminal)(
        uint64_t session_epoch, uint32_t gesture_id,
        uint32_t presentation_generation,
        wallpaper_navigation_presentation_result_t result,
        void *context);
    bool (*delete_reveal)(void *context);
    void (*delete_tap)(void *context);
    bool (*delete_close)(void *context);
    void (*hold_begin)(void *context);
    void (*hold_release)(void *context);
    void (*hold_cancel)(void *context);
    bool (*preview_request)(uint32_t item_id, void *context);
    void (*preview_close)(void *context);
    void (*interaction_complete)(void *context);
    void *context;
} wallpaper_view_callbacks_t;

bool wallpaper_view_present_queued(
    const wallpaper_view_navigation_presentation_t *presentation);
wallpaper_navigation_presentation_result_t
wallpaper_view_cancel_navigation_presentation(
    wallpaper_navigation_preempt_reason_t reason);

void wallpaper_controller_preempt_navigation(
    wallpaper_navigation_preempt_reason_t reason);
bool wallpaper_controller_prepare_modal_preemption(void);
void wallpaper_controller_navigation_tick(uint64_t now_ms);
```

View allocates a nonzero wrap-safe `gesture_id` on each horizontal axis lock and
a nonzero wrap-safe `presentation_generation` before each qualifying release;
zero is skipped. Only a qualifying release calls `navigation_release` once.
Controller returns the queue outcome synchronously before View chooses commit
animation, elastic recenter, or rejection. The `session_epoch` returned in the
preview is carried unchanged into every presentation callback.
`wallpaper_view_present_queued()` is Controller-to-View and returns false on
synchronous construction/start failure. Normal completion uses
`navigation_presentation_terminal`; cancellation returns a synchronous terminal
result and invalidates the async generation, so exactly one path is accepted.

`wallpaper_controller_preempt_navigation()` rejects all unposted FIFO entries,
cancels an uncommitted local preview, and terminalizes any active View settle
through the View cancellation API. If the head is ADMISSION or PROJECTION, that
presentation result is retained until the Task result; preemption never cancels
ADMISSION, PROJECTION, or UNCERTAIN Task work. The modal prepare function calls navigation preemption first, then
uses the existing DELETE_CLOSE barrier; its Boolean readiness depends only on
View/delete settlement, not on completion of an irrevocable Task projection.
Settings calls the same preemption with SETTINGS before obscuring Runtime.
Delete calls it with DELETE before reveal admission and may proceed only when
the active head is IDLE and the FIFO is empty; ADMISSION, PROJECTION,
PRESENTATION, and UNCERTAIN all block delete.

## Typed command and state contract

The event ABI is deliberately migrated rather than overloading the obsolete
three-command protocol.

### Commands and durable routing

Add four Wallpaper navigation commands and remove the three old navigation
commands after all consumers are migrated:

```c
APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN
APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END
APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT
APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS
```

The dedicated lane is a public `app_events` boundary, not a UI dependency on
`app/tasks`. Add these exact declarations to
`esp32/components/app_events/include/app_events.h` and implement them in
`esp32/components/app_events/app_events.c`:

```c
#define APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY 8U

esp_err_t app_wallpaper_navigation_enqueue(
    const app_ui_command_t *command);
esp_err_t app_wallpaper_navigation_take(
    app_ui_command_t *command, uint32_t ticks_to_wait);
```

`app_events.c` owns one static eight-slot FreeRTOS queue, creates it in
`app_events_init()`, and deletes it in `app_events_deinit()`. Enqueue validates
that the command is exactly BEGIN/COMMIT/STATUS/END. It returns ESP_OK only after
`xQueueSend(..., 0)` copied the complete command, ESP_ERR_NO_MEM if full,
ESP_ERR_INVALID_ARG for an invalid command, and ESP_ERR_INVALID_STATE if the
component is not initialized. Every non-OK enqueue result is atomic proof that
no bytes entered this queue. Take returns ESP_OK for one dequeued value,
ESP_ERR_TIMEOUT when empty, and ESP_ERR_INVALID_STATE when unavailable.
Admission uncertainty begins only after enqueue returned ESP_OK and the
matching Task receipt was not observed.

Their payloads are exact and pointer-free:

```c
typedef struct {
    uint64_t session_epoch;       /* nonzero, process-lifetime monotonic */
} app_ui_wallpaper_navigation_session_command_t;

typedef struct {
    uint64_t session_epoch;
    uint32_t source_item_id;
    uint32_t target_item_id;
    uint32_t source_catalog_revision;
    uint16_t source_visible_index;
    uint16_t target_visible_index;
    int8_t direction;             /* exactly -1 or +1 */
    uint8_t reserved[7];          /* exactly zero; fixes payload at 32 bytes */
} app_ui_wallpaper_navigation_command_t;

typedef struct {
    uint64_t session_epoch;
    uint32_t request_sequence;
    uint32_t payload_digest;
    uint32_t query_nonce;         /* nonzero, monotonic */
    uint8_t reserved[4];          /* exactly zero */
} app_ui_wallpaper_navigation_status_command_t;
```

The command union members are `wallpaper_navigation_session`,
`wallpaper_navigation`, and `wallpaper_navigation_status`. ABI tests assert the
host and ESP32 sizes (`8U`, `32U`, and `24U` respectively), every field offset,
legal value, and zero reserved bytes.

`app_ui_command_t.sequence` is the nonzero Controller request identity for a
COMMIT. Request identities and 64-bit session epochs are process-lifetime
monotonic values; neither resets on page entry and zero is never emitted. A
retry reuses the sequence only with the same session and byte-identical payload.
`source_*` identifies the terminal projection against which the target was
resolved. Task rejects a command if the session, revision, source
identity/index, direction, modulo-adjacent target index, or target slot does not
match.

The canonical payload digest is 32-bit FNV-1a over an explicit little-endian
25-byte serialization in this order: `session_epoch`, `source_item_id`,
`target_item_id`, `source_catalog_revision`, `source_visible_index`,
`target_visible_index`, and `direction` as one unsigned byte. Initial value is
`2166136261U`; each byte is XORed then multiplied by `16777619U`. Padding,
reserved bytes, the command header, timestamp, and request sequence are not
hashed. Controller and Task use the same shared pure helper and golden vectors.

The app command ABI version increments once. BEGIN, COMMIT, STATUS, and END
preserve post order in the `app_events` queue. No `xQueueOverwrite`,
selection-overwrite lane, normal lane, oldest drop, or cross-session replacement
is allowed. Wallpaper Controller includes only public `app_events.h` and calls
only `app_wallpaper_navigation_enqueue()`. App-side `task_runtime.c`, which
already depends on `app_events`, calls `app_wallpaper_navigation_take(..., 0)`
and dispatches each dequeued value to `task_wallpaper` exactly once. Neither
`app_events` nor UI includes `task_runtime.h` or any private app header.
Architecture gates assert this include/dependency direction, the exact owner in
`app_events.c`, capacity 8, and absence of the four commands from the existing
esp-event command router and overwrite lanes.

### Session boundary

END retry ownership outlives the page Controller. Add exact files
`esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.h` and
`.c`. The `.c` file owns one UI-process-lifetime singleton initialized once by
UI startup and deinitialized only after all pages are gone and before
`app_events_deinit()`:

```c
typedef enum {
    WALLPAPER_SESSION_CLOSER_IDLE = 0,
    WALLPAPER_SESSION_CLOSER_END_RETRY,
    WALLPAPER_SESSION_CLOSER_BEGIN_RETRY,
    WALLPAPER_SESSION_CLOSER_WAIT_BEGIN_ECHO,
    WALLPAPER_SESSION_CLOSER_UNAVAILABLE,
} wallpaper_navigation_session_closer_phase_t;

typedef struct {
    wallpaper_navigation_session_closer_phase_t phase;
    uint64_t ending_epoch;
    uint64_t successor_epoch;
    uint64_t timer_identity;
    uint64_t next_due_ms;
    uint8_t attempts;
    uint8_t reserved[7];
} wallpaper_navigation_session_closer_state_t;

void wallpaper_navigation_session_closer_init(void);
bool wallpaper_navigation_session_closer_request_end(
    uint64_t ending_epoch, uint64_t now_ms);
bool wallpaper_navigation_session_closer_request_begin(
    uint64_t successor_epoch, uint64_t now_ms);
void wallpaper_navigation_session_closer_tick(uint64_t now_ms);
void wallpaper_navigation_session_closer_observe_active(
    uint64_t active_session_epoch, uint64_t now_ms);
wallpaper_navigation_session_closer_state_t
wallpaper_navigation_session_closer_get_state(void);
```

The closer calls only `app_wallpaper_navigation_enqueue()`. `request_end()`
copies the old epoch before Controller teardown and owns its 20 ms/three-attempt
retry thereafter. `request_begin()` records one successor epoch but never posts
it while END is retrying. END success or third-attempt exhaustion gates the
successor into BEGIN_RETRY; BEGIN also has 20 ms/three attempts. A successful
BEGIN starts the 500 ms echo deadline in WAIT_BEGIN_ECHO. Exact echo makes the
closer IDLE and enables that Controller visit; deadline or BEGIN exhaustion
makes it UNAVAILABLE. The singleton retains the terminal state for a newly
constructed Controller to query, so destruction cannot orphan a timer, attempt
counter, or successor gate. Equal end/begin requests are idempotent; a different
ending or second successor while one is retained returns false without replacing
state. A new begin after UNAVAILABLE requires an explicit new epoch and resets
only after the caller has observed the terminal diagnostic.

Controller requests BEGIN through the closer before enabling horizontal
navigation and waits until state echoes that exact `active_session_epoch`.
Equal BEGIN is idempotent; a wrap, zero, or older epoch is rejected. On leave it
hands END to the closer after every previously enqueued COMMIT/STATUS from that
visit, then may destroy immediately. Equal END clears the active UI session; an
END for an older epoch cannot close a newer one. A later echo after UNAVAILABLE
may update diagnostics but does not silently enable a visit that missed its
explicit session gate.

If visit A has a submitted but not-yet-admitted COMMIT when leave occurs, the
durable lane order is `COMMIT(A), END(A), BEGIN(B)`. Task therefore either
handles A before any successfully posted END(A)/BEGIN(B), or Controller has a
failed-post proof that A never entered the lane; B can never overwrite it or
make it execute as a B request. A worker projection already
accepted for A retains its own navigation session/request fence and may finish
after BEGIN(B); B may display it but cannot submit another commit until that
authoritative projection terminates. The closer owns an END failure across A's
destruction and gates BEGIN(B); after END exhaustion, BEGIN(B) is still enqueued
after all successfully enqueued A commands and atomically replaces only Task's
active UI session, not an accepted projection. If BEGIN(B) cannot be enqueued or
echoed, B keeps navigation disabled.

### Canonical navigation state

The Wallpaper state ABI gains four separate pointer-free records so selection
authority, the last handled COMMIT, later projection repair, and a status-query
answer cannot overwrite one another:

```c
typedef enum {
    APP_UI_WALLPAPER_NAV_NONE = 0,
    APP_UI_WALLPAPER_NAV_ACCEPTED,
    APP_UI_WALLPAPER_NAV_APPLIED,
    APP_UI_WALLPAPER_NAV_REJECTED,
    APP_UI_WALLPAPER_NAV_DEGRADED,
} app_ui_wallpaper_navigation_result_t;

typedef enum {
    APP_UI_WALLPAPER_NAV_REASON_NONE = 0,
    APP_UI_WALLPAPER_NAV_REASON_INVALID_COMMAND,
    APP_UI_WALLPAPER_NAV_REASON_SESSION_MISMATCH,
    APP_UI_WALLPAPER_NAV_REASON_SEQUENCE_CONFLICT,
    APP_UI_WALLPAPER_NAV_REASON_STALE_SOURCE,
    APP_UI_WALLPAPER_NAV_REASON_BUSY,
    APP_UI_WALLPAPER_NAV_REASON_DELETE_BUSY,
    APP_UI_WALLPAPER_NAV_REASON_WORKER_TIMEOUT,
    APP_UI_WALLPAPER_NAV_REASON_TARGET_REPLACED,
    APP_UI_WALLPAPER_NAV_REASON_FACTORY_RESET,
} app_ui_wallpaper_navigation_reason_t;

typedef enum {
    APP_UI_WALLPAPER_NAV_QUERY_NONE = 0,
    APP_UI_WALLPAPER_NAV_QUERY_MATCH,
    APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED,
    APP_UI_WALLPAPER_NAV_QUERY_DIGEST_CONFLICT,
    APP_UI_WALLPAPER_NAV_QUERY_SESSION_MISMATCH,
} app_ui_wallpaper_navigation_query_result_t;

typedef enum {
    APP_UI_WALLPAPER_SELECTION_INITIAL = 0,
    APP_UI_WALLPAPER_SELECTION_NAVIGATION,
    APP_UI_WALLPAPER_SELECTION_RESERVE_EVICTION,
    APP_UI_WALLPAPER_SELECTION_DELETE_REPLACEMENT,
    APP_UI_WALLPAPER_SELECTION_FACTORY_RESET,
    APP_UI_WALLPAPER_SELECTION_REORDER,
} app_ui_wallpaper_selection_reason_t;

typedef struct {
    uint32_t generation;
    uint32_t item_id;
    uint32_t catalog_revision;
    uint16_t visible_index;
    uint8_t reason;
    uint8_t reserved;
} app_ui_wallpaper_committed_selection_t;

typedef struct {
    uint64_t session_epoch;
    uint32_t request_sequence;
    uint32_t payload_digest;
    uint32_t target_item_id;
    uint32_t observed_request_sequence;
    uint32_t observed_payload_digest;
    uint16_t target_visible_index;
    int8_t direction;
    uint8_t projecting;
    uint8_t result;
    uint8_t reason;
    uint8_t observed_reason;
    uint8_t reserved;
} app_ui_wallpaper_navigation_receipt_t;

typedef enum {
    APP_UI_WALLPAPER_PROJECTION_NONE = 0,
    APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT,
    APP_UI_WALLPAPER_PROJECTION_READY,
    APP_UI_WALLPAPER_PROJECTION_DEGRADED,
} app_ui_wallpaper_projection_status_t;

typedef struct {
    uint32_t generation;
    uint32_t navigation_request_sequence;
    uint32_t worker_request_sequence;
    uint32_t catalog_revision;
    uint32_t current_item_id;
    uint16_t current_visible_index;
    uint8_t status;
    uint8_t reason;
} app_ui_wallpaper_projection_state_t;

typedef struct {
    uint64_t session_epoch;
    uint32_t query_nonce;
    uint32_t request_sequence;
    uint32_t requested_digest;
    uint32_t canonical_digest;
    uint8_t result;
    uint8_t reason;
    uint8_t reserved[2];
} app_ui_wallpaper_navigation_query_state_t;

typedef struct {
    uint64_t active_session_epoch;
    app_ui_wallpaper_committed_selection_t selection;
    app_ui_wallpaper_navigation_receipt_t receipt;
    app_ui_wallpaper_projection_state_t projection;
    app_ui_wallpaper_navigation_query_state_t query;
} app_ui_wallpaper_navigation_state_t;
```

`app_ui_wallpaper_state_t` contains this value as `navigation`. ABI/value tests
assert the legal enum ranges, `projecting` in `{0,1}`, all reserved bytes zero,
and all sizes/offsets with target-specific static assertions. They also round
trip the 64-bit epoch without narrowing.

The canonical receipt has these semantics:

| Result | `projecting` | Meaning |
| --- | ---: | --- |
| `NONE` | 0 | No COMMIT has been handled since Task initialization. |
| `ACCEPTED` | 1 | Task committed the target identity and is loading its neighborhood. |
| `APPLIED` | 0 | The carousel projection current equals committed selection. |
| `REJECTED` | 0 | The named request was not committed; `reason` is mandatory. |
| `DEGRADED` | 0 | Projection terminated without a valid neighborhood; committed selection remains Task-owned. |

An unadmitted request starts terminal REJECTED. ACCEPTED may change exactly once
to APPLIED or DEGRADED; those results are immutable terminals for that
navigation request. In particular,
DEGRADED never later becomes APPLIED and STATUS MATCH always returns that same
terminal receipt. The independent projection record owns catalog repair:
`generation` increments for every initial or repair projection;
`navigation_request_sequence` keeps the originating COMMIT for diagnostics (or
zero for non-navigation refresh); IN_FLIGHT changes once to READY or
PROJECTION_DEGRADED. A repair may change a newer projection generation from
IN_FLIGHT to READY without modifying the canonical DEGRADED receipt or emitting
a second navigation terminal trace.

Every dequeued COMMIT dirties Task state, including rejection and an idempotent
duplicate. An exact duplicate republishes the canonical receipt and never
enqueues worker work. A duplicate request sequence with a different canonical
digest leaves the canonical receipt unchanged, fills `observed_*`, sets
`observed_reason=SEQUENCE_CONFLICT`, and is rejected. Thus a conflict can never
rewrite the proof later returned by STATUS.

REQUEST_NAVIGATION_STATUS is the only uncertainty query. Task compares its active/last
session, request sequence, and canonical digest and publishes the same
`query_nonce` with exactly one of MATCH, NOT_HANDLED, DIGEST_CONFLICT, or
SESSION_MISMATCH. MATCH preserves and republishes the canonical receipt;
NOT_HANDLED is the only proof that permits Controller to reject a successfully
posted but unacknowledged intent as not committed.

The committed selection record is independent of receipt history. Task alone
increments its generation and supplies any eviction/delete/reset replacement.
The existing carousel becomes projection-only. Its current slot equals
committed selection when receipt is APPLIED; while ACCEPTED it may still show
the preceding projection. `transition_active`, `transition_target_*`, and
`transition_direction` are removed. A worker catalog result contains only a
stable current/previous/next projection and never an intermediate move.

## Task admission and projection

Task admits a commit only when all of the following are true:

- Wallpaper's catalog is open and contains at least two visible items;
- no worker projection generation (initial or repair) is currently IN_FLIGHT;
- delete state is `CLOSED`, delete refresh is not pending, and the IO owner is
  not DELETE or LIFECYCLE;
- command version, size, reserved bytes, nonzero sequence, direction, source,
  revision, modulo-adjacent target index, and target identity are valid;
- one `LOAD_CAROUSEL` worker-command slot can be reserved before state changes.

Admission is atomic: Task records the command, committed target, and
`ACCEPTED/projecting=1`, increments committed selection generation with reason
NAVIGATION, stores the target in its atomic selected identity, enqueues
`LOAD_CAROUSEL` for that target, increments projection generation into
IN_FLIGHT, and marks state dirty. If any check or reservation fails, Task leaves selection unchanged and publishes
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

A later **new** explicit catalog request, catalog invalidation, or fresh
Wallpaper entry allocates a new projection generation and worker request
identity around Task's committed selection. A valid repair result makes only
that projection generation READY; the canonical navigation receipt remains
terminal DEGRADED forever. Failure makes the repair projection DEGRADED and
retains the durable cover. A late final from the exhausted identity cannot
change either record. Task never restores the source identity merely because
projection timed out.

### Catalog invalidation and replacement table

Task does not own the repository, total count, or arbitrary catalog lookup, so
it never invents a replacement from a malformed tuple. Every LOAD_CAROUSEL,
delete refresh, reserve eviction, commit invalidation, reorder, and factory reset
returns this exact repository-normalized worker value in
`esp32/components/app/tasks/task_wallpaper.h`:

```c
typedef enum {
    TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM = 0,
    TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX,
    TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX,
    TASK_WALLPAPER_NORMALIZATION_EMPTY,
} task_wallpaper_normalization_reason_t;

typedef struct {
    uint32_t worker_request_sequence;
    uint32_t projection_generation;
    uint32_t validated_catalog_revision;
    uint32_t requested_item_id;
    uint32_t selected_item_id;
    uint32_t replacement_item_id;
    uint16_t requested_former_visible_index;
    uint16_t selected_visible_index;
    uint16_t replacement_visible_index;
    uint16_t total_count;
    uint16_t custom_capacity;
    uint8_t normalization_reason;
    uint8_t reserved;
    app_ui_wallpaper_slot_t previous;
    app_ui_wallpaper_slot_t current;
    app_ui_wallpaper_slot_t next;
} task_wallpaper_normalized_projection_result_t;
```

The repository worker chooses the requested identity when present. Otherwise it
chooses the former index when still in range, else the last index; an empty
repository uses selected/replacement item 0, both indices UINT16_MAX, three
invalid zeroed slots, and EMPTY. REQUESTED_ITEM requires selected=requested and
the replacement tuple 0/UINT16_MAX; either replacement reason requires
selected identity/index to equal the nonzero replacement tuple.
For nonempty replies current is valid and matches selected identity/index;
previous/current/next indices and identities are the exact modulo neighbors for
the validated `total_count`; reason must match whether requested equals selected.
Task accepts only the current catalog epoch, current projection generation, and
latest worker sequence, then structurally validates all of those invariants and
zero reserved bytes before atomically installing selection and projection. A
malformed or stale reply is never authoritative: Task consumes one bounded
attempt and issues a newly fenced LOAD_CAROUSEL normalization request with the
same requested identity/former index. Only a validated reply can prove removal
or install replacement. Controller never chooses a replacement.

Every Controller FIFO entry stores `selection_generation` and
`catalog_revision` from release. Direction is preserved, but target identity is
not guessed. The complete transition table is:

| Invalidation/result | Task at NONE/APPLIED/REJECTED | Task at ACCEPTED | Task at DEGRADED | Active head and queued intents |
| --- | --- | --- | --- | --- |
| Upload COMMIT or ordinary catalog revision; committed identity survives | Keep selection generation; load a new projection and update visible index/revision on success. | Keep admitted target and request; supersede the worker attempt with a new fenced attempt for the same target. | Start a new repair projection generation for the same committed target; canonical receipt remains DEGRADED. | Active request remains. Entries whose predecessor chain still matches are direction-rebased only after APPLIED; their old revision/index is never used as a target. |
| REORDER; committed identity survives at a new index | Task updates committed index and revision from the validated worker result without changing selection generation, then projects. | Same target remains committed; retry projection using its new index. | New repair projection generation around the same identity/index; receipt remains DEGRADED. | A matching predecessor chain remains FIFO and rebases after APPLIED. Any already resolved but unposted target is discarded and resolved again. |
| RESERVE_EVICTION; committed identity survives | Same as ordinary revision. | Same as ordinary revision. | Same as ordinary revision. | Same-generation rebase is allowed only after terminal projection. |
| RESERVE_EVICTION removes committed target | Atomically install worker-validated replacement, increment selection generation, and project it. | Terminate the admitted receipt as DEGRADED/TARGET_REPLACED, atomically install validated replacement, increment generation, and start a replacement projection generation. | Atomically install validated replacement, increment generation, and publish/update only the repair projection; receipt stays DEGRADED. | Controller re-renders replacement and rejects active presentation plus every FIFO entry anchored to the prior generation. |
| DELETE success removes committed target | Delete admission already requires navigation IDLE and Controller FIFO empty. Task waits for the fenced normalized refresh, installs its validated replacement, increments generation, and publishes projection. | Impossible by admission invariant; if observed, reject the delete result as protocol-invalid and keep navigation. | Delete remains blocked until a fresh normalized projection is terminal. | No navigation entry survives delete admission. |
| FACTORY_RESET | Atomically install the worker-validated built-in replacement (or canonical empty selection), increment generation, cancel old loads, and project the reset revision. | Terminate receipt as DEGRADED/FACTORY_RESET, install validated replacement, increment generation, and fence old worker results. | Install validated replacement, increment generation, and issue a new repair projection while receipt stays DEGRADED. | Reject active presentation and all FIFO entries from the old generation; no old identity may be displayed after source cleanup. |
| Valid normalized worker reply selects a replacement because requested target is absent | Atomically install the worker-validated replacement, increment selection generation, and publish READY projection; never retain the removed identity. | Terminalize the admitted receipt as DEGRADED/TARGET_REPLACED, install the validated replacement, increment selection generation, and start a new projection generation. | Install the validated replacement, increment selection generation, and publish READY for the repair generation while receipt stays DEGRADED. | Reject active presentation and every prior-generation FIFO entry; Controller receives no false APPLIED and cannot resolve a ghost target. |
| Structurally invalid or stale normalized reply | Discard it without changing selection; issue a newly fenced normalization attempt. | Consume one bounded attempt while retaining the admitted target; third failure terminalizes receipt DEGRADED. | Keep receipt DEGRADED and make only the repair projection DEGRADED after its bounded attempts. | No selection or queue rebase is derived from untrusted data. |

Task selection generation plus Controller predecessor identity, never visible
index alone, decides whether queue rebase is safe. The expected NAVIGATION
generation increment produced by the named predecessor advances the chain and
preserves later directions. Any reserve/delete/reset replacement changes
generation with a non-navigation reason and rejects derived intents. A pure
revision/reorder that preserves identity/generation permits direction-only
rebase after a valid projection. In all terminal APPLIED states the committed
item must exist as carousel current; a removed target can never remain as a
ghost committed identity.

### Same-tick priority and exhausted finals

`task_wallpaper_tick(now_ms)` drains all allowed current worker results before
evaluating projection watchdog deadlines. Therefore a valid latest final
available at exactly 1500 ms wins and publishes APPLIED; only absence of that
result triggers the next attempt or third-attempt DEGRADED. When the third
deadline wins, Task advances the worker request generation and records the
exhausted identity before publishing DEGRADED. Every later final for that
identity is discarded permanently. A new explicit catalog/invalidation/re-entry
request may make a newer projection generation READY, but the exhausted
navigation receipt remains DEGRADED.

On the UI side, `ui_poll_timer` drains and routes all typed state first, lets
Runtime reconcile/cache observers run second, and calls
`wallpaper_controller_navigation_tick(now_ms)` last. Thus a cache entry that
becomes READY at exactly the 10000 ms queue deadline wins and is submitted.
The deadline callback/tick always performs one final pure READY resolution
before expiring the head. Presentation acknowledgements already recorded for
the current generation likewise win over a same-tick 500 ms presentation
watchdog; stale callbacks fail the identity check.

## Controller queue and deadline semantics

### Active head states

Exactly one active head exists outside the 32-entry FIFO:

```c
typedef enum {
    WALLPAPER_NAV_HEAD_IDLE = 0,
    WALLPAPER_NAV_HEAD_POSTING,
    WALLPAPER_NAV_HEAD_ADMISSION,
    WALLPAPER_NAV_HEAD_PROJECTION,
    WALLPAPER_NAV_HEAD_PRESENTATION,
    WALLPAPER_NAV_HEAD_UNCERTAIN,
} wallpaper_navigation_head_phase_t;

typedef enum {
    WALLPAPER_NAVIGATION_VISIT_READY = 0,
    WALLPAPER_NAVIGATION_FENCED_UNCERTAIN,
    WALLPAPER_NAVIGATION_SESSION_UNAVAILABLE,
} wallpaper_navigation_visit_mode_t;

typedef struct {
    uint64_t session_epoch;
    uint64_t release_ms;
    uint32_t gesture_id;
    uint32_t predecessor_gesture_id;
    uint32_t selection_generation;
    uint32_t catalog_revision;
    uint32_t anchor_item_id;
    uint16_t anchor_visible_index;
    int8_t direction;
    uint8_t preview_result;
    uint32_t presentation_generation;
    uint8_t presentation_result;
    uint8_t presentation_terminal_seen;
    uint8_t reserved[2];
} wallpaper_navigation_intent_t;

typedef struct {
    wallpaper_navigation_intent_t intent;
    wallpaper_navigation_head_phase_t phase;
    uint32_t request_sequence;
    uint32_t payload_digest;
    uint32_t query_nonce;
    uint32_t presentation_generation;
    uint8_t post_attempts;
    uint8_t status_post_attempts;
    uint8_t presentation_terminal_seen;
    uint8_t presentation_result;
} wallpaper_navigation_active_head_t;
```

`POSTING` includes the initial COMMIT post and its failed-post retries.
`ADMISSION` begins only after a successful post and waits for the canonical
receipt. `PROJECTION` begins at matching ACCEPTED. `PRESENTATION` owns an
APPLIED commit until View supplies a terminal presentation acknowledgement;
it includes descriptor wait and animation watchdog time. `UNCERTAIN` owns a
successfully posted COMMIT whose admission receipt missed the first deadline
and includes STATUS posting/retries plus the second deadline. Failed posting
does not become uncertain because Task could not receive it. APPLIED waiting
for View is never called idle. The head returns to IDLE only after one explicit
terminal edge described below.

| Current head | Event | Next/terminal action |
| --- | --- | --- |
| IDLE | Resolvable qualifying intent | POSTING; allocate request/digest and remove exactly the FIFO head if queued. |
| POSTING | Post failure before attempt 3 | Remain POSTING; arm identified 20 ms retry. |
| POSTING | Attempt 3 fails | Explicitly reject this never-posted intent and derived FIFO entries; clear timer/head to IDLE. |
| POSTING | Post succeeds | ADMISSION; start 500 ms admission deadline. |
| ADMISSION | Matching ACCEPTED | PROJECTION; cancel admission timer. |
| ADMISSION | Matching APPLIED | PRESENTATION, or IDLE immediately if its presentation terminal was already recorded. |
| ADMISSION | Matching REJECTED/DEGRADED | Rebase authoritative cover, reject derived FIFO entries, clear to IDLE. |
| ADMISSION | 500 ms expires | UNCERTAIN; begin exact STATUS protocol. |
| PROJECTION | Matching APPLIED | PRESENTATION, or IDLE if the matching presentation terminal was already recorded. |
| PROJECTION | Matching REJECTED/DEGRADED or Task-owned replacement | Rebase cover, reject derived FIFO entries, clear to IDLE. |
| PRESENTATION | Matching terminal ack or 500 ms recovery | Record terminal trace, clear to IDLE, then consider FIFO head. |
| UNCERTAIN | Canonical receipt or QUERY_MATCH | Follow the corresponding ADMISSION/PROJECTION terminal row exactly once. |
| UNCERTAIN | QUERY_NOT_HANDLED | Explicitly reject as proven uncommitted; clear to IDLE. |
| UNCERTAIN | Conflict/mismatch/status exhaustion/second timeout | Save unresolved diagnostic, clear head/timers, set visit FENCED_UNCERTAIN; no local commit result is invented. |

Settings, modal, and leave may terminalize only View presentation and unposted
FIFO entries. They do not create an extra terminal edge for ADMISSION,
PROJECTION, or UNCERTAIN.

### Capacity and ordering

The Controller has exactly one active user-intent head and 32 UI intent FIFO
slots:

```text
WALLPAPER_NAVIGATION_QUEUE_CAPACITY == 32U
maximum outstanding user intents = 1 active + 32 queued
```

The active head counts in POSTING, ADMISSION, PROJECTION, PRESENTATION, or
UNCERTAIN, whether or not its command has reached transport. The separate
eight-slot `app_events` transport queue carries protocol commands, is not user
intent capacity, and never increases the 33-intent admission bound.

The first resolvable intent is posted immediately. A second rapid release is
queued. A third rapid release is appended behind it with the same FIFO rule;
this is the explicit third-intent policy. The same rule admits releases 4
through 33, counting the one active head. A 34th release while all 32 queue
entries plus the active head are occupied is rejected
synchronously: Controller returns `REJECTED_FULL`, View does not mark that
gesture committed, and the native preview bounces to its stable cover without
emitting a Task command. No latest-wins replacement, direction coalescing,
oldest-drop, or silent rejection is permitted. The queue records are fixed-size
and pointer-free; `sizeof(wallpaper_navigation_intent_t) == 48U`, so the
complete FIFO occupies exactly 1536 bytes of visit-scoped memory.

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

Each queued record contains direction, local gesture identity, predecessor
gesture identity, session epoch, release timestamp, base selection generation,
presentation generation/result, and the presentation anchor identity at
release. A terminal callback that arrives before Task submission is matched by
session, gesture, and presentation generation and retained in that exact queue
entry; it is neither dropped nor applied to another head. The record does not
contain a guessed target. The first queued entry names the active gesture as
predecessor; every later entry names the FIFO entry immediately before it. Target
identity/revision/index are filled only when that entry reaches the head and
the current authoritative projection can resolve it. A navigation generation
increment is valid for a queue entry only when the canonical receipt belongs to
its named predecessor. This preserves intentional rapid chains while rejecting
unrelated replacement generations.

Controller's preview reply is one of `READY`, `DEFERRED`, or `REJECTED`.
`DEFERRED` is valid only while an earlier submitted/queued commit is still
awaiting projection and the requested neighbor lies outside the current
three-slot projection. View caps the current image's elastic movement at 40
pixels, binds no fabricated image, and may enqueue the direction at a qualifying
release. Elastic recenter is not that gesture's terminal committed presentation
and emits no presentation acknowledgement. Once the entry becomes the
resolvable head, Controller obtains a real READY descriptor and submits its Task
commit. Only after matching APPLIED does Controller ask View to present that
queued commit with the ordinary native 220 ms slide. Controller does not drain
the next FIFO entry until this presentation settle completes. An absent neighbor
with no earlier commit, or a cache entry in FAILED state, is `REJECTED`, not
`DEFERRED`.

### Posting and deadlines

All timers carry both an immutable monotonic timer identity and the full
64-bit `session_epoch`, which is also Controller's exact visit identity. Timer
identities never wrap or reuse; exhaustion rejects
new local intents for that visit.

- An ESP_ERR_NO_MEM result from `app_wallpaper_navigation_enqueue()` is retried
  after exactly 20 ms, with at most
  three total post attempts. Exhaustion explicitly rejects that head and then
  rejects the remaining queue, because their source projection may no longer
  match the user's visible anchor.
- ESP_ERR_INVALID_ARG or ESP_ERR_INVALID_STATE is terminal local post failure:
  neither can have enqueued the command, so Controller rejects the head/derived
  queue, cancels timers, and records the exact error without entering UNCERTAIN.
- After a successful COMMIT post, Controller enters ADMISSION and waits exactly
  `WALLPAPER_NAVIGATION_ADMISSION_MS == 500U` for a matching canonical receipt.
  The timer is an admission-observation deadline, not a MOVE or visual
  acknowledgement fence.
- Admission expiry enters UNCERTAIN, clears unposted queue entries, allocates a
  nonzero query nonce, and posts exactly
  `APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS` for the active session,
  request sequence, and digest. A failed STATUS post retries after exactly
  `WALLPAPER_NAVIGATION_STATUS_RETRY_MS == 20U`, with three total post attempts.
  After a successful STATUS post, Controller starts exactly
  `WALLPAPER_NAVIGATION_STATUS_DEADLINE_MS == 500U`.
- A matching STATUS result terminates uncertainty: MATCH follows the canonical
  ACCEPTED/APPLIED/REJECTED/DEGRADED receipt; NOT_HANDLED proves Task never
  committed the command and permits explicit rejection; DIGEST_CONFLICT or
  SESSION_MISMATCH protocol-fences the visit. STATUS post exhaustion or the
  second 500 ms deadline moves the visit to terminal
  `WALLPAPER_NAVIGATION_FENCED_UNCERTAIN`, cancels every navigation timer,
  clears the active-head storage into an immutable unresolved diagnostic,
  rejects unposted intents, and disables further navigation for that visit.
  It does **not** label the possible Task commit rejected and does not post an
  old item. A late canonical receipt is still rendered as authoritative; it
  may update the cover but does not silently re-enable a protocol-fenced visit.
- A matching canonical receipt that arrives independently while UNCERTAIN has
  the same authority as QUERY_MATCH: Controller cancels STATUS retry/deadline,
  ignores any later response nonce, and transitions once from that receipt.
- Each unposted queue entry expires 10000 ms after its release. Expiry removes
  it with explicit local rejection. It was never a Task commit and therefore
  cannot alter committed selection.
- Once Task publishes `ACCEPTED`, Controller cancels the 500 ms admission
  timer and relies on Task's bounded projection watchdog. It keeps the queued
  intents but does not drain them until `APPLIED`, `REJECTED`, or `DEGRADED`.
- `APPLIED` advances the presentation anchor; the FIFO drains only after the
matching presentation is terminal (or was already recorded terminal).
  `REJECTED` restores the Task-projected stable cover and rejects queued
  entries derived from the rejected anchor. `DEGRADED` keeps the committed
  target cover when available and rejects the queue because the next
  neighborhood cannot be proven.

APPLIED is not sufficient to release the active head. Every qualifying release
has a `gesture_id`, and View must return one terminal presentation
acknowledgement for that identity: `COMPLETED`, `INTERRUPTED_PROMOTED`,
`ALLOCATION_FAILED`, `PREEMPTED`, or `TIMEOUT_RECOVERED`. An acknowledgement
that arrives while the head is still ADMISSION/PROJECTION is retained; when
APPLIED arrives, Controller either finishes immediately or enters
PRESENTATION. A deferred queue entry starts its native slide only after APPLIED
and descriptor READY. QUEUED_READY is different: View already ran its native
commit settle at release and Controller retained its terminal result in the
queue record. When that request later reaches APPLIED, Controller consumes the
retained terminal and never calls `wallpaper_view_present_queued()` a second
time. That function is used only for QUEUED_DEFERRED.

`wallpaper_view_present_queued()` returns false synchronously if LVGL animation
allocation/start fails; Controller converts that result to ALLOCATION_FAILED,
re-renders the Task-projected stable cover, and terminalizes presentation. A
matching descriptor that is FAILED after APPLIED follows the same
ALLOCATION_FAILED terminal without calling View; LOADING remains PRESENTATION
under the same bounded watchdog. A
started presentation owns
`WALLPAPER_NAVIGATION_PRESENTATION_DEADLINE_MS == 500U`. On watchdog expiry,
Controller generation-cancels the animation, centers the authoritative cover,
records TIMEOUT_RECOVERED, and advances. Settings or modal interruption calls
`wallpaper_view_cancel_navigation_presentation()`; that function must
synchronously return PREEMPTED or INTERRUPTED_PROMOTED for the active gesture.
A lost callback, allocation failure, Settings/modal interruption, or late old
callback therefore cannot retain PRESENTATION. The watchdog always rechecks
head phase, gesture identity, and presentation generation before recovery.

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
8. After both APPLIED and the matching presentation terminal, Controller
   advances its anchor and submits the next resolvable FIFO entry.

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
- a successfully posted ADMISSION/UNCERTAIN request is not locally rejected,
  and a Task-accepted PROJECTION remains authoritative; either may finish in
  the background;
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
2. reject and clear unposted navigation entries and cancel Controller-owned
   timers; the process-lifetime session closer is not deinitialized;
3. record POSTING as locally rejected only if no COMMIT post ever succeeded;
   preserve ADMISSION/PROJECTION/UNCERTAIN as submitted diagnostics without
   inventing rejection;
4. hand `NAVIGATION_SESSION_END` and current time to the session closer after
   every successfully enqueued navigation command from this session; closer
   owns enqueue/retry after this point;
5. clear Runtime observers, stop preview, obscure/detach Runtime;
6. clear native image sources and destroy View;
7. deinitialize Runtime cache/player/frame ownership;
8. post existing terminal radio/close commands as today.

Late Controller timers require the old session epoch and are inert. Late Task or
worker results remain session/request/epoch fenced in Task. A fresh entry
allocates a new 64-bit session epoch, requests BEGIN through the closer,
successfully enqueues/observes it, then
posts one catalog request around Task's committed identity and accepts only
state newer than the prior visit floor. If A's accepted projection is still
active, B waits for its terminal receipt before navigation. No queued
direction, presentation anchor, animation callback, or admission timer crosses
visits.

## Failure convergence invariants

- No View or Runtime path can post a navigation command.
- No production navigation command can name an old item as cancellation.
- Task has at most one worker projection generation in flight; navigation
  receipt ownership and later repair projection status remain separate.
- Controller has at most one active user intent and 32 queued user intents;
  app_events' eight protocol slots are an independent transport bound.
- Every handled request sequence owns one canonical receipt record. That record
  may evolve once from ACCEPTED to one terminal result, but it never forks;
  retries are idempotent and do not enqueue duplicate worker work.
- `APPLIED` implies carousel current identity/index equals Task committed
  identity/index.
- A canonical `DEGRADED` receipt is immutable and retains Task's authoritative
  committed selection. A later repair has a new projection generation/status
  and cannot alter or re-terminalize that receipt.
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
- REQUEST_NAVIGATION_STATUS post succeeds on attempts 1/2/3, exhausts, and
  returns MATCH, NOT_HANDLED, DIGEST_CONFLICT, or SESSION_MISMATCH; the second
  499/500 ms deadline reaches terminal FENCED_UNCERTAIN with zero live timer;
- queue READY before 9999 ms and expiry at 10000 ms;
- projection result before 1499 ms, retry at 1500 ms, success on attempts 2/3,
  and degraded completion after attempt 3;
- worker-final-at-deadline wins over timeout; a final after DEGRADED is stale;
  a new explicit request can make a new projection generation READY while the
  original receipt and one-terminal trace remain DEGRADED;
- STATUS MATCH before and after that repair returns the identical canonical
  DEGRADED receipt/digest/reason and never the repair READY status;
- APPLIED before/after visual completion, queued presentation allocation
  failure, lost completion callback, 499/500 ms presentation watchdog, and
  Settings/modal interruption all terminalize the matching presentation once;
- session A COMMIT-before-admission then END and session B BEGIN, with all lane
  capacity/failure orders, proves no overwrite and no A command executes as B;
- session A's first END enqueue fails, Controller A is destroyed immediately,
  B is constructed before the 20 ms retry, and the process-lifetime closer
  proves END retry/exhaustion gates BEGIN(B) without orphaned timers;
- every catalog invalidation/replacement table row at NONE/APPLIED, ACCEPTED,
  and DEGRADED, including identity-preserving reorder and mandatory Task-owned
  replacement;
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

### Physical trace proof

Final selection and IDLE are insufficient evidence because an even number of
silently lost alternating gestures can produce the same item. Production keeps
bounded monotonic diagnostic counters and emits one short serial trace at each
ownership boundary:

```text
EEBADGE_NAV_GESTURE session=<u64> gesture=<u32> dir=<-1|1> outcome=<submitted_ready|queued_ready|queued_deferred|rejected_*>
EEBADGE_NAV_SUBMIT session=<u64> gesture=<u32> request=<u32> digest=<hex32>
EEBADGE_NAV_TASK session=<u64> request=<u32> digest=<hex32> result=<accepted|applied|rejected|degraded> reason=<name>
EEBADGE_NAV_PROJECTION generation=<u32> navigation_request=<u32> worker_request=<u32> status=<in_flight|ready|degraded> reason=<name>
EEBADGE_NAV_PRESENT session=<u64> gesture=<u32> request=<u32> result=<completed|interrupted_promoted|allocation_failed|preempted|timeout_recovered>
EEBADGE_NAV_SUMMARY qualified=<u32> submitted=<u32> queued=<u32> rejected=<u32> task_applied=<u32> task_rejected=<u32> task_degraded=<u32> presented=<u32> pending=<u32>
```

Counters saturate rather than wrap and logging never controls behavior. The
SUBMIT line is emitted when Controller assigns the request, even if the gesture
was queued first. A presentation terminal that occurred before assignment is
retained in the intent record; its PRESENT line is emitted only after the
request identity is assigned, so `request=0` is never used. TASK lines and
counters are emitted only on canonical ACCEPTED or terminal transitions; equal
duplicate state delivery does not create a second trace boundary. Summary
`submitted` and `queued` count the mutually exclusive initial GESTURE outcomes,
not later FIFO-to-Task submission. PROJECTION traces may record later repair but
never increment TASK applied/degraded twice. The parser is parameterized as
`parse_navigation_trace --qualified N --applied A --rejected R`. For every run
it requires exactly N unique contiguous qualifying gesture IDs, exactly one
GESTURE outcome per ID, `qualified = submitted + queued + rejected = N`, exactly
A one-to-one SUBMIT/request/digest -> ACCEPTED -> APPLIED -> PRESENT paths, no
duplicate/reordered/unmatched ID, exactly R rejected gestures with no later
ownership-boundary line, and `task_degraded = task_rejected = pending = 0`.

The normal profile is `N=20, A=20, R=0`: all 20 outcomes are non-rejected, each
has one unique request identity/digest and one terminal presentation, and the
summary is `qualified=20`, `task_applied=presented=20`, `rejected=0`,
`pending=0`.

The overflow profile is `N=34, A=33, R=1`: gestures 1-33 preserve order and each
has SUBMIT, ACCEPTED, APPLIED, and PRESENT; gesture 34 has exactly
`outcome=rejected_full` and has no SUBMIT, TASK, or PRESENT line. Its summary is
`qualified=34`, `submitted=1`, `queued=32`, `rejected=1`,
`task_applied=presented=33`, and `pending=0`. The parser fails even if the final
modulo item looks correct. This proof is mandatory on hardware if the overflow
row is claimed; otherwise overflow remains a mandatory production-coupled host
PASS and explicit physical NOT RUN, never an inferred pass.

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

1. **Add ABI, durable lane, and session scaffolding.** Add the four new command
   payloads, canonical navigation/projection state, digest helper/golden tests,
   exact public `app_events.h` enqueue/take API with its app_events-owned
   eight-entry non-overwrite queue, and Task BEGIN/END/STATUS handling.
   Preserve every old navigation enum/field/function and production caller.
   New state fields initialize from the existing selected carousel; all current
   host/firmware callers compile and remain green.
2. **Make Task authoritative for the new command in parallel.** Implement
   idempotent COMMIT admission, committed selection generation, canonical
   receipt/query proof, independent repair projection state, normalized worker
   result/invalidation table, worker session/request/generation fences,
   same-tick priority, and 1500 ms/three-attempt watchdog. Keep old
   NEXT/PREV/SELECT handlers and transition fields as an isolated compatibility
   path used by the still-old Controller/tests. When that adapter completes an
   old SELECT it mirrors the resulting carousel current into committed
   selection with a new generation but leaves canonical COMMIT receipt NONE;
   it cannot share an in-flight new COMMIT. No production caller emits the new
   COMMIT yet, so old behavior remains green while new Task tests exercise the
   complete new path.
3. **Introduce final Runtime/View interfaces beside compatibility.** Add the
   pure `resolve_neighbor`/`resolve_item` APIs, navigation preview/release/
   presentation types, queued presentation/cancel functions, generation
   acknowledgement, and diagnostic trace hooks. Append the new callbacks while
   temporarily retaining old swipe/transition callbacks; retain Runtime
   move/transition phases and fallback select only for old callers. Add direct
   tests for the final APIs. Controller is unchanged in this task, so there is
   no claim yet that it exclusively emits COMMIT.
4. **Switch Controller and View atomically to single ownership.** Implement the
   one-active-plus-32 FIFO, six active-head phases, process-lifetime session
   closer and durable session lifecycle,
   POSTING/STATUS/presentation timers, presentation anchor, invalidation rebase,
   Settings/modal/delete/leave preemption, and production-coupled model. In the
   same commit change View's active gesture path to the new callbacks and pure
   Runtime lookup. Controller becomes the only firmware COMMIT producer;
   firmware no longer calls Runtime move/transition or emits old navigation,
   while dormant compatibility symbols remain for focused legacy tests.
5. **Delete compatibility and reverse contracts.** First migrate or replace all
   remaining legacy tests, then remove old command values, carousel transition
   fields, Task/domain adapter, old View callbacks/ACK timer, Runtime transaction
   phases/move/transition/fallback select, simulator entries, and architecture
   allowances. Run the repository-wide retired-token audit outside frozen
   documents. This task begins from a firmware already using only the new path,
   so each deletion has a compiled replacement.
6. **Fresh verification and hardware acceptance.** Run fresh host and
   architecture suites, serial V1/S3 clean builds and manifest validation,
   matching COM4 V1 flash/verify/boot without erasing storage, then the physical
   20-swipe matrix. A hardware failure reopens diagnosis and cannot be reported
   as pass.

No task combines protocol deletion with an unreviewed simultaneous caller
rewrite. Task 3 adds final interfaces without changing the old Controller;
Task 4 switches the complete firmware caller chain without deleting its tested
fallback; Task 5 removes compatibility only after repository-wide caller
migration. Temporary compatibility is absent from firmware navigation after
Task 4 and deleted in Task 5.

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
