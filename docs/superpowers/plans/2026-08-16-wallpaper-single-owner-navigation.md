# Wallpaper Single-Owner Navigation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace Wallpaper's distributed MOVE/SELECT/CANCEL state machines with Task-owned committed selection, a Controller-owned `1 active + 32 queued` intent serializer, Runtime pure lookup, and View-only native preview/presentation so rapid swipes cannot roll back or lock navigation.

**Architecture:** `app_events` first supplies a durable eight-value navigation lane, pointer-free command/state ABI, shared digest, and process-lifetime session closer. `task_wallpaper` then becomes the only committed-selection authority and publishes immediate receipts plus separately fenced normalized projections. Runtime only resolves/cache-binds descriptors, View only previews and acknowledges native animation, and Controller serializes all UI intents, uncertainty queries, deadlines, preemption, and traces.

**Tech Stack:** C11, LVGL 9.5, ESP-IDF 5.5.4, FreeRTOS value queues, CMake/MinGW host tests, PowerShell architecture/workflow gates, Python trace validation, ESP32-S3 V1/S3 profiles.

## Global Constraints

- This plan was authored against `bb7416348d262f19aee0bebb0ec0d84e19762e56` in `C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev`. Before Task 1, require `git rev-parse HEAD` to equal `git log -1 --format=%H -- docs/superpowers/plans/2026-08-16-wallpaper-single-owner-navigation.md`; each later task starts from the reviewed commit produced by its predecessor.
- Do not edit, stage, restore, or commit `.superpowers/sdd/progress.md`. Preserve every unrelated worktree change.
- Use background/hidden terminal processes. Redirect long build, test, flash, verify, and serial output to files; never open a visible PowerShell/cmd window or steal foreground focus.
- Launcher remains the only startup/resident root; Wallpaper remains one Launcher-opened page; Back returns to Launcher at its preserved selected item.
- Global top-edge down remains Settings on every page. Wallpaper non-top down remains the existing 12-pixel horizontal-first axis lock and 72-pixel delete reveal.
- Preserve exactly three paced cache entries, native `lv_image_create()` / `lv_image_set_src()`, source-clear-before-release, and draw/delete/20 ms timeout frame retirement.
- Task alone changes committed Wallpaper identity. Controller alone posts BEGIN/COMMIT/STATUS/END. Runtime/View never post navigation or synthesize an old-item rollback.
- `APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY == 8U` is a transport bound. `WALLPAPER_NAVIGATION_QUEUE_CAPACITY == 32U` plus one active head is the independent 33-user-intent bound.
- Request IDs, gesture IDs, presentation generations, query nonces, timer identities, and 64-bit session epochs skip zero and use wrap-safe comparisons. Session epochs and timer identities never reset on page entry.
- COMMIT posting retries at 20 ms for three total attempts. Admission is 500 ms. STATUS posting retries at 20 ms for three total attempts and has a second 500 ms deadline. Queue expiry is 10000 ms. Task projection attempts are 1500 ms each, at most three. Presentation is 500 ms. Native settle remains 220 ms.
- BLE formats, repository/storage policy, rebind protocol, partition layout, board profiles, Launcher visuals, Settings content, unrelated apps, and full-flash/NVS/storage erasure are out of scope.
- Every implementation task begins RED, ends compiling GREEN, stages only its explicit file list, uses `git diff --cached --check`, commits once, then receives an independent specification review and a different independent quality review before the next task.

## File and ownership map

| File | Final responsibility |
| --- | --- |
| `components/app_events/include/eebadge/events/ui_command.h` | Pointer-free BEGIN/COMMIT/STATUS/END command ABI. |
| `components/app_events/include/eebadge/events/ui_state.h` | Committed selection, canonical receipt, repair projection, status answer ABI. |
| `components/app_events/include/eebadge/events/wallpaper_navigation.h` | Shared 25-byte canonical serializer/digest and enum/value validation. |
| `components/app_events/wallpaper_navigation.c` | Pure FNV-1a implementation; no queue, Task, or UI dependency. |
| `components/app_events/app_events.c` | Sole owner of the eight-value non-overwrite navigation queue. |
| `components/app/tasks/task_runtime.c` | Drains the dedicated lane FIFO and dispatches each value to Task once. |
| `components/app/tasks/task_wallpaper.*` | Session, committed identity, idempotent admission, receipt/query, normalized projection, watchdog. |
| `components/app/domain/wallpaper/wallpaper_state.*` | Projection-only carousel and preserved delete/radio/hold domain values. |
| `components/app/services/wallpaper/wallpaper_io_worker.c` | Repository-normalized requested/replacement result construction. |
| `components/ui/apps/wallpaper/wallpaper_navigation_session_closer.*` | Process-lifetime END retry and successor BEGIN gate. |
| `components/ui/apps/wallpaper/wallpaper_controller.*` | One active head, 32 FIFO intents, timers, uncertainty, anchor, preemption, tracing. |
| `components/ui/apps/wallpaper/wallpaper_runtime.*` | Cache/player/frame lifetime and pure item/neighbor lookup only. |
| `components/ui/apps/wallpaper/wallpaper_view.*` | Pointer tracking, local preview, elastic feedback, native settle, one presentation terminal. |
| `components/ui/ui.c` | State drain first, Runtime/Controller observation second, navigation tick last. |
| `tests/host/app_interaction_bindings_test.c` | Production-coupled two-contact, 2/3/4+ catalog, 20/33/34, preemption/lifecycle model. |
| `tests/architecture/wallpaper-single-owner-navigation.test.ps1` | Dependency direction, sole producers, capacities, constants, retired-token boundary. |
| `tools/parse_navigation_trace.py` | Strict hardware trace bijection/order/count parser. |

---

### Task 1: Add the ABI, durable lane, shared digest, session closer, and Task session/status scaffold

**Files:**
- Create: `esp32/components/app_events/include/eebadge/events/wallpaper_navigation.h`
- Create: `esp32/components/app_events/wallpaper_navigation.c`
- Create: `esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.h`
- Create: `esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.c`
- Create: `esp32/tests/host/wallpaper_navigation_session_closer_test.c`
- Create: `esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_command.h`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_state.h`
- Modify: `esp32/components/app_events/include/app_events.h`
- Modify: `esp32/components/app_events/app_events.c`
- Modify: `esp32/components/app_events/CMakeLists.txt`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.h`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.c`
- Modify: `esp32/components/app/tasks/task_wallpaper.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.c`
- Modify: `esp32/components/app/tasks/task_runtime.c`
- Modify: `esp32/components/app/tasks/task_runtime_command_router.c`
- Modify: `esp32/components/ui/CMakeLists.txt`
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/tests/host/app_events_test.c`
- Modify: `esp32/tests/host/fakes/fake_runtime.c`
- Modify: `esp32/tests/host/fakes/include/fake_runtime.h`
- Modify: `esp32/tests/host/wallpaper_catalog_task_test.c`
- Modify: `esp32/tests/host/task_runtime_command_router_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/architecture/component-layering.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-value-contract.test.ps1`

**Interfaces:**
- Consumes: current ABI versions 7/11, `app_events_init/deinit`, `task_wallpaper_handle_command`, and old navigation protocol unchanged.
- Produces: ABI versions 8/12; exact new command/state types below; `app_wallpaper_navigation_payload_digest(const app_ui_wallpaper_navigation_command_t *)`; `app_wallpaper_navigation_enqueue/take`; exact closer API; Task BEGIN/END/STATUS behavior. COMMIT is routed durably but remains unimplemented until Task 2.
- Compatibility: old NEXT/PREV/SELECT values, transition carousel fields, Runtime transaction symbols, and all old callers remain available and green.

- [ ] **Step 1: Write RED ABI, digest, and durable-lane tests**

In `app_events_test.c`, change version assertions to 8/12 and add these exact layout assertions:

```c
_Static_assert(sizeof(app_ui_wallpaper_navigation_session_command_t) == 8U, "session payload ABI");
_Static_assert(sizeof(app_ui_wallpaper_navigation_command_t) == 32U, "commit payload ABI");
_Static_assert(sizeof(app_ui_wallpaper_navigation_status_command_t) == 24U, "status payload ABI");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t, session_epoch) == 0U, "commit epoch offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t, source_item_id) == 8U, "commit source offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t, target_item_id) == 12U, "commit target offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t, source_catalog_revision) == 16U, "commit revision offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t, source_visible_index) == 20U, "commit source index offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t, target_visible_index) == 22U, "commit target index offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t, direction) == 24U, "commit direction offset");
_Static_assert(sizeof(app_ui_wallpaper_committed_selection_t) == 16U, "selection ABI");
_Static_assert(sizeof(app_ui_wallpaper_navigation_receipt_t) == 40U, "receipt ABI");
_Static_assert(sizeof(app_ui_wallpaper_projection_state_t) == 24U, "projection ABI");
_Static_assert(sizeof(app_ui_wallpaper_navigation_query_state_t) == 32U, "query ABI");
_Static_assert(sizeof(app_ui_wallpaper_navigation_state_t) == 120U, "navigation state ABI");
_Static_assert(offsetof(app_ui_wallpaper_state_t, navigation) == 328U, "navigation append offset");
_Static_assert(sizeof(app_ui_wallpaper_state_t) == 448U, "wallpaper state ABI");
_Static_assert(sizeof(app_ui_command_t) == 56U, "command ABI");
_Static_assert(sizeof(app_ui_msg_t) == 472U, "message ABI");
```

Add digest golden vectors and lane FIFO/full/invalid/lifecycle coverage:

```c
static void test_wallpaper_navigation_digest_vectors(void)
{
    app_ui_wallpaper_navigation_command_t a = {
        .session_epoch = 1U, .source_item_id = 1U, .target_item_id = 2U,
        .source_catalog_revision = 1U, .source_visible_index = 0U,
        .target_visible_index = 1U, .direction = 1,
    };
    assert(app_wallpaper_navigation_payload_digest(&a) == UINT32_C(0x6fee536a));
    app_ui_wallpaper_navigation_command_t b = {
        .session_epoch = UINT64_C(0x0102030405060708),
        .source_item_id = UINT32_C(0x11223344),
        .target_item_id = UINT32_C(0x55667788),
        .source_catalog_revision = UINT32_C(0x99aabbcc),
        .source_visible_index = UINT16_C(0x1234),
        .target_visible_index = UINT16_C(0xabcd), .direction = -1,
    };
    assert(app_wallpaper_navigation_payload_digest(&b) == UINT32_C(0x7a121514));
}

static app_ui_command_t navigation_command(app_ui_command_type_t type, uint32_t sequence)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.sequence = sequence;
    command.payload.wallpaper_navigation_session.session_epoch = 7U;
    if (type == APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT) {
        command.payload.wallpaper_navigation = (app_ui_wallpaper_navigation_command_t){
            .session_epoch = 7U, .source_item_id = 100U,
            .target_item_id = 101U, .source_catalog_revision = 9U,
            .source_visible_index = 0U, .target_visible_index = 1U,
            .direction = 1,
        };
    }
    return command;
}

static void test_wallpaper_navigation_lane_is_fifo_and_non_overwrite(void)
{
    fake_runtime_reset();
    app_ui_command_t command = navigation_command(APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN, 0U);
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_INVALID_STATE);
    assert(app_events_init() == ESP_OK);
    for (uint32_t i = 0U; i < APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY; ++i) {
        command = navigation_command(APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT, i + 1U);
        assert(app_wallpaper_navigation_enqueue(&command) == ESP_OK);
    }
    command.sequence = 99U;
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_NO_MEM);
    for (uint32_t i = 0U; i < APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY; ++i) {
        app_ui_command_t taken = {0};
        assert(app_wallpaper_navigation_take(&taken, 0U) == ESP_OK);
        assert(taken.sequence == i + 1U);
    }
    assert(app_wallpaper_navigation_take(&command, 0U) == ESP_ERR_TIMEOUT);
    command = navigation_command(APP_UI_CMD_WALLPAPER_NEXT_PAGE, 1U);
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_INVALID_ARG);
    assert(app_events_deinit() == ESP_OK);
    assert(app_wallpaper_navigation_take(&command, 0U) == ESP_ERR_INVALID_STATE);
}
```

Change existing lifecycle assertions from one queue per init/deinit to two. Add `fake_queue_fail_create_after(size_t successful_creates)` to the fake header/source; reset its budget to `SIZE_MAX`; make `xQueueCreate` return NULL before allocation once `s_queue_creates` reaches the budget. Add a case with budget 1 that proves navigation-queue creation returns `ESP_ERR_NO_MEM`, deletes the already-created UI queue, creates no event loop, and a later unrestricted init succeeds.

- [ ] **Step 2: Write RED Task session/status and closer tests**

In `wallpaper_catalog_task_test.c`, add a helper that calls `task_wallpaper_handle_command`, takes state, and asserts: BEGIN(11) echoes `active_session_epoch=11`; equal BEGIN is idempotent; older BEGIN and zero are rejected; STATUS for an unhandled `(session=11, request=41, digest=0x1234, nonce=7)` returns `APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED`; END(older) cannot close 11; END(11) clears it; BEGIN(12) succeeds. Assert `receipt.result == NONE`, `projection.status == NONE`, and all reserved bytes are zero.

In the new closer test, fake only `app_wallpaper_navigation_enqueue()` and drive these exact sequences:

```c
static void test_end_retry_gates_successor_begin(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_end(11U, 100U));
    assert(wallpaper_navigation_session_closer_request_begin(12U, 100U));
    assert(s_count == 1U && s_log[0].type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    wallpaper_navigation_session_closer_tick(119U);
    assert(s_count == 1U);
    wallpaper_navigation_session_closer_tick(120U);
    assert(s_count == 3U);
    assert(s_log[1].type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[2].type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    wallpaper_navigation_session_closer_observe_active(12U, 121U);
    assert(wallpaper_navigation_session_closer_get_state().phase == WALLPAPER_SESSION_CLOSER_IDLE);
}
```

Also test END and BEGIN exhaustion after exactly three attempts at `t, t+20, t+40`; 499/500 ms echo deadline; equal request idempotence; different ending/successor refusal; UNAVAILABLE retains diagnostics; and a late echo cannot silently re-enable the failed visit.

In host CMake add executable/custom run targets for `app_events_test`, `domain_models_test`, and the closer test so every later `*_run` command executes rather than only compiles:

```cmake
add_custom_target(app_events_test_run
    COMMAND $<TARGET_FILE:app_events_test> DEPENDS app_events_test)
add_custom_target(domain_models_test_run
    COMMAND $<TARGET_FILE:domain_models_test> DEPENDS domain_models_test)
add_executable(wallpaper_navigation_session_closer_test
    wallpaper_navigation_session_closer_test.c
    ${EEBADGE_PROJECT_ROOT}/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.c)
target_compile_features(wallpaper_navigation_session_closer_test PRIVATE c_std_11)
target_compile_options(wallpaper_navigation_session_closer_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_navigation_session_closer_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app_events/include
    ${EEBADGE_PROJECT_ROOT}/components/ui/apps/wallpaper)
add_custom_target(wallpaper_navigation_session_closer_test_run
    COMMAND $<TARGET_FILE:wallpaper_navigation_session_closer_test>
    DEPENDS wallpaper_navigation_session_closer_test)
```

- [ ] **Step 3: Run RED**

```powershell
cmake -S esp32/tests/host -B esp32/.cache/host-tests/app-events -G 'MinGW Makefiles' '-DEEBADGE_PROJECT_ROOT=C:/Users/landin/Desktop/kingham/EEBadge-fw-integration-main-dev/esp32'
cmake --build esp32/.cache/host-tests/app-events --target app_events_test wallpaper_catalog_task_test_run task_runtime_command_router_test_run
```

Expected: compile failures name the missing new structs, digest, lane functions, and closer API. The old tests must not be edited merely to suppress these failures.

- [ ] **Step 4: Add the exact command/state ABI and shared digest**

Append `APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN=27`, `APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END=28`, `APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT=29`, `APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS=30`, and `APP_UI_CMD_COUNT=31`; keep old values 4/5/6 through Task 4 and set `APP_UI_COMMAND_VERSION 8U`. Add these exact payloads and union members:

```c
typedef struct { uint64_t session_epoch; }
    app_ui_wallpaper_navigation_session_command_t;
typedef struct {
    uint64_t session_epoch;
    uint32_t source_item_id;
    uint32_t target_item_id;
    uint32_t source_catalog_revision;
    uint16_t source_visible_index;
    uint16_t target_visible_index;
    int8_t direction;
    uint8_t reserved[7];
} app_ui_wallpaper_navigation_command_t;
typedef struct {
    uint64_t session_epoch;
    uint32_t request_sequence;
    uint32_t payload_digest;
    uint32_t query_nonce;
    uint8_t reserved[4];
} app_ui_wallpaper_navigation_status_command_t;

/* app_ui_command_payload_t members */
app_ui_wallpaper_navigation_session_command_t wallpaper_navigation_session;
app_ui_wallpaper_navigation_command_t wallpaper_navigation;
app_ui_wallpaper_navigation_status_command_t wallpaper_navigation_status;
```

Set `APP_UI_MSG_VERSION 12U`, add these exact navigation enums and records, append `app_ui_wallpaper_navigation_state_t navigation;` to `app_ui_wallpaper_state_t`, and keep old carousel transition fields until Task 5:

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
typedef enum {
    APP_UI_WALLPAPER_PROJECTION_NONE = 0,
    APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT,
    APP_UI_WALLPAPER_PROJECTION_READY,
    APP_UI_WALLPAPER_PROJECTION_DEGRADED,
} app_ui_wallpaper_projection_status_t;
typedef struct {
    uint32_t generation, item_id, catalog_revision;
    uint16_t visible_index;
    uint8_t reason, reserved;
} app_ui_wallpaper_committed_selection_t;
typedef struct {
    uint64_t session_epoch;
    uint32_t request_sequence, payload_digest, target_item_id;
    uint32_t observed_request_sequence, observed_payload_digest;
    uint16_t target_visible_index;
    int8_t direction;
    uint8_t projecting, result, reason, observed_reason, reserved;
} app_ui_wallpaper_navigation_receipt_t;
typedef struct {
    uint32_t generation, navigation_request_sequence;
    uint32_t worker_request_sequence, catalog_revision, current_item_id;
    uint16_t current_visible_index;
    uint8_t status, reason;
} app_ui_wallpaper_projection_state_t;
typedef struct {
    uint64_t session_epoch;
    uint32_t query_nonce, request_sequence;
    uint32_t requested_digest, canonical_digest;
    uint8_t result, reason, reserved[2];
} app_ui_wallpaper_navigation_query_state_t;
typedef struct {
    uint64_t active_session_epoch;
    app_ui_wallpaper_committed_selection_t selection;
    app_ui_wallpaper_navigation_receipt_t receipt;
    app_ui_wallpaper_projection_state_t projection;
    app_ui_wallpaper_navigation_query_state_t query;
} app_ui_wallpaper_navigation_state_t;
```

Create this shared API:

```c
/* wallpaper_navigation.h */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "eebadge/events/ui_command.h"

uint32_t app_wallpaper_navigation_payload_digest(
    const app_ui_wallpaper_navigation_command_t *payload);
bool app_wallpaper_navigation_command_payload_valid(
    const app_ui_wallpaper_navigation_command_t *payload);
```

Implement the digest by explicitly appending 8/4/4/4/2/2/1 little-endian bytes and applying FNV-1a initial `2166136261U`, multiplier `16777619U`; never hash a C struct or padding. Validation requires nonzero epoch/item IDs/revision, direction exactly -1/+1, all seven reserved bytes zero, and indices not `UINT16_MAX`.

- [ ] **Step 5: Implement the app_events-owned durable queue and Task Runtime drain**

Declare this public boundary in `app_events.h`:

```c
#define APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY 8U
esp_err_t app_wallpaper_navigation_enqueue(const app_ui_command_t *command);
esp_err_t app_wallpaper_navigation_take(
    app_ui_command_t *command, uint32_t ticks_to_wait);
```

Add `static QueueHandle_t s_wallpaper_navigation_queue;` in `app_events.c`; create it after `s_ui_queue`, clean both on every partial init failure, delete it in deinit, and validate type/app/version/size/payload before `xQueueSend(..., 0)`. `ESP_OK` means a complete value copy; full is `ESP_ERR_NO_MEM`; invalid is `ESP_ERR_INVALID_ARG`; unavailable is `ESP_ERR_INVALID_STATE`.

In `task_runtime.c`, before all normal/overwrite mailbox drains on every tick:

```c
while (app_wallpaper_navigation_take(&command, 0U) == ESP_OK) {
    (void)task_wallpaper_handle_command(&s_wallpaper, &command, now_ms);
}
```

Do not create another Task queue and do not route these four types through `command_event_handler`. In `task_runtime_command_router.c`, return false for the four dedicated-lane types before selecting a sink.

- [ ] **Step 6: Implement Task session/status scaffold and the process-lifetime closer**

Add `app_ui_wallpaper_navigation_state_t navigation;` to `wallpaper_state_t`, initialize every enum/invalid index/reserved field explicitly, and copy it unchanged in `task_wallpaper_take_state`. Define and use these private signatures:

```c
static bool handle_navigation_begin(task_wallpaper_t *task,
    const app_ui_wallpaper_navigation_session_command_t *session);
static bool handle_navigation_end(task_wallpaper_t *task,
    const app_ui_wallpaper_navigation_session_command_t *session);
static bool handle_navigation_status(task_wallpaper_t *task,
    const app_ui_wallpaper_navigation_status_command_t *status);
```

BEGIN accepts only nonzero newer/equal epochs; END clears only exact active epoch; STATUS emits the exact query nonce and MATCH/NOT_HANDLED/DIGEST_CONFLICT/SESSION_MISMATCH without altering a canonical receipt. COMMIT still returns false in Task 1.

Create the closer header with exactly the approved enum, state struct, and six signatures. Its `.c` owns one static state plus one process-lifetime monotonic timer counter, uses only `app_wallpaper_navigation_enqueue`, performs attempts at 0/20/40 ms, starts the 500 ms echo deadline only after BEGIN enqueue success, and never posts successor BEGIN before END success/exhaustion. Add the closer source to the UI component and call `wallpaper_navigation_session_closer_init()` once near the start of `ui_init()`; do not include `task_runtime.h` or any app-private header.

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
    uint64_t ending_epoch, successor_epoch, timer_identity, next_due_ms;
    uint8_t attempts, reserved[7];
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

- [ ] **Step 7: Add architecture and value gates, then run GREEN**

The new architecture gate must prove:

```powershell
$events = Get-Content -Raw "$projectRoot/components/app_events/app_events.c"
$eventsHeader = Get-Content -Raw "$projectRoot/components/app_events/include/app_events.h"
$runtime = Get-Content -Raw "$projectRoot/components/app/tasks/task_runtime.c"
$router = Get-Content -Raw "$projectRoot/components/app/tasks/task_runtime_command_router.c"
$ui = (Get-ChildItem "$projectRoot/components/ui" -Recurse -File -Include *.c,*.h | % { Get-Content -Raw $_.FullName }) -join "`n"
if ($eventsHeader -notmatch 'APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY\s+8U' -or
    $events -notmatch 'xQueueCreate\s*\(\s*APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY' -or
    $events -match 'xQueueOverwrite') { throw 'Durable navigation lane ownership/capacity regressed' }
if ($runtime -notmatch 'app_wallpaper_navigation_take' -or
    $router -match 'case\s+APP_UI_CMD_WALLPAPER_NAVIGATION_' -or
    $ui -match '#\s*include\s*[<"](?:task_wallpaper|task_runtime)\.h[>"]') {
    throw 'Navigation lane crossed the app_events boundary'
}
```

Extend `wallpaper-value-contract.test.ps1` for versions 8/12, exact sizes/offsets, pointer-free records, enum ranges, reserved bytes, digest vectors, and old compatibility fields still present. Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_events_test_run wallpaper_navigation_session_closer_test_run wallpaper_catalog_task_test_run task_runtime_command_router_test_run domain_models_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/component-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-value-contract.test.ps1
```

Expected: all exit 0; queue create/delete counts account for both app_events queues; BEGIN/END/STATUS are FIFO and never enter esp-event overwrite/normal lanes; all legacy focused tests remain green.

- [ ] **Step 8: Commit and review Task 1**

```powershell
git add -- esp32/components/app_events/include/eebadge/events/wallpaper_navigation.h esp32/components/app_events/wallpaper_navigation.c esp32/components/app_events/include/eebadge/events/ui_command.h esp32/components/app_events/include/eebadge/events/ui_state.h esp32/components/app_events/include/app_events.h esp32/components/app_events/app_events.c esp32/components/app_events/CMakeLists.txt esp32/components/app/domain/wallpaper/wallpaper_state.h esp32/components/app/domain/wallpaper/wallpaper_state.c esp32/components/app/tasks/task_wallpaper.h esp32/components/app/tasks/task_wallpaper.c esp32/components/app/tasks/task_runtime.c esp32/components/app/tasks/task_runtime_command_router.c esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.h esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.c esp32/components/ui/CMakeLists.txt esp32/components/ui/ui.c esp32/tests/host/app_events_test.c esp32/tests/host/fakes/fake_runtime.c esp32/tests/host/fakes/include/fake_runtime.h esp32/tests/host/wallpaper_navigation_session_closer_test.c esp32/tests/host/wallpaper_catalog_task_test.c esp32/tests/host/task_runtime_command_router_test.c esp32/tests/host/CMakeLists.txt esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1 esp32/tests/architecture/component-layering.test.ps1 esp32/tests/architecture/wallpaper-value-contract.test.ps1
git diff --cached --check
git commit -m "feat(events): add durable wallpaper navigation protocol"
```

Review gate: spec reviewer checks all ABI offsets, lane return semantics/order, session closer exhaustion/echo, and UI-to-app dependency direction. Quality reviewer checks partial-init cleanup, equal/older epochs, digest serialization, zero reserved bytes, and that no old production caller changed.

---

### Task 2: Make Task authoritative and normalize every worker projection

**Files:**
- Modify: `esp32/components/app/tasks/task_wallpaper.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.c`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.h`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.c`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_io_worker.c`
- Modify: `esp32/tests/host/wallpaper_catalog_task_test.c`
- Modify: `esp32/tests/host/domain_models_test.c`
- Modify: `esp32/tests/host/wallpaper_transfer_service_test.c`
- Modify: `esp32/tests/architecture/wallpaper-capacity-worker.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-value-contract.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1`

**Interfaces:**
- Consumes: Task 1 command/state ABI, shared digest, durable delivery, session/status scaffold.
- Produces: exact `task_wallpaper_normalized_projection_result_t`; atomic COMMIT admission; canonical immutable receipt/query; independent repair projection; normalized replacement table; 1500 ms/three-attempt watchdog; worker session/request/generation fences.
- Compatibility: old NEXT/PREV/SELECT remains isolated. It cannot overlap a new projection; on old SELECT completion it mirrors carousel current to committed selection but leaves receipt `NONE`.

- [ ] **Step 1: Write RED admission, duplicate, status, and watchdog tests**

Add these functions in `wallpaper_catalog_task_test.c`:

```c
static app_ui_command_t nav_commit(uint64_t session, uint32_t sequence,
                                   uint32_t source, uint16_t source_index,
                                   uint32_t target, uint16_t target_index,
                                   int8_t direction, uint32_t revision)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT);
    command.sequence = sequence;
    command.payload.wallpaper_navigation = (app_ui_wallpaper_navigation_command_t){
        .session_epoch = session, .source_item_id = source,
        .target_item_id = target, .source_catalog_revision = revision,
        .source_visible_index = source_index,
        .target_visible_index = target_index, .direction = direction,
    };
    return command;
}

static void fill_slot(app_ui_wallpaper_slot_t *slot,
                      uint32_t item_id, uint16_t visible_index)
{
    memset(slot, 0, sizeof(*slot));
    slot->valid = 1U;
    slot->visible_index = visible_index;
    slot->item.item_id = item_id;
    slot->item.available = 1U;
    slot->item.kind = APP_UI_WALLPAPER_ITEM_BUILT_IN;
    slot->item.media_kind = APP_UI_WALLPAPER_MEDIA_STATIC;
}

static task_wallpaper_normalized_projection_result_t normalized_ring(
    const task_wallpaper_worker_command_t *request, uint32_t revision,
    uint32_t previous, uint32_t current, uint32_t next,
    uint16_t current_index, uint16_t total)
{
    task_wallpaper_normalized_projection_result_t result = {
        .worker_request_sequence = request->request_sequence,
        .projection_generation = request->projection_generation,
        .validated_catalog_revision = revision,
        .requested_item_id = request->item_id,
        .selected_item_id = current,
        .requested_former_visible_index = request->selected_visible_index,
        .selected_visible_index = current_index,
        .replacement_visible_index = UINT16_MAX,
        .total_count = total, .custom_capacity = 8U,
        .normalization_reason = TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM,
    };
    fill_slot(&result.previous, previous,
              (uint16_t)((current_index + total - 1U) % total));
    fill_slot(&result.current, current, current_index);
    fill_slot(&result.next, next, (uint16_t)((current_index + 1U) % total));
    return result;
}
```

Write cases for valid COMMIT: state is immediately `ACCEPTED/projecting=1`, committed identity/generation changes before worker final, and one LOAD command carries navigation request/projection/worker identities. Exact duplicate republishes without worker work; same sequence/different digest fills `observed_*` conflict without changing canonical receipt; stale source/revision/session/busy/delete/reservation failure produces terminal REJECTED and unchanged selection.

Drive deadlines at 1499/1500 ms: latest final available at 1500 wins; absence creates attempts 2 and 3 with new worker sequences; third expiry publishes immutable DEGRADED while retaining target; late exhausted final is ignored; a later explicit catalog request creates a repair projection READY without changing DEGRADED receipt; STATUS MATCH before/after repair returns identical digest/result/reason.

- [ ] **Step 2: Write RED normalized replacement/invalidation matrix**

In `wallpaper_transfer_service_test.c` (which includes the real worker), directly call the worker's LOAD path for catalogs of 0/2/3/5 items and assert the exact result:

- requested present => `REQUESTED_ITEM`, replacement `0/UINT16_MAX`;
- requested removed, former index in range => `REPLACED_AT_FORMER_INDEX`;
- former index beyond end => `REPLACED_AT_LAST_INDEX`;
- empty => ids 0, both indices `UINT16_MAX`, invalid zeroed slots, `EMPTY`;
- previous/current/next are exact modulo identities/indices and `validated_catalog_revision` is the repository revision.

In `wallpaper_catalog_task_test.c`, cover every approved invalidation table row at NONE/APPLIED, ACCEPTED, and DEGRADED. Assert selection generation stays stable for identity-preserving revision/reorder, increments for reserve/delete/reset replacement with the exact reason, ACCEPTED becomes DEGRADED/TARGET_REPLACED, and malformed/stale normalization never installs a ghost target.

- [ ] **Step 3: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_catalog_task_test_run domain_models_test_run wallpaper_transfer_service_test_run
```

Expected: compile fails on missing normalized result fields and Task navigation ownership; after declarations alone, behavioral assertions fail because old Task changes selection through transition MOVE/SELECT.

- [ ] **Step 4: Add exact normalized command/result and structural validator**

Replace `task_wallpaper_catalog_result_t` with this exact result:

```c
typedef enum {
    TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM = 0,
    TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX,
    TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX,
    TASK_WALLPAPER_NORMALIZATION_EMPTY,
} task_wallpaper_normalization_reason_t;
typedef struct {
    uint32_t worker_request_sequence, projection_generation;
    uint32_t validated_catalog_revision, requested_item_id;
    uint32_t selected_item_id, replacement_item_id;
    uint16_t requested_former_visible_index, selected_visible_index;
    uint16_t replacement_visible_index, total_count, custom_capacity;
    uint8_t normalization_reason, reserved;
    app_ui_wallpaper_slot_t previous, current, next;
} task_wallpaper_normalized_projection_result_t;
```

Extend `task_wallpaper_worker_command_t` with exact fields:

```c
uint32_t request_sequence;              /* worker attempt identity */
uint32_t projection_generation;         /* independent projection identity */
uint32_t navigation_request_sequence;   /* zero for non-navigation repair */
uint16_t selected_visible_index;        /* requested former index */
```

Keep `catalog_epoch`, `radio_epoch`, `type`, and `item_id`. The worker chooses requested identity, else former index, else last index, and fills the exact normalized struct. Task validates epoch, projection generation, latest worker request, reason/identity/index relationship, zero reserved, total/custom bounds, nonempty current, and exact modulo slots before installing anything.

- [ ] **Step 5: Implement committed selection, canonical receipt, query, and atomic admission**

Add these Task constants/private fields:

```c
#define TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS 1500U
#define TASK_WALLPAPER_NAV_PROJECTION_MAX_ATTEMPTS 3U

uint64_t navigation_projection_started_ms;
uint32_t navigation_projection_requested_item_id;
uint32_t navigation_projection_exhausted_worker_sequence;
uint16_t navigation_projection_requested_former_index;
uint8_t navigation_projection_attempts;
```

Admission first validates session, size/version/reserved/direction/digest, source generation/revision/identity/index, modulo target slot, delete/IO state, no projection in flight, and one command slot. Only then, in one non-failing block: record receipt/digest; increment selection generation with NAVIGATION; store committed target atomically; enqueue LOAD; increment projection generation; set IN_FLIGHT; publish `ACCEPTED/projecting=1`; mark dirty. Every failed check emits a named REJECTED receipt without changing selection. Exact duplicates only dirty/republish; conflicts populate observed proof and never replace the canonical digest.

Task drains all worker results before evaluating watchdogs. Valid target final publishes carousel projection plus `APPLIED/projecting=0`; replacement final publishes DEGRADED/TARGET_REPLACED, installs worker-owned replacement and a new selection generation; third timeout publishes DEGRADED/WORKER_TIMEOUT and advances/fences the exhausted worker identity. Repairs mutate only `projection`, never a terminal receipt.

- [ ] **Step 6: Isolate the old compatibility path and complete invalidation behavior**

Guard old `navigate()`/`select_item()` against any new IN_FLIGHT projection. When the old compatibility path's normalized final completes, mirror current identity/index/revision into committed selection and increment generation only if identity changed; keep receipt NONE and projection READY. Route upload commit, reserve eviction, reorder, delete refresh, and factory reset through the same normalized projection path and exact approved replacement table; Controller never chooses a replacement.

- [ ] **Step 7: Run GREEN and architecture gates**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_catalog_task_test_run domain_models_test_run wallpaper_transfer_service_test_run app_interaction_bindings_test_run wallpaper_owner_test_run wallpaper_io_reset_guard_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-capacity-worker.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-value-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
```

Expected: immediate ACCEPTED, one immutable terminal, exact retry timing/priority, normalized replacement only from worker proof, no COMMIT from UI yet, and every old Controller test still green.

- [ ] **Step 8: Commit and review Task 2**

```powershell
git add -- esp32/components/app/tasks/task_wallpaper.h esp32/components/app/tasks/task_wallpaper.c esp32/components/app/domain/wallpaper/wallpaper_state.h esp32/components/app/domain/wallpaper/wallpaper_state.c esp32/components/app/services/wallpaper/wallpaper_io_worker.c esp32/tests/host/wallpaper_catalog_task_test.c esp32/tests/host/domain_models_test.c esp32/tests/host/wallpaper_transfer_service_test.c esp32/tests/architecture/wallpaper-capacity-worker.test.ps1 esp32/tests/architecture/wallpaper-value-contract.test.ps1 esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
git diff --cached --check
git commit -m "feat(app): make wallpaper selection task-owned"
```

Review gate: spec reviewer maps every admission condition, receipt transition, deadline priority, and invalidation-table row. Quality reviewer attacks queue reservation rollback, duplicate/conflict proof, malformed modulo slots, late exhausted results, atomics, and compatibility/new-path mutual exclusion.

---

### Task 3: Add final Runtime pure lookup and View local-presentation APIs beside compatibility

**Files:**
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_surface.c`
- Modify: `esp32/tests/host/wallpaper_runtime_test.c`
- Modify: `esp32/tests/host/wallpaper_surface_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1`

**Interfaces:**
- Consumes: Task 2 authoritative state while the old Controller remains the production caller.
- Produces: exact Runtime neighbor enum/record and `resolve_neighbor/resolve_item`; exact preview/release/presentation/preempt types; exact final callback table; queued-presentation/cancel API; generation-fenced terminal callback.
- Compatibility: append final callbacks while retaining `swipe_begin`, `transition_complete`, `transition_cancel`, semantic ACK, View ACK timer, Runtime move/transition phases, and fallback SELECT solely for the unchanged old Controller/tests.

- [ ] **Step 1: Write RED pure-lookup tests**

In `wallpaper_runtime_test.c`, load/warm a 3-slot projection and call `wallpaper_runtime_resolve_neighbor()` for -1/+1 and `resolve_item()` for current. Snapshot the entire Runtime byte/value observables before/after and assert no command, allocation, timer, cache generation, player, phase, or descriptor ownership changes. Add LOADING, FAILED, UNAVAILABLE, two-item equal-neighbor/different-direction, stale anchor, and obscured cases. READY must return non-NULL descriptor plus item, revision, cache generation, visible index, direction.

- [ ] **Step 2: Write RED View presentation tests**

In `app_interaction_bindings_test.c`, build View with only the new callbacks populated. Test a qualifying release calls `navigation_release` exactly once with nonzero gesture/presentation IDs; below 80 px calls none; DEFERRED caps elastic offset at 40 and recenters; queued presentation runs one 220 ms native slide; a second press promotes an already committed shown neighbor and emits `INTERRUPTED_PROMOTED`, never transition_cancel; old captured animation completion is ignored; synchronous construction failure returns false; cancel returns exactly one terminal and suppresses late async completion.

- [ ] **Step 3: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_runtime_test_run wallpaper_surface_test_run app_interaction_bindings_test_run
```

Expected: compile fails for the exact new public types/functions while all old interfaces still exist.

- [ ] **Step 4: Publish the exact final Runtime and View interfaces**

Replace the old three-field Runtime neighbor typedef and add these exact declarations:

```c
typedef enum {
    WALLPAPER_RUNTIME_NEIGHBOR_READY = 0,
    WALLPAPER_RUNTIME_NEIGHBOR_LOADING,
    WALLPAPER_RUNTIME_NEIGHBOR_FAILED,
    WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE,
} wallpaper_runtime_neighbor_result_t;
typedef struct {
    const lv_image_dsc_t *descriptor;
    uint32_t item_id, catalog_revision, cache_generation;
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

Add these exact View declarations:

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
    uint32_t gesture_id, presentation_generation;
    wallpaper_runtime_neighbor_t target;
} wallpaper_view_navigation_presentation_t;
```

Prepend these fields to `wallpaper_view_callbacks_t` and keep the old three navigation fields after them only through Task 4:

```c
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
    wallpaper_navigation_presentation_result_t result, void *context);
```

Publish:

```c
bool wallpaper_view_present_queued(
    const wallpaper_view_navigation_presentation_t *presentation);
wallpaper_navigation_presentation_result_t
wallpaper_view_cancel_navigation_presentation(
    wallpaper_navigation_preempt_reason_t reason);
```

- [ ] **Step 5: Implement pure lookup without transaction side effects**

`resolve_item` searches the three accepted projected slots, maps cache entry state to READY/LOADING/FAILED, and returns UNAVAILABLE if no exact projected identity. `resolve_neighbor` validates anchor identity/index/revision against the accepted projection, calculates modulo index from total count and direction, requires the requested slot to exist in the three-slot projection, then delegates descriptor state lookup. Both are `const`, allocate/post/start nothing, and do not invoke fallback.

- [ ] **Step 6: Implement isolated local presentation state**

Add View-only `gesture_id`, `presentation_generation`, `settle_generation`, target descriptor/identity, and one terminal-seen flag. Zero is skipped. New callbacks never call old transition callbacks. Deferred drag binds no fabricated source, caps at 40 px, and recenters. `wallpaper_view_present_queued()` binds the supplied Runtime-owned descriptor and starts the normal 220 ms generation-fenced native slide. Cancellation invalidates the async generation and returns the synchronous terminal result exactly once. Keep delete/hold/preview and source lifetime unchanged.

- [ ] **Step 7: Run GREEN and compatibility gate**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_runtime_test_run wallpaper_surface_test_run app_interaction_bindings_test_run home_navigation_test_run wallpaper_rebind_modal_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
```

Expected: direct final API tests pass; old Controller still emits only old commands and remains green; new lookup tests prove zero side effects; architecture gate records compatibility as Task 5 debt rather than claiming single ownership early.

- [ ] **Step 8: Commit and review Task 3**

```powershell
git add -- esp32/components/ui/apps/wallpaper/wallpaper_runtime.h esp32/components/ui/apps/wallpaper/wallpaper_runtime.c esp32/components/ui/apps/wallpaper/wallpaper_view.h esp32/components/ui/apps/wallpaper/wallpaper_view.c esp32/components/ui/apps/wallpaper/wallpaper_surface.c esp32/tests/host/wallpaper_runtime_test.c esp32/tests/host/wallpaper_surface_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
git diff --cached --check
git commit -m "feat(ui): add single-owner wallpaper presentation APIs"
```

Review gate: spec reviewer checks exact signatures and local visual semantics. Quality reviewer checks `const` lookup purity, descriptor lifetime, exact-once terminal, old/new callback isolation, allocation failure, generation wrap/late callbacks, and no production caller switch yet.

---

### Task 4: Atomically switch Controller and View to the 1+32 serializer

**Files:**
- Create: `esp32/tools/parse_navigation_trace.py`
- Create: `esp32/tests/workflow/navigation-trace-parser.test.ps1`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/components/ui/pages/ui_global_settings_bridge.c`
- Modify: `esp32/components/ui/pages/ui_wallpaper_rebind_modal.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/wallpaper_rebind_modal_test.c`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1`

**Interfaces:**
- Consumes: Task 2 command/receipt/projection, Task 3 pure lookup/local presentation, Task 1 closer/lane.
- Produces: exact active-head/intent/visit enums and records; `WALLPAPER_NAVIGATION_QUEUE_CAPACITY 32U`; exact preempt/modal/tick APIs; sole production COMMIT producer; state-first/tick-last ordering; bounded traces/parser.
- Compatibility: dormant old Runtime/Task/View symbols remain compiled only for focused legacy tests until Task 5. No firmware caller reaches them after this commit.

- [ ] **Step 1: Write the production-coupled RED model before changing production**

Extend `app_interaction_bindings_test.c`'s existing real Task/Controller/Runtime/View/Surface fixture with an eight-value fake `app_wallpaper_navigation_enqueue` lane and helpers `navigation_pump_lane_to_task`, `navigation_publish_task_state`, and `navigation_deliver_normalized_final`. Do not mock Controller, Runtime, View, or Task.

Add these named cases and runner calls:

```c
test_navigation_two_contact_topological_orders();
test_navigation_catalog_size_matrix_twenty_releases();
test_navigation_capacity_thirty_three_and_rejects_thirty_four();
test_navigation_deadline_and_uncertainty_matrix();
test_navigation_preemption_invalidation_and_reentry_matrix();
```

The two-contact model enumerates second press/release before admission, between ACCEPTED/final, and after final; animation completion before/after each; equal duplicate/stale state at every boundary; and late captured animation completion. Each order asserts no old-item post, one request per qualifying release, terminal Task receipt, exact presentation terminal, and empty/explicitly-unposted queue.

The catalog matrix runs sizes 2, 3, 4, and 7 with 20 same-direction and 20 alternating releases. Worker finals are held after release counts 1/2/3/20. It asserts the modulo model, exactly 20 Task APPLIED, no projection, Controller IDLE/empty, Runtime no navigation phase, and centered interactive View.

The overflow matrix holds finals, admits releases 1..33 FIFO, requires release 34 `REJECTED_FULL` with no lane command/presentation, then resumes and applies all 33 for same and alternating directions.

- [ ] **Step 2: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_interaction_bindings_test_run wallpaper_rebind_modal_test_run
```

Expected: the phase-3 order deterministically enters old `CANCEL_POSTED`; later releases stop, and 1+32/status/session APIs are absent.

- [ ] **Step 3: Add exact Controller serializer values and counters**

Add these exact head/visit/intent/active-head types:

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
    uint64_t session_epoch, release_ms;
    uint32_t gesture_id, predecessor_gesture_id;
    uint32_t selection_generation, catalog_revision, anchor_item_id;
    uint16_t anchor_visible_index;
    int8_t direction;
    uint8_t preview_result;
    uint32_t presentation_generation;
    uint8_t presentation_result, presentation_terminal_seen;
    uint8_t reserved[2];
} wallpaper_navigation_intent_t;
typedef struct {
    wallpaper_navigation_intent_t intent;
    wallpaper_navigation_head_phase_t phase;
    uint32_t request_sequence, payload_digest, query_nonce;
    uint32_t presentation_generation;
    uint8_t post_attempts, status_post_attempts;
    uint8_t presentation_terminal_seen, presentation_result;
} wallpaper_navigation_active_head_t;
```

Add these exact constants:

```c
#define WALLPAPER_NAVIGATION_QUEUE_CAPACITY 32U
#define WALLPAPER_NAVIGATION_POST_RETRY_MS 20U
#define WALLPAPER_NAVIGATION_POST_MAX_ATTEMPTS 3U
#define WALLPAPER_NAVIGATION_ADMISSION_MS 500U
#define WALLPAPER_NAVIGATION_STATUS_RETRY_MS 20U
#define WALLPAPER_NAVIGATION_STATUS_MAX_ATTEMPTS 3U
#define WALLPAPER_NAVIGATION_STATUS_DEADLINE_MS 500U
#define WALLPAPER_NAVIGATION_QUEUE_DEADLINE_MS 10000U
#define WALLPAPER_NAVIGATION_PRESENTATION_DEADLINE_MS 500U
```

Controller state contains one active head, a 32-entry circular FIFO with count/head/tail, process-lifetime epoch/request/query/timer counters, authoritative presentation anchor, unresolved immutable diagnostic, and saturating qualified/submitted/queued/rejected/task/presented counters. Static assert `sizeof(wallpaper_navigation_intent_t) == 48U` and FIFO bytes 1536.

Have `wallpaper_controller.h` include `wallpaper_view.h` for `wallpaper_navigation_preempt_reason_t`, then publish these exact Controller signatures:

```c
void wallpaper_controller_preempt_navigation(
    wallpaper_navigation_preempt_reason_t reason);
bool wallpaper_controller_prepare_modal_preemption(void);
void wallpaper_controller_navigation_tick(uint64_t now_ms);
```

- [ ] **Step 4: Integrate session closer and implement preview/release admission**

Build allocates a new nonzero session epoch and calls closer `request_begin`; horizontal input remains blocked until an exact active-session echo is observed. Leave rejects unposted entries, terminalizes local View presentation, hands END to closer after all successful visit lane posts, then destroys immediately. New B waits behind A END/BEGIN ordering and an accepted A projection.

`navigation_preview` reads only Runtime pure lookup and returns READY, DEFERRED only behind a valid predecessor whose target lies outside the old three-slot projection, or REJECTED. `navigation_release` validates session/gesture/preview/delete/mode, synchronously returns SUBMITTED_READY, QUEUED_READY, QUEUED_DEFERRED, or exact rejection, never guesses a deferred target, and records predecessor gesture plus generation/revision/anchor.

- [ ] **Step 5: Implement POSTING/ADMISSION/PROJECTION/PRESENTATION/UNCERTAIN exactly**

Use the approved transition table verbatim. Allocate target identity only when the head is resolvable against the latest authoritative projection. POSTING retries only `ESP_ERR_NO_MEM`; invalid arg/state is terminal local proof. Successful post starts admission. A matching receipt drives ACCEPTED/APPLIED/REJECTED/DEGRADED. Admission timeout clears queued intents and runs exact STATUS query; only NOT_HANDLED proves uncommitted; conflict/mismatch/exhaustion/second timeout stores unresolved diagnostic and fences the visit.

APPLIED advances the anchor but does not drain until the matching presentation terminal. Retain early terminals by session/gesture/presentation generation. QUEUED_READY never presents twice; QUEUED_DEFERRED calls `wallpaper_view_present_queued` only after APPLIED and descriptor READY. Loading waits under the 500 ms presentation watchdog; failure/allocation maps ALLOCATION_FAILED; timeout generation-cancels and maps TIMEOUT_RECOVERED.

At each 10000 ms queue deadline, make one last pure READY resolution first. At each 500 ms presentation deadline, consume an already recorded acknowledgement first. Expiry/rejection removes the named entry and all descendants whose predecessor chain is no longer provable.

- [ ] **Step 6: Switch View active callbacks atomically and remove all production rollback calls**

Replace the Controller callback table with only the final callbacks. View crossing 12 px asks pure preview; release below 80 is local recenter; qualifying release calls navigation_release once. New press during committed settle promotes local cover and acknowledges interruption; it never calls a cancel business callback. Delete/hold/preview callbacks remain.

Controller no longer calls `wallpaper_runtime_move`, `wallpaper_runtime_transition`, posts old navigation, reads Runtime transaction phase, or interprets `transition_active/target_selected`. Runtime state reconciliation may defer descriptor replacement during View interaction, but Controller observes typed navigation receipt immediately.

- [ ] **Step 7: Rework Settings, modal, delete, leave, and UI poll ordering**

Settings calls `wallpaper_controller_preempt_navigation(WALLPAPER_NAV_PREEMPT_SETTINGS)` before obscuring. Rebind prepare calls `wallpaper_controller_preempt_navigation(WALLPAPER_NAV_PREEMPT_REBIND_MODAL)`, then waits only for the existing strictly-newer DELETE_CLOSE barrier; remove move-cancel retries/phase inspection. Delete preempts queued unposted intents, then reveals only when head IDLE, FIFO empty, Task delete CLOSED/idle. Leave uses LEAVE preemption and closer handoff.

In `ui_poll_timer`, drain and route every state first; allow Runtime/controller observers to reconcile second; then call:

```c
wallpaper_navigation_session_closer_tick((uint64_t)esp_timer_get_time() / 1000U);
wallpaper_controller_navigation_tick((uint64_t)esp_timer_get_time() / 1000U);
```

No timer callback directly mutates Task selection.

- [ ] **Step 8: Add trace production and strict parser**

Emit the six approved `EEBADGE_NAV_*` formats exactly at ownership boundaries. Saturate counters. Delay PRESENT logging until request is assigned. Equal duplicate state does not log twice. Summary is emitted at visit terminal and after an explicit test diagnostic request.

Implement `parse_navigation_trace.py` with arguments `--input`, `--qualified`, `--applied`, `--rejected`. It parses IDs/digests, requires contiguous unique gestures, one GESTURE each, rejected gestures with no later line, one-to-one ordered SUBMIT->ACCEPTED->APPLIED->PRESENT for applied gestures, and exact final summary with degraded/rejected/pending zero. Workflow fixtures include normal 20 PASS, overflow 34/33/1 PASS, duplicate TASK fail, missing PRESENT fail, rejected-with-SUBMIT fail, reordered request fail, and cosmetically correct final item with missing gesture fail.

- [ ] **Step 9: Run GREEN model, focused tests, workflow, and architecture gates**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_interaction_bindings_test_run wallpaper_catalog_task_test_run wallpaper_runtime_test_run wallpaper_surface_test_run wallpaper_rebind_modal_test_run global_settings_sheet_test_run gesture_arena_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/workflow/navigation-trace-parser.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
```

Expected: all two-contact orders and 2/3/4/7-item 20-release cases pass; 33 FIFO entries preserve order and 34 rejects; deadline/preemption/reentry matrices converge; production Controller is the only COMMIT producer; production View/Runtime contain no old navigation call site.

- [ ] **Step 10: Commit and review Task 4**

```powershell
git add -- esp32/tools/parse_navigation_trace.py esp32/tests/workflow/navigation-trace-parser.test.ps1 esp32/components/ui/apps/wallpaper/wallpaper_controller.h esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/components/ui/apps/wallpaper/wallpaper_view.c esp32/components/ui/ui.c esp32/components/ui/pages/ui_global_settings_bridge.c esp32/components/ui/pages/ui_wallpaper_rebind_modal.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/wallpaper_rebind_modal_test.c esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
git diff --cached --check
git commit -m "refactor(ui): serialize wallpaper navigation intents"
```

Review gate: spec reviewer checks every head-table edge, capacity/deadline, early presentation, preemption, session A/B order, model matrix, and trace profile. Quality reviewer checks circular FIFO bounds, stale/equal callbacks, timer identities, uncertainty proof, descriptor ownership, UI/app layering, and no residual firmware rollback caller.

---

### Task 5: Remove the old NEXT/PREV/SELECT transaction protocol and reverse contracts

**Files:**
- Modify: `esp32/components/app_events/include/eebadge/events/ui_command.h`
- Modify: `esp32/components/app_events/include/eebadge/events/ui_state.h`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.h`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.c`
- Modify: `esp32/components/app/tasks/task_wallpaper.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.c`
- Modify: `esp32/components/app/tasks/task_runtime.c`
- Modify: `esp32/components/app/tasks/task_runtime_command_router.h`
- Modify: `esp32/components/app/tasks/task_runtime_command_router.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_runtime.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.h`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_view.c`
- Modify: `esp32/components/ui/apps/wallpaper/wallpaper_controller.c`
- Modify: `esp32/tests/host/app_events_test.c`
- Modify: `esp32/tests/host/task_runtime_command_router_test.c`
- Modify: `esp32/tests/host/domain_models_test.c`
- Modify: `esp32/tests/host/wallpaper_catalog_task_test.c`
- Modify: `esp32/tests/host/wallpaper_runtime_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-value-contract.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1`
- Modify: `esp32/README.md`
- Modify: `esp32/components/ui/README.md`
- Modify: `docs/architecture/firmware-architecture.md`
- Modify: `docs/handover/2026-08-11-main-dev-hybrid-integration.md`

**Interfaces:**
- Consumes: Task 4 firmware already exclusively using the new path.
- Produces: active production/tests contain none of the exact retired tokens listed by the spec; carousel is stable projection only; Runtime fallback is visual only; all focused tests use final commands/state/interfaces.

- [ ] **Step 1: Add the final retired-token RED gate**

In the single-owner architecture gate, scan `esp32/components`, `esp32/tests`, active README/architecture/handover files and fail on each exact retired token. Exclude only frozen `docs/superpowers`, `.superpowers/sdd`, and historical evidence. Add mutation fixtures that append every retired token and prove each is rejected. Also assert Runtime pure lookup declarations exist, Controller is sole COMMIT producer, lane commands do not appear in router/overwrite paths, and active docs cite the 2026-08-16 design.

- [ ] **Step 2: Run RED**

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
```

Expected: fails on old commands, carousel transition fields, Task compatibility path, Runtime phases/move/transition/fallback select, View old callbacks/ACK timer/semantic fields, and legacy test names.

- [ ] **Step 3: Migrate remaining tests to the final protocol first**

Replace old Task navigate/select tests with COMMIT receipt/projection cases; replace Runtime transaction tests with pure lookup/cache/fallback-visual tests; replace View semantic ACK cases with preview/release/presentation terminal cases; replace router selection-overwrite expectations with an assertion that dedicated navigation types are rejected there. Keep coverage for 499/500 admission/status/presentation, worker retry/degraded/repair, cache failure, Settings/modal/delete/leave/reentry, frame/source lifetime, and 20/33/34 models.

- [ ] **Step 4: Remove old command/state/domain/Task compatibility**

Delete old command names and payload aliases, carousel transition target/index/direction/active, domain focus/finish/cancel functions, Task `navigate/select_item` compatibility path, selection overwrite mailbox/sink, and compatibility branches. Preserve numeric ABI holes 4/5/6 as invalid reserved values; keep `APP_UI_CMD_CODEX_USAGE_REFRESH=7` through `APP_UI_CMD_WALLPAPER_RADIO_STOP=26`, then `APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN=27`, `APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END=28`, `APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT=29`, `APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS=30`, and `APP_UI_CMD_COUNT=31`. Command validation rejects 4/5/6. Keep playback/catalog/radio/delete/hold/open/close unchanged. Assert final exact sizes: carousel 276, navigation offset in Wallpaper state 320, Wallpaper state 440, message 464, command 56. Increment neither ABI version again because Task 1's version bump covered the complete migration.

- [ ] **Step 5: Remove Runtime/View rollback state and visual fallback posts**

Delete `WALLPAPER_RUNTIME_ACK_TIMEOUT_MS`, transaction enum/fields, `wallpaper_runtime_move`, `wallpaper_runtime_transition`, fallback SELECT/post retry, old View callback fields, semantic ACK struct/function, `WALLPAPER_VIEW_ACK_TIMEOUT_MS`, transition booleans, target-selected inference, and all transition cancel/complete paths. Runtime fallback retains last durable cover/error only. View retains only final local navigation APIs plus delete/hold/preview.

- [ ] **Step 6: Reverse active docs and architecture contracts**

Document Task committed identity, Controller 1+32 FIFO, app_events 8 transport lane, Runtime pure lookup, View local native presentation, status uncertainty, and immutable degraded receipt/repair separation. Preserve Launcher/Settings/delete/native-image topology and cite `docs/superpowers/specs/2026-08-16-wallpaper-single-owner-navigation-design.md` as the navigation correction.

- [ ] **Step 7: Run repository-wide GREEN and retired-token audit**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_events_test_run task_runtime_command_router_test_run domain_models_test_run wallpaper_catalog_task_test_run wallpaper_runtime_test_run wallpaper_surface_test_run app_interaction_bindings_test_run wallpaper_rebind_modal_test_run global_settings_sheet_test_run gesture_arena_test_run home_navigation_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite architecture
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/workflow/navigation-trace-parser.test.ps1
$retired = rg -n 'APP_UI_CMD_WALLPAPER_NEXT_PAGE|APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE|APP_UI_CMD_WALLPAPER_SELECT|WALLPAPER_TRANSACTION_MOVE_PENDING|WALLPAPER_TRANSACTION_ACKNOWLEDGED|WALLPAPER_TRANSACTION_SELECT_POSTED|WALLPAPER_TRANSACTION_CANCEL_PENDING|WALLPAPER_TRANSACTION_CANCEL_POSTED|wallpaper_runtime_move|wallpaper_runtime_transition|transition_complete|transition_cancel|target_selected' esp32/components esp32/tests esp32/README.md docs/architecture docs/handover
if ($LASTEXITCODE -eq 0) { throw $retired }
```

Expected: all exit 0; final `rg` exits 1; frozen plans/specs/evidence are untouched.

- [ ] **Step 8: Commit and review Task 5**

```powershell
git add -- esp32/components/app_events/include/eebadge/events/ui_command.h esp32/components/app_events/include/eebadge/events/ui_state.h esp32/components/app/domain/wallpaper/wallpaper_state.h esp32/components/app/domain/wallpaper/wallpaper_state.c esp32/components/app/tasks/task_wallpaper.h esp32/components/app/tasks/task_wallpaper.c esp32/components/app/tasks/task_runtime.c esp32/components/app/tasks/task_runtime_command_router.h esp32/components/app/tasks/task_runtime_command_router.c esp32/components/ui/apps/wallpaper/wallpaper_runtime.h esp32/components/ui/apps/wallpaper/wallpaper_runtime.c esp32/components/ui/apps/wallpaper/wallpaper_view.h esp32/components/ui/apps/wallpaper/wallpaper_view.c esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/tests/host/app_events_test.c esp32/tests/host/task_runtime_command_router_test.c esp32/tests/host/domain_models_test.c esp32/tests/host/wallpaper_catalog_task_test.c esp32/tests/host/wallpaper_runtime_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/CMakeLists.txt esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/wallpaper-value-contract.test.ps1 esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1 esp32/README.md esp32/components/ui/README.md docs/architecture/firmware-architecture.md docs/handover/2026-08-11-main-dev-hybrid-integration.md
git diff --cached --check
git commit -m "refactor(ui): remove wallpaper rollback protocol"
```

Review gate: spec reviewer maps the complete protocol-removal list and every preserved behavior. Quality reviewer checks there is no hidden old-item post, fallback business effect, reverse include, stale test allowance, ABI double bump, or deleted coverage without final replacement.

---

### Task 6: Fresh verification, serial V1/S3 builds, hidden V1 flash, and physical trace acceptance

**Files:**
- Create ignored evidence: `.superpowers/sdd/wallpaper-single-owner-navigation-report.md`
- Modify only after a focused RED proves a defect: the responsible production/test file, in a separate defect-specific commit, followed by restarted review/verification.

**Interfaces:**
- Consumes: reviewed Task 5 commit and only parent-owned unstaged `progress.md`.
- Produces: fresh all-suite evidence, V1/S3 clean manifests, matching COM4 V1 flash/verify/boot, parser-backed 20-swipe physical traces, explicit overflow PASS or NOT RUN.

- [ ] **Step 1: Move the host cache safely and run a fresh authoritative all suite in a hidden process**

Validate the exact cache is inside `esp32/.cache`, move it to a timestamped sibling, then:

```powershell
$logRoot = Join-Path $env:TEMP ('eebadge-nav-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $logRoot | Out-Null
$proc = Start-Process powershell.exe -WindowStyle Hidden -Wait -PassThru `
  -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File','esp32/tests/run-tests.ps1','-Suite','all' `
  -RedirectStandardOutput (Join-Path $logRoot 'all.stdout.log') `
  -RedirectStandardError (Join-Path $logRoot 'all.stderr.log')
if ($proc.ExitCode -ne 0) { throw "all suite failed: $($proc.ExitCode)" }
```

Require exactly one `EEBADGE_TESTS_OK suite=all count=<N> failures=0`, and separately rerun the seven focused targets: app events, catalog Task, Runtime, Surface, app interaction, rebind modal, global Settings.

- [ ] **Step 2: Run V1 then S3 clean builds serially and validate seven-artifact manifests**

Run `tools/build.ps1 -Board eebadge_v1 -Clean` to completion before `eebadge_s3 -Clean`, each via hidden `Start-Process` with separate stdout/stderr. Use `Get-ValidatedEEBadgeBuildManifest` against exact final HEAD/source digest/build root and require seven artifacts. Record image size/SHA/headroom. V1 must be 16 MB/CST820/QSPI80; S3 32 MB/CST9217/QSPI40; both fit the 8 MiB app slot.

- [ ] **Step 3: Run final integrity checks**

```powershell
git diff --check
if (git ls-files -u) { throw 'Unmerged paths remain' }
$markers = rg -n '^(<<<<<<<|=======|>>>>>>>)' esp32 docs
if ($LASTEXITCODE -eq 0) { throw $markers }
git status --short
```

Expected: only `.superpowers/sdd/progress.md` is unrelated/unstaged; no retired token, conflict marker, manifest mismatch, or unexplained tracked change.

- [ ] **Step 4: Identify COM4 read-only, flash only matching V1, verify exact offsets, and capture boot hidden**

Require exactly one present COM4, `chip_id` ESP32-S3, `flash_id` 16 MB/128 Mbit, and physically known V1/CST820. Validate V1 manifest at current HEAD/digest, then run hidden `tools/flash.ps1 -Board eebadge_v1 -Port COM4`; never erase chip/NVS/storage. Verify only:

```text
0x0     bootloader/bootloader.bin
0x8000  partition_table/partition-table.bin
0x10000 eebadge.bin
```

Capture 25 seconds serial in a hidden process and require Launcher boot with no panic, reset loop, cache/source error, or compositor trace. Never flash the S3 build to this V1 device.

- [ ] **Step 5: Run physical rapid-swipe traces and parse direct evidence**

Perform at least:

1. 20 rapid same-direction swipes, including contact 2 before settle 1 ends.
2. 20 rapid alternating NEXT/PREV swipes with the same overlap.
3. Top Settings and non-top delete preemption during queued/projection/presentation phases.
4. Back/re-entry and continued navigation from Task's committed item.
5. If practical, hold worker progress and perform 34 releases for overflow; otherwise record hardware overflow `NOT RUN` while host overflow remains PASS.

Capture serial and run:

```powershell
python esp32/tools/parse_navigation_trace.py --input $sameLog --qualified 20 --applied 20 --rejected 0
python esp32/tools/parse_navigation_trace.py --input $alternatingLog --qualified 20 --applied 20 --rejected 0
python esp32/tools/parse_navigation_trace.py --input $overflowLog --qualified 34 --applied 33 --rejected 1
```

Do not infer pass from final modulo item. Each normal log must prove 20 unique GESTURE/SUBMIT/ACCEPTED/APPLIED/PRESENT chains and pending 0. Overflow requires gesture 34 rejected_full with no later ownership line.

- [ ] **Step 6: Write ignored report and obtain final independent reviews**

Report exact commit/digest, every command/exit/sentinel, test counts, board manifests, COM4 identity, flash offsets/verify, boot diagnostics, raw trace paths/parser results, and each physical row PASS/FAIL/NOT RUN. Do not stage it or progress.md.

Dispatch a fresh spec reviewer with final diff/spec/plan/report, then a different quality reviewer. Any hardware/test/review failure reopens diagnosis: add a focused RED, implement the smallest fix in a separate commit, repeat affected reviews, fresh all suite, both clean builds/manifests, matching V1 flash/verify/boot, and physical trace. No physical PASS is claimed before user confirmation.

- [ ] **Step 7: Confirm verification creates no tracked commit**

```powershell
if (git diff --cached --name-only) { throw 'Verification staged tracked files' }
git status --short
```

Expected: the ignored report is not listed; `.superpowers/sdd/progress.md` remains the only unrelated tracked modification; Task 6 creates no empty commit. If a focused defect was required, its exact failing test and responsible-file commit occurs before this repeated Task 6 run, not as part of evidence collection.

---

## Plan Self-Review

### Spec coverage

- Durable non-overwrite lane, ABI, digest, session closer, BEGIN/END/STATUS: Task 1.
- Task committed selection, receipt/query, normalized worker, invalidation/replacement, same-tick deadline, degraded repair: Task 2.
- Runtime pure lookup and View local preview/presentation exact APIs: Task 3.
- Controller `1+32`, 33/34 ordering, uncertainty, timers, preemption, polling, traces, production-coupled 20-release models: Task 4.
- Atomic removal of every old NEXT/PREV/SELECT/MOVE/CANCEL phase and active contract reversal: Task 5.
- Fresh all, serial V1/S3 clean manifests, hidden matching V1 flash/verify/boot, parser-backed physical 20/34 evidence: Task 6.

### Completeness and path scan

- No incomplete marker, deferred instruction, or unnamed file/interface remains.
- Every created/modified/deleted path is explicit; every task has exact RED/GREEN commands, expected failure/pass, stage list, commit subject, and independent review boundary.
- Frozen specs/plans/evidence are excluded from Task 5 token removal; `.superpowers/sdd/progress.md` is never staged.

### Type and interface consistency

- Task 1 defines exact command/state/digest/lane/closer types consumed unchanged later.
- Task 2 alone owns committed selection and exact normalized result; repairs never rewrite canonical receipt.
- Task 3 adds final Runtime/View APIs without switching Controller; Task 4 switches firmware atomically; Task 5 deletes compatibility only after final production tests are green.
- Controller and closer include only public app_events headers. UI production never includes Task/runtime-private app headers. Task Runtime alone bridges the durable lane to `task_wallpaper`.
- Transport capacity 8 never contributes to user-intent capacity 33. QUEUED_READY and QUEUED_DEFERRED have distinct one-presentation rules.
- Every Task result and presentation terminal has one identity fence; equal duplicates do not drain/log twice; stale/old-visit callbacks cannot mutate a new visit.

### Task-end compilability

- Task 1 retains all old ABI/callers while adding unused new routing/scaffold.
- Task 2 adds full Task new path while old Controller uses isolated compatibility.
- Task 3 appends final UI APIs beside compatibility with unchanged Controller.
- Task 4 switches the complete firmware caller chain in one commit while dormant legacy tests remain linkable.
- Task 5 migrates those tests first, then deletes old contracts from a firmware already on the final path.
- Task 6 changes no tracked source unless a new focused RED proves a defect.

### Execution handoff

Execute sequentially with `superpowers:subagent-driven-development`: one fresh implementation worker per task, then a fresh spec reviewer and different quality reviewer. Never start Task N+1 until Task N is GREEN, committed, and has both reviews at `0C / 0I / 0M`.
