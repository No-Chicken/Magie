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
- Task alone changes committed Wallpaper identity. Controller alone posts COMMIT/STATUS; the process-lifetime closer alone posts BEGIN/END. Runtime/View never post navigation or synthesize an old-item rollback.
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
| `components/app/services/wallpaper/wallpaper_projection_normalizer.*` | Pure repository-view-to-normalized-result seam shared by worker and host tests. |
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
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/architecture/component-layering.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-value-contract.test.ps1`
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-ble-review.test.ps1`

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

For RED, add executable/custom run targets for `app_events_test`, `domain_models_test`, and the closer test, but initially compile the closer test source alone. This lets CMake generate and makes the named target reach the expected missing-header/API compile failure instead of failing on a nonexistent production `.c`. The closer run target is `ALL` so the final `app-events-host.test.ps1` executes it during every host/all suite:

```cmake
add_custom_target(app_events_test_run
    COMMAND $<TARGET_FILE:app_events_test> DEPENDS app_events_test)
add_custom_target(domain_models_test_run
    COMMAND $<TARGET_FILE:domain_models_test> DEPENDS domain_models_test)
add_executable(wallpaper_navigation_session_closer_test
    wallpaper_navigation_session_closer_test.c)
target_compile_features(wallpaper_navigation_session_closer_test PRIVATE c_std_11)
target_compile_options(wallpaper_navigation_session_closer_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_navigation_session_closer_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app_events/include
    ${EEBADGE_PROJECT_ROOT}/components/ui/apps/wallpaper)
add_custom_target(wallpaper_navigation_session_closer_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_navigation_session_closer_test>
    DEPENDS wallpaper_navigation_session_closer_test)
```

In the same RED commit boundary, change only the ABI assertions at `app_interaction_bindings_test.c:256`, `simulator-interaction-parity.test.ps1`, and `wallpaper-ble-review.test.ps1` from 7/11 to 8/12. Retain all old transition/selection-queue assertions until Task 5; this keeps Task 1 and Task 2 linkable without prematurely claiming protocol removal.

- [ ] **Step 3: Run RED**

```powershell
cmake -S esp32/tests/host -B esp32/.cache/host-tests/app-events -G 'MinGW Makefiles' '-DEEBADGE_PROJECT_ROOT=C:/Users/landin/Desktop/kingham/EEBadge-fw-integration-main-dev/esp32'
cmake --build esp32/.cache/host-tests/app-events --target app_events_test wallpaper_navigation_session_closer_test_run wallpaper_catalog_task_test_run task_runtime_command_router_test_run app_interaction_bindings_test_run
```

Expected: CMake generation succeeds; the named closer target reaches compilation and fails on the missing closer header/API, while the other targets name missing structs, digest, and lane functions. The old tests must not be edited merely to suppress these failures.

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

Update the real component registration, not only host targets:

```cmake
idf_component_register(
    SRCS "app_events.c" "wallpaper_navigation.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_event)
```

Now that `wallpaper_navigation.c` exists, add it exactly once to every host executable that links `task_wallpaper.c` or calls the digest:

```cmake
target_sources(app_events_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app_events/wallpaper_navigation.c)
target_sources(wallpaper_catalog_task_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app_events/wallpaper_navigation.c)
target_sources(domain_models_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app_events/wallpaper_navigation.c)
target_sources(app_interaction_bindings_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app_events/wallpaper_navigation.c)
```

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

Create the closer header with the enum, state struct, and six signatures shown below. Its `.c` owns one static state plus one process-lifetime monotonic timer counter, uses only `app_wallpaper_navigation_enqueue`, performs attempts at 0/20/40 ms, starts the 500 ms echo deadline only after BEGIN enqueue success, and never posts successor BEGIN before END success/exhaustion. Add the closer source to the UI component and call `wallpaper_navigation_session_closer_init()` once near the start of `ui_init()`; do not include `task_runtime.h` or any app-private header.

After creating the closer `.c`, complete the already-existing RED target without duplicating it:

```cmake
target_sources(wallpaper_navigation_session_closer_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.c)
```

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
$eventsCMake = Get-Content -Raw "$projectRoot/components/app_events/CMakeLists.txt"
if ($eventsCMake -notmatch 'SRCS\s+"app_events\.c"\s+"wallpaper_navigation\.c"') {
    throw 'Firmware app_events component omitted wallpaper_navigation.c'
}
if ($runtime -notmatch 'app_wallpaper_navigation_take' -or
    $router -match 'case\s+APP_UI_CMD_WALLPAPER_NAVIGATION_' -or
    $ui -match '#\s*include\s*[<"](?:task_wallpaper|task_runtime)\.h[>"]') {
    throw 'Navigation lane crossed the app_events boundary'
}
```

Extend `wallpaper-value-contract.test.ps1` for versions 8/12, exact sizes/offsets, pointer-free records, enum ranges, reserved bytes, digest vectors, and old compatibility fields still present. Run:

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_events_test_run wallpaper_navigation_session_closer_test_run wallpaper_catalog_task_test_run task_runtime_command_router_test_run domain_models_test_run app_interaction_bindings_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/component-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-value-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/simulator-interaction-parity.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-ble-review.test.ps1
```

Expected: all exit 0; queue create/delete counts account for both app_events queues; BEGIN/END/STATUS are FIFO and never enter esp-event overwrite/normal lanes; all legacy focused tests remain green.

- [ ] **Step 8: Commit and review Task 1**

```powershell
git add -- esp32/components/app_events/include/eebadge/events/wallpaper_navigation.h esp32/components/app_events/wallpaper_navigation.c esp32/components/app_events/include/eebadge/events/ui_command.h esp32/components/app_events/include/eebadge/events/ui_state.h esp32/components/app_events/include/app_events.h esp32/components/app_events/app_events.c esp32/components/app_events/CMakeLists.txt esp32/components/app/domain/wallpaper/wallpaper_state.h esp32/components/app/domain/wallpaper/wallpaper_state.c esp32/components/app/tasks/task_wallpaper.h esp32/components/app/tasks/task_wallpaper.c esp32/components/app/tasks/task_runtime.c esp32/components/app/tasks/task_runtime_command_router.c esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.h esp32/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.c esp32/components/ui/CMakeLists.txt esp32/components/ui/ui.c esp32/tests/host/app_events_test.c esp32/tests/host/fakes/fake_runtime.c esp32/tests/host/fakes/include/fake_runtime.h esp32/tests/host/wallpaper_navigation_session_closer_test.c esp32/tests/host/wallpaper_catalog_task_test.c esp32/tests/host/task_runtime_command_router_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/CMakeLists.txt esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1 esp32/tests/architecture/component-layering.test.ps1 esp32/tests/architecture/wallpaper-value-contract.test.ps1 esp32/tests/architecture/simulator-interaction-parity.test.ps1 esp32/tests/architecture/wallpaper-ble-review.test.ps1
git diff --cached --check
git commit -m "feat(events): add durable wallpaper navigation protocol"
```

Review gate: spec reviewer checks all ABI offsets, lane return semantics/order, session closer exhaustion/echo, and UI-to-app dependency direction. Quality reviewer checks partial-init cleanup, equal/older epochs, digest serialization, zero reserved bytes, and that no old production caller changed.

---

### Task 2: Make Task authoritative and normalize every worker projection

**Files:**
- Create: `esp32/components/app/services/wallpaper/wallpaper_projection_normalizer.h`
- Create: `esp32/components/app/services/wallpaper/wallpaper_projection_normalizer.c`
- Create: `esp32/tests/host/wallpaper_projection_normalizer_test.c`
- Modify: `esp32/components/app/tasks/task_wallpaper.h`
- Modify: `esp32/components/app/tasks/task_wallpaper.c`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.h`
- Modify: `esp32/components/app/domain/wallpaper/wallpaper_state.c`
- Modify: `esp32/components/app/services/wallpaper/wallpaper_io_worker.c`
- Modify: `esp32/components/app/CMakeLists.txt`
- Modify: `esp32/tests/host/wallpaper_catalog_task_test.c`
- Modify: `esp32/tests/host/domain_models_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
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

Add and invoke these exact tests from `main`; each uses a fresh Task and checks the entire `navigation` value plus worker queue count before/after:

```c
test_navigation_commit_atomic_accept_and_worker_identity();
test_navigation_duplicate_republish_and_digest_conflict();
test_navigation_rejection_matrix_without_selection_mutation();
test_navigation_projection_deadline_1499_1500_and_three_attempts();
test_navigation_degraded_receipt_is_immutable_during_repair();
test_navigation_status_before_and_after_terminal_repair();
```

`test_navigation_rejection_matrix_without_selection_mutation` loops `{zero/old session, zero sequence, bad reserved, direction 0/2, stale source id/index/revision, non-modulo target, delete busy, IO busy, projection busy, worker queue full}` and asserts one named REJECTED receipt, byte-identical pre/post committed selection, and zero new worker entry. The atomic test first forces worker reservation failure and asserts no generation/receipt/selection mutation, then frees one slot and asserts one ACCEPTED receipt, one generation increment, one LOAD carrying request/projection/worker identities, and committed target visible before delivering any worker result.

- [ ] **Step 2: Write RED normalized replacement/invalidation matrix**

Do not use `wallpaper_transfer_service_test.c` to reach LOAD: it defines `WALLPAPER_IO_WORKER_HOST_TEST`, and the real worker LOAD path is intentionally excluded. Keep its transfer coverage unchanged. Instead create a pure production seam `wallpaper_projection_normalizer.*` and a dedicated `wallpaper_projection_normalizer_test.c`; the real worker and the host test both call the same exported function. Run catalogs of 0/2/3/5 items and assert:

- requested present => `REQUESTED_ITEM`, replacement `0/UINT16_MAX`;
- requested removed, former index in range => `REPLACED_AT_FORMER_INDEX`;
- former index beyond end => `REPLACED_AT_LAST_INDEX`;
- empty => ids 0, both indices `UINT16_MAX`, invalid zeroed slots, `EMPTY`;
- previous/current/next are exact modulo identities/indices and `validated_catalog_revision` is the repository revision.

In `wallpaper_catalog_task_test.c`, drive the explicit invalidation matrix reproduced in Step 6. Assert selection generation stays stable for identity-preserving revision/reorder, increments for reserve/delete/reset replacement with the exact reason, ACCEPTED becomes DEGRADED/TARGET_REPLACED, and malformed/stale normalization never installs a ghost target.

Add and invoke these exact matrix tests:

```c
test_normalizer_requested_former_last_empty_and_modulo();
test_invalidation_identity_survives_none_accepted_degraded();
test_invalidation_replacement_none_accepted_degraded();
test_invalidation_delete_factory_reset_and_malformed_results();
```

The normalizer test table contains `{total=0,2,3,5} x {requested present, former valid, former past end}`; it checks every scalar/reserved byte and three exact slots. The Task matrix contains the eight rows in Step 6 crossed with receipt phase `{NONE, ACCEPTED, DEGRADED}` and asserts expected selection generation delta `{0 or 1}`, terminal receipt/reason, projection generation/status, latest worker identity, and whether Controller must invalidate prior-generation entries.

Add the RED normalizer executable from the test source alone so CMake generates and compilation fails on the missing production header/API, not an unknown target:

```cmake
add_executable(wallpaper_projection_normalizer_test
    wallpaper_projection_normalizer_test.c)
target_compile_features(wallpaper_projection_normalizer_test PRIVATE c_std_11)
target_compile_options(wallpaper_projection_normalizer_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_projection_normalizer_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app_events/include)
add_custom_target(wallpaper_projection_normalizer_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_projection_normalizer_test>
    DEPENDS wallpaper_projection_normalizer_test)
```

- [ ] **Step 3: Run RED**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_catalog_task_test_run domain_models_test_run app_interaction_bindings_test_run wallpaper_projection_normalizer_test_run wallpaper_transfer_service_test_run
```

Expected: the named normalizer target reaches compilation and fails on its missing header/API; catalog/domain/app-interaction tests fail on missing normalized result fields and Task navigation ownership; after declarations alone, behavioral assertions fail because old Task and the six app-interaction worker fixtures still use transition MOVE/SELECT and the old catalog-result payload.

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

Replace the worker-result union member with `task_wallpaper_normalized_projection_result_t normalized_projection;`. In `app_interaction_bindings_test.c`, replace all six old `.payload.catalog = {... .carousel = ...}` fixtures at the current lines 8553, 8620, 8717, 8770, 8833, and 8888 with this exact helper so Task 2 itself is GREEN:

```c
static task_wallpaper_worker_result_t normalized_fixture_result(
    const task_wallpaper_worker_command_t *request,
    const app_ui_msg_t *message)
{
    const app_ui_wallpaper_carousel_state_t *c =
        &message->payload.wallpaper.carousel;
    task_wallpaper_worker_result_t result = {
        .catalog_epoch = request->catalog_epoch,
        .type = TASK_WALLPAPER_RESULT_CATALOG,
        .payload.normalized_projection = {
            .worker_request_sequence = request->request_sequence,
            .projection_generation = request->projection_generation,
            .validated_catalog_revision = c->catalog_revision,
            .requested_item_id = request->item_id,
            .selected_item_id = c->current.item.item_id,
            .requested_former_visible_index = request->selected_visible_index,
            .selected_visible_index = c->current.visible_index,
            .replacement_visible_index = UINT16_MAX,
            .total_count = c->total_count,
            .custom_capacity = 8U,
            .normalization_reason =
                c->current.item.item_id == request->item_id
                    ? TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM
                    : TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX,
            .previous = c->previous, .current = c->current, .next = c->next,
        },
    };
    if (result.payload.normalized_projection.normalization_reason !=
        TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM) {
        result.payload.normalized_projection.replacement_item_id =
            c->current.item.item_id;
        result.payload.normalized_projection.replacement_visible_index =
            c->current.visible_index;
    }
    return result;
}
```

Each of the six sites becomes `const task_wallpaper_worker_result_t catalog = normalized_fixture_result(&worker, &fixture);` or the corresponding `refresh/settled` pair; no old catalog payload initializer remains after Task 2.

Extend `task_wallpaper_worker_command_t` with exact fields:

```c
uint32_t request_sequence;              /* worker attempt identity */
uint32_t projection_generation;         /* independent projection identity */
uint32_t navigation_request_sequence;   /* zero for non-navigation repair */
uint16_t selected_visible_index;        /* requested former index */
```

Keep `catalog_epoch`, `radio_epoch`, `type`, and `item_id`. The worker chooses requested identity, else former index, else last index, and fills the exact normalized struct. Task validates epoch, projection generation, latest worker request, reason/identity/index relationship, zero reserved, total/custom bounds, nonempty current, and exact modulo slots before installing anything.

Create the production/test seam with these exact declarations and implementation core:

```c
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "tasks/task_wallpaper.h"
typedef bool (*wallpaper_projection_slot_at_fn)(
    void *context, uint16_t index, app_ui_wallpaper_slot_t *slot);
typedef struct {
    uint32_t catalog_revision;
    uint16_t total_count;
    uint16_t custom_capacity;
    void *context;
    wallpaper_projection_slot_at_fn slot_at;
} wallpaper_projection_catalog_view_t;
bool wallpaper_projection_normalize(
    const wallpaper_projection_catalog_view_t *catalog,
    const task_wallpaper_worker_command_t *command,
    task_wallpaper_normalized_projection_result_t *result);

/* wallpaper_projection_normalizer.c includes the header and <string.h>. */
bool wallpaper_projection_normalize(
    const wallpaper_projection_catalog_view_t *catalog,
    const task_wallpaper_worker_command_t *command,
    task_wallpaper_normalized_projection_result_t *result)
{
    if (catalog == NULL || command == NULL || result == NULL ||
        catalog->slot_at == NULL) return false;
    memset(result, 0, sizeof(*result));
    result->worker_request_sequence = command->request_sequence;
    result->projection_generation = command->projection_generation;
    result->validated_catalog_revision = catalog->catalog_revision;
    result->requested_item_id = command->item_id;
    result->requested_former_visible_index = command->selected_visible_index;
    result->custom_capacity = catalog->custom_capacity;
    result->total_count = catalog->total_count;
    result->selected_visible_index = UINT16_MAX;
    result->replacement_visible_index = UINT16_MAX;
    if (catalog->total_count == 0U) {
        result->normalization_reason = TASK_WALLPAPER_NORMALIZATION_EMPTY;
        return true;
    }

    uint16_t selected = UINT16_MAX;
    for (uint16_t i = 0U; i < catalog->total_count; ++i) {
        app_ui_wallpaper_slot_t slot = {0};
        if (!catalog->slot_at(catalog->context, i, &slot)) return false;
        if (slot.valid && slot.visible_index == i &&
            slot.item.item_id == command->item_id) { selected = i; break; }
    }
    if (selected != UINT16_MAX) {
        result->normalization_reason =
            TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM;
    } else if (command->selected_visible_index < catalog->total_count) {
        selected = command->selected_visible_index;
        result->normalization_reason =
            TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX;
    } else {
        selected = (uint16_t)(catalog->total_count - 1U);
        result->normalization_reason =
            TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX;
    }
    const uint16_t previous = (uint16_t)(
        (selected + catalog->total_count - 1U) % catalog->total_count);
    const uint16_t next = (uint16_t)((selected + 1U) % catalog->total_count);
    if (!catalog->slot_at(catalog->context, previous, &result->previous) ||
        !catalog->slot_at(catalog->context, selected, &result->current) ||
        !catalog->slot_at(catalog->context, next, &result->next) ||
        !result->previous.valid || result->previous.visible_index != previous ||
        !result->current.valid || result->current.visible_index != selected ||
        !result->next.valid || result->next.visible_index != next ||
        result->previous.item.item_id == 0U ||
        result->current.item.item_id == 0U || result->next.item.item_id == 0U) {
        memset(result, 0, sizeof(*result));
        return false;
    }
    result->selected_visible_index = selected;
    result->selected_item_id = result->current.item.item_id;
    if (result->normalization_reason !=
        TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM) {
        result->replacement_item_id = result->selected_item_id;
        result->replacement_visible_index = selected;
    }
    return true;
}
```

The worker supplies `slot_at` through a repository wrapper that zeroes the output, calls `wallpaper_repository_catalog_at`, sets the exact visible index, and reuses `copy_entry`. `publish_carousel` constructs the catalog view, calls this function, and enqueues its result; no normalization branch remains duplicated in the guarded worker body. Add `"services/wallpaper/wallpaper_projection_normalizer.c"` immediately after `wallpaper_io_worker.c` in `components/app/CMakeLists.txt`. Complete the existing RED host target:

```cmake
target_sources(wallpaper_projection_normalizer_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_projection_normalizer.c)
```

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

Admission first validates session, size/version/reserved/direction/digest, source revision/identity/index, modulo target slot, delete/IO state, no projection in flight, and one command slot. Only then, in one non-failing block: record receipt/digest; increment selection generation with NAVIGATION; store committed target atomically; enqueue LOAD; increment projection generation; set IN_FLIGHT; publish `ACCEPTED/projecting=1`; mark dirty. Every failed check emits a named REJECTED receipt without changing selection. Exact duplicates only dirty/republish; conflicts populate observed proof and never replace the canonical digest.

Implement admission with this ordered decision skeleton; `reserve_worker_slot()` must reserve without publishing, `commit_reserved_worker_slot()` cannot fail, and `cancel_reserved_worker_slot()` restores the exact prior queue state:

```c
static bool handle_navigation_commit(task_wallpaper_t *task,
    const app_ui_command_t *command, uint64_t now_ms)
{
    const app_ui_wallpaper_navigation_command_t *p =
        &command->payload.wallpaper_navigation;
    const uint32_t digest = app_wallpaper_navigation_payload_digest(p);
    if (canonical_is_exact_duplicate(task, command->sequence, digest))
        return republish_canonical(task);
    if (canonical_sequence_conflicts(task, command->sequence, digest))
        return publish_conflict_observation(task, command->sequence, digest);
    app_ui_wallpaper_navigation_reason_t reject =
        validate_commit_without_mutation(task, command, digest);
    task_wallpaper_worker_command_t *load = NULL;
    if (reject == APP_UI_WALLPAPER_NAV_REASON_NONE &&
        !reserve_worker_slot(task, &load))
        reject = APP_UI_WALLPAPER_NAV_REASON_BUSY;
    if (reject != APP_UI_WALLPAPER_NAV_REASON_NONE) {
        cancel_reserved_worker_slot(task, load);
        return publish_rejected_receipt(task, p, command->sequence,
                                        digest, reject);
    }
    const uint32_t projection = next_nonzero_u32(
        &task->state.navigation.projection.generation);
    const uint32_t worker = next_nonzero_u32(&task->worker_request_sequence);
    *load = make_projection_load(task, p->target_item_id,
        p->target_visible_index, command->sequence, projection, worker);
    install_selection(task, p->target_item_id, p->target_visible_index,
        p->source_catalog_revision, APP_UI_WALLPAPER_SELECTION_NAVIGATION);
    publish_accepted_receipt(task, p, command->sequence, digest);
    begin_projection(task, projection, worker, command->sequence,
        p->target_item_id, p->target_visible_index, now_ms);
    commit_reserved_worker_slot(task, load);
    task->dirty = true;
    return true;
}
```

Task drains all worker results before evaluating watchdogs. Valid target final publishes carousel projection plus `APPLIED/projecting=0`; replacement final publishes DEGRADED/TARGET_REPLACED, installs worker-owned replacement and a new selection generation; third timeout publishes DEGRADED/WORKER_TIMEOUT and advances/fences the exhausted worker identity. Repairs mutate only `projection`, never a terminal receipt. Task validates source revision/identity/index; it does not validate a nonexistent source-generation field because COMMIT carries no such field.

- [ ] **Step 6: Isolate the old compatibility path and complete invalidation behavior**

Guard old `navigate()`/`select_item()` against any new IN_FLIGHT projection. When the old compatibility path's normalized final completes, mirror current identity/index/revision into committed selection and increment generation only if identity changed; keep receipt NONE and projection READY. Route upload commit, reserve eviction, reorder, delete refresh, and factory reset through the same normalized projection path. Implement and test every row in this explicit table; Controller never chooses a replacement:

| Event/result | NONE/APPLIED/REJECTED | ACCEPTED | DEGRADED | Controller/FIFO consequence |
| --- | --- | --- | --- | --- |
| ordinary revision, identity survives | keep generation; newer projection | same target; supersede worker attempt | newer repair only | keep predecessor chain; re-resolve after terminal |
| reorder, identity survives/new index | update index/revision; keep generation | same target/new index; retry | newer repair only | discard resolved tuple; direction-rebase after terminal |
| reserve eviction, identity survives | ordinary revision rule | ordinary revision rule | ordinary revision rule | same-generation rebase only after terminal |
| reserve eviction removes target | install worker replacement; increment generation | terminal DEGRADED/TARGET_REPLACED; install replacement | receipt immutable; repair replacement | reject active presentation/prior-generation FIFO |
| delete removes target | install normalized replacement after delete fence | protocol-invalid; keep navigation | delete remains blocked | no entry survives delete admission |
| factory reset | install normalized built-in/empty; increment generation | DEGRADED/FACTORY_RESET then install | receipt immutable; reset repair | reject all prior-generation entries |
| normalized reply replaces missing target | install replacement; increment generation | DEGRADED/TARGET_REPLACED then install | receipt immutable; READY repair | reject ghost target and prior-generation entries |
| malformed/stale normalized reply | discard; new fenced attempt | consume bounded attempt; third => DEGRADED | bounded repair then projection DEGRADED | derive no rebase from untrusted value |

- [ ] **Step 7: Run GREEN and architecture gates**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_catalog_task_test_run domain_models_test_run wallpaper_projection_normalizer_test_run wallpaper_transfer_service_test_run app_interaction_bindings_test_run wallpaper_owner_test_run wallpaper_io_reset_guard_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-capacity-worker.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-value-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
```

Expected: immediate ACCEPTED, one immutable terminal, exact retry timing/priority, normalized replacement only from worker proof, no COMMIT from UI yet, and every old Controller test still green.

- [ ] **Step 8: Commit and review Task 2**

```powershell
git add -- esp32/components/app/tasks/task_wallpaper.h esp32/components/app/tasks/task_wallpaper.c esp32/components/app/domain/wallpaper/wallpaper_state.h esp32/components/app/domain/wallpaper/wallpaper_state.c esp32/components/app/services/wallpaper/wallpaper_io_worker.c esp32/components/app/services/wallpaper/wallpaper_projection_normalizer.h esp32/components/app/services/wallpaper/wallpaper_projection_normalizer.c esp32/components/app/CMakeLists.txt esp32/tests/host/wallpaper_catalog_task_test.c esp32/tests/host/domain_models_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/wallpaper_projection_normalizer_test.c esp32/tests/host/CMakeLists.txt esp32/tests/architecture/wallpaper-capacity-worker.test.ps1 esp32/tests/architecture/wallpaper-value-contract.test.ps1 esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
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
- Modify: `esp32/tests/host/fakes/include/lvgl.h`
- Modify: `esp32/tests/host/fakes/fake_lvgl.c`
- Modify: `esp32/tests/host/wallpaper_runtime_test.c`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1`

**Interfaces:**
- Consumes: Task 2 authoritative state while the old Controller remains the production caller.
- Produces: exact Runtime neighbor enum/record and `resolve_neighbor/resolve_item`; exact preview/release/presentation/preempt types; exact final callback table; queued-presentation/cancel API; generation-fenced terminal callback.
- Compatibility: append final callbacks while retaining `swipe_begin`, `transition_complete`, `transition_cancel`, semantic ACK, View ACK timer, Runtime move/transition phases, and fallback SELECT solely for the unchanged old Controller/tests.

- [ ] **Step 1: Write RED pure-lookup tests**

In `wallpaper_runtime_test.c`, load/warm a 3-slot projection and call `wallpaper_runtime_resolve_neighbor()` for -1/+1 and `resolve_item()` for current. Before each call copy `wallpaper_runtime_t before = runtime`, command/materialize/release/timer/player fake counters, and all three descriptor pointers; afterwards require `memcmp(&before, &runtime, sizeof(runtime)) == 0` and identical counters/pointers. Drive this complete case table and call the test from `main`:

```c
typedef struct {
    uint16_t total, anchor_index;
    uint32_t anchor_id;
    int8_t direction;
    wallpaper_cache_entry_state_t cache_state;
    bool state_seen, obscured;
    wallpaper_runtime_neighbor_result_t expected;
    uint32_t expected_id;
    uint16_t expected_index;
} lookup_case_t;
static const lookup_case_t k_lookup_cases[] = {
    {3, 1, 20, -1, WALLPAPER_CACHE_READY,   true, false, WALLPAPER_RUNTIME_NEIGHBOR_READY,       10, 0},
    {3, 1, 20, +1, WALLPAPER_CACHE_READY,   true, false, WALLPAPER_RUNTIME_NEIGHBOR_READY,       30, 2},
    {3, 1, 20, +1, WALLPAPER_CACHE_LOADING, true, false, WALLPAPER_RUNTIME_NEIGHBOR_LOADING,     30, 2},
    {3, 1, 20, +1, WALLPAPER_CACHE_FAILED,  true, false, WALLPAPER_RUNTIME_NEIGHBOR_FAILED,      30, 2},
    {2, 0, 10, -1, WALLPAPER_CACHE_READY,   true, false, WALLPAPER_RUNTIME_NEIGHBOR_READY,       20, 1},
    {2, 0, 10, +1, WALLPAPER_CACHE_READY,   true, false, WALLPAPER_RUNTIME_NEIGHBOR_READY,       20, 1},
    {3, 0, 99, +1, WALLPAPER_CACHE_READY,   true, false, WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE,  0, UINT16_MAX},
    {3, 1, 20, +1, WALLPAPER_CACHE_READY,  false, false, WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE,  0, UINT16_MAX},
    {3, 1, 20, +1, WALLPAPER_CACHE_READY,   true,  true, WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE,  0, UINT16_MAX},
};
static void lookup_slot(app_ui_wallpaper_slot_t *slot,
    uint32_t item_id, uint16_t visible_index) {
    memset(slot, 0, sizeof(*slot)); slot->valid = 1U;
    slot->visible_index = visible_index; slot->item.item_id = item_id;
    slot->item.available = 1U; slot->item.kind = APP_UI_WALLPAPER_ITEM_BUILT_IN;
}
static void assert_lookup_case_is_byte_pure(const lookup_case_t *c) {
    static lv_image_dsc_t descriptors[3];
    fake_runtime_t fake = {0}; wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    runtime.state_seen = c->state_seen; runtime.obscured = c->obscured;
    runtime.state.navigation.projection.status = APP_UI_WALLPAPER_PROJECTION_READY;
    runtime.state.navigation.selection.item_id = 20U;
    runtime.state.navigation.selection.visible_index = 1U;
    runtime.state.carousel.catalog_revision = 77U;
    runtime.state.carousel.total_count = c->total;
    if (c->total == 2U) {
        runtime.state.navigation.selection.item_id = 10U;
        runtime.state.navigation.selection.visible_index = 0U;
        lookup_slot(&runtime.state.carousel.previous, 20U, 1U);
        lookup_slot(&runtime.state.carousel.current, 10U, 0U);
        lookup_slot(&runtime.state.carousel.next, 20U, 1U);
    } else {
        lookup_slot(&runtime.state.carousel.previous, 10U, 0U);
        lookup_slot(&runtime.state.carousel.current, 20U, 1U);
        lookup_slot(&runtime.state.carousel.next, 30U, 2U);
    }
    runtime.image_cache.generation = 55U;
    wallpaper_cache_entry_t *entry = &runtime.image_cache.entries[0];
    entry->item_id = c->expected_id != 0U ? c->expected_id : 30U;
    entry->state = c->cache_state;
    entry->descriptor = c->cache_state == WALLPAPER_CACHE_READY
        ? &descriptors[0] : NULL;
    const wallpaper_runtime_t before = runtime;
    const fake_runtime_t fake_before = fake;
    const unsigned destroy_before = s_preview_destroy_calls;
    const unsigned stop_before = s_preview_stop_requests;
    const size_t timers_before = fake_lvgl_live_timer_count();
    wallpaper_runtime_neighbor_t out;
    memset(&out, 0xa5, sizeof(out));
    const wallpaper_runtime_neighbor_result_t actual =
        wallpaper_runtime_resolve_neighbor(&runtime, c->anchor_id,
            c->anchor_index, c->direction, &out);
    assert(actual == c->expected);
    assert(memcmp(&before, &runtime, sizeof(runtime)) == 0);
    assert(memcmp(&fake_before, &fake, sizeof(fake)) == 0);
    assert(s_preview_destroy_calls == destroy_before);
    assert(s_preview_stop_requests == stop_before);
    assert(fake_lvgl_live_timer_count() == timers_before);
    if (actual == WALLPAPER_RUNTIME_NEIGHBOR_READY) {
        assert(out.descriptor == &descriptors[0]);
        assert(out.item_id == c->expected_id &&
               out.visible_index == c->expected_index);
        assert(out.catalog_revision == 77U && out.cache_generation == 55U);
        assert(out.direction == c->direction);
    } else if (actual == WALLPAPER_RUNTIME_NEIGHBOR_LOADING ||
               actual == WALLPAPER_RUNTIME_NEIGHBOR_FAILED) {
        assert(out.descriptor == NULL && out.item_id == c->expected_id);
        assert(out.visible_index == c->expected_index &&
               out.catalog_revision == 77U && out.direction == c->direction);
    } else {
        assert(out.descriptor == NULL);
    }
    wallpaper_runtime_deinit(&runtime);
}
static void test_wallpaper_runtime_lookup_is_pure(void) {
    for (size_t i = 0; i < sizeof(k_lookup_cases)/sizeof(k_lookup_cases[0]); ++i)
        assert_lookup_case_is_byte_pure(&k_lookup_cases[i]);
}
```

Cover `resolve_item` independently with this result-and-purity runner and call it from `main`:

```c
typedef struct {
    uint32_t item_id;
    wallpaper_cache_entry_state_t cache_state;
    bool state_seen, obscured;
    wallpaper_runtime_neighbor_result_t expected;
} item_lookup_case_t;
static const item_lookup_case_t k_item_lookup_cases[] = {
    {20U, WALLPAPER_CACHE_READY,   true,  false, WALLPAPER_RUNTIME_NEIGHBOR_READY},
    {20U, WALLPAPER_CACHE_LOADING, true,  false, WALLPAPER_RUNTIME_NEIGHBOR_LOADING},
    {20U, WALLPAPER_CACHE_FAILED,  true,  false, WALLPAPER_RUNTIME_NEIGHBOR_FAILED},
    {99U, WALLPAPER_CACHE_READY,   true,  false, WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE},
    {20U, WALLPAPER_CACHE_READY,   true,  true,  WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE},
};
static void assert_item_lookup_case_is_byte_pure(const item_lookup_case_t *c) {
    static lv_image_dsc_t descriptor;
    fake_runtime_t fake = {0}; wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    runtime.state_seen = c->state_seen; runtime.obscured = c->obscured;
    runtime.state.carousel.catalog_revision = 77U;
    runtime.state.carousel.total_count = 3U;
    lookup_slot(&runtime.state.carousel.previous, 10U, 0U);
    lookup_slot(&runtime.state.carousel.current, 20U, 1U);
    lookup_slot(&runtime.state.carousel.next, 30U, 2U);
    runtime.image_cache.generation = 55U;
    runtime.image_cache.entries[0].item_id = 20U;
    runtime.image_cache.entries[0].state = c->cache_state;
    runtime.image_cache.entries[0].descriptor =
        c->cache_state == WALLPAPER_CACHE_READY ? &descriptor : NULL;
    const wallpaper_runtime_t before = runtime;
    const fake_runtime_t fake_before = fake;
    const unsigned destroy_before = s_preview_destroy_calls;
    const unsigned stop_before = s_preview_stop_requests;
    const size_t timers_before = fake_lvgl_live_timer_count();
    wallpaper_runtime_neighbor_t out;
    memset(&out, 0xa5, sizeof(out));
    const wallpaper_runtime_neighbor_result_t actual =
        wallpaper_runtime_resolve_item(&runtime, c->item_id, &out);
    assert(actual == c->expected);
    assert(memcmp(&before, &runtime, sizeof(runtime)) == 0);
    assert(memcmp(&fake_before, &fake, sizeof(fake)) == 0);
    assert(s_preview_destroy_calls == destroy_before);
    assert(s_preview_stop_requests == stop_before);
    assert(fake_lvgl_live_timer_count() == timers_before);
    if (actual == WALLPAPER_RUNTIME_NEIGHBOR_READY) {
        assert(out.descriptor == &descriptor && out.item_id == 20U);
        assert(out.visible_index == 1U && out.catalog_revision == 77U);
        assert(out.cache_generation == 55U && out.direction == 0);
    } else if (actual == WALLPAPER_RUNTIME_NEIGHBOR_LOADING ||
               actual == WALLPAPER_RUNTIME_NEIGHBOR_FAILED) {
        assert(out.descriptor == NULL && out.item_id == 20U);
        assert(out.visible_index == 1U && out.catalog_revision == 77U);
        assert(out.cache_generation == 55U && out.direction == 0);
    } else {
        const wallpaper_runtime_neighbor_t zero = {0};
        assert(memcmp(&out, &zero, sizeof(out)) == 0);
    }
    wallpaper_runtime_deinit(&runtime);
}
static void test_wallpaper_runtime_resolve_item_is_pure(void) {
    for (size_t i=0;i<sizeof(k_item_lookup_cases)/sizeof(k_item_lookup_cases[0]);++i)
        assert_item_lookup_case_is_byte_pure(&k_item_lookup_cases[i]);
}
```

- [ ] **Step 2: Write RED View presentation tests**

In the non-`WALLPAPER_BSP_HOST_TEST` (`#else`) include block of `app_interaction_bindings_test.c`, add `#include <stdlib.h>` for `abs`; then build View with only the new callbacks populated and run this exact matrix through the existing pointer/animation fake. Each row starts from a rebuilt View and is called from `main`:

```c
typedef struct {
    int16_t drag_x;
    wallpaper_navigation_preview_result_t preview;
    bool fail_animation_start, second_press, cancel;
    uint32_t release_calls, queued_calls, terminal_calls;
    wallpaper_navigation_presentation_result_t terminal;
} view_navigation_case_t;
static const view_navigation_case_t k_view_cases[] = {
    { 79, WALLPAPER_NAV_PREVIEW_READY,    false, false, false, 0, 0, 0, 0 },
    { 80, WALLPAPER_NAV_PREVIEW_READY,    false, false, false, 1, 0, 1, WALLPAPER_NAV_PRESENTATION_COMPLETED },
    { 80, WALLPAPER_NAV_PREVIEW_DEFERRED, false, false, false, 1, 1, 1, WALLPAPER_NAV_PRESENTATION_COMPLETED },
    { 80, WALLPAPER_NAV_PREVIEW_DEFERRED, true,  false, false, 1, 1, 0, 0 },
    { 80, WALLPAPER_NAV_PREVIEW_READY,    false, true,  false, 1, 0, 1, WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED },
    { 80, WALLPAPER_NAV_PREVIEW_READY,    false, false, true,  1, 0, 1, WALLPAPER_NAV_PRESENTATION_PREEMPTED },
};
typedef struct {
    const view_navigation_case_t *test;
    lv_image_dsc_t descriptor;
    uint64_t session;
    uint32_t gesture, presentation, release_calls, queued_calls, terminal_calls;
    wallpaper_navigation_presentation_result_t terminal;
} view_navigation_log_t;
static wallpaper_navigation_preview_result_t view_case_preview(
    uint32_t gesture, int8_t direction,
    wallpaper_navigation_preview_t *preview, void *context) {
    view_navigation_log_t *log = context;
    log->gesture = gesture;
    memset(preview, 0, sizeof(*preview));
    preview->result = log->test->preview; preview->session_epoch = 7U;
    preview->selection_generation = 9U;
    preview->neighbor.descriptor = log->test->preview == WALLPAPER_NAV_PREVIEW_READY
        ? &log->descriptor : NULL;
    preview->neighbor.item_id = 20U; preview->neighbor.visible_index = 1U;
    preview->neighbor.catalog_revision = 3U; preview->neighbor.direction = direction;
    return preview->result;
}
static wallpaper_navigation_release_result_t view_case_release(
    uint32_t gesture, int8_t direction,
    const wallpaper_navigation_preview_t *preview,
    uint32_t presentation, uint64_t release_ms, void *context) {
    view_navigation_log_t *log = context; (void)direction; (void)release_ms;
    assert(gesture == log->gesture && gesture != 0U && presentation != 0U);
    assert(preview->session_epoch == 7U); ++log->release_calls;
    log->session = preview->session_epoch; log->presentation = presentation;
    return preview->result == WALLPAPER_NAV_PREVIEW_DEFERRED
        ? WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED
        : WALLPAPER_NAV_RELEASE_SUBMITTED_READY;
}
static void view_case_terminal(uint64_t session, uint32_t gesture,
    uint32_t presentation, wallpaper_navigation_presentation_result_t result,
    void *context) {
    view_navigation_log_t *log = context;
    assert(session == log->session && gesture == log->gesture &&
           presentation == log->presentation);
    ++log->terminal_calls; log->terminal = result;
}
static void no_op_animation(void *variable, int32_t value) {
    (void)variable; (void)value;
}
static void occupy_all_fake_animation_slots(void) {
    static int vars[64];
    for (size_t i=0;i<64U;++i) {
        lv_anim_t a; lv_anim_init(&a); lv_anim_set_var(&a,&vars[i]);
        lv_anim_set_exec_cb(&a,no_op_animation);
        lv_anim_set_values(&a,0,1); lv_anim_set_duration(&a,1000);
        if (lv_anim_start(&a) == NULL) break;
    }
}
static void run_view_navigation_case(const view_navigation_case_t *test,
    int lock_px, int elastic_px, int commit_px, int settle_ms) {
    fake_lvgl_reset(); view_navigation_log_t log = {.test=test};
    fake_lvgl_set_tick(1234U);
    lv_obj_t *screen = lv_obj_create(NULL);
    wallpaper_view_callbacks_t cb = {.navigation_preview=view_case_preview,
        .navigation_release=view_case_release,
        .navigation_presentation_terminal=view_case_terminal,.context=&log};
    wallpaper_view_render_data_t data = {.current_image=&log.descriptor,
        .current_item_id=10U,.focused_index=0U,.total_count=3U,.input_enabled=true};
    assert(wallpaper_view_render_carousel(screen,&data,&cb));
    lv_obj_t *root = wallpaper_view_surface()->root;
    wallpaper_press(root,200,200); wallpaper_move(root,200-lock_px,200);
    wallpaper_move(root,200-test->drag_x,200);
    if (test->preview == WALLPAPER_NAV_PREVIEW_DEFERRED)
        assert(abs((int)lv_obj_get_x(wallpaper_neighbor_visual(root))) <= elastic_px);
    wallpaper_release(root,200-test->drag_x,200);
    assert(log.release_calls == test->release_calls);
    if (test->preview == WALLPAPER_NAV_PREVIEW_DEFERRED && test->drag_x >= commit_px) {
        wallpaper_view_navigation_presentation_t p = {.session_epoch=7U,
            .gesture_id=log.gesture,.presentation_generation=log.presentation,
            .target={.descriptor=&log.descriptor,.item_id=20U,
                .catalog_revision=3U,.cache_generation=4U,
                .visible_index=1U,.direction=1}};
        if (test->fail_animation_start) occupy_all_fake_animation_slots();
        ++log.queued_calls;
        const bool queued = wallpaper_view_present_queued(&p);
        assert(queued != test->fail_animation_start);
    }
    if (test->second_press) wallpaper_press(root,200,200);
    if (test->cancel) assert(wallpaper_view_cancel_navigation_presentation(
        WALLPAPER_NAV_PREEMPT_SETTINGS) == WALLPAPER_NAV_PRESENTATION_PREEMPTED);
    if (!test->fail_animation_start && !test->second_press && !test->cancel &&
        test->drag_x >= commit_px) {
        assert(fake_lvgl_all_animations_have_duration((uint32_t)settle_ms));
        assert(fake_lvgl_capture_active_animation_callbacks() >= 1U);
        fake_lvgl_finish_animations();
    }
    assert(log.terminal_calls == test->terminal_calls);
    assert(log.queued_calls == test->queued_calls);
    if (test->terminal_calls) assert(log.terminal == test->terminal);
    assert(lv_obj_get_x(wallpaper_current_visual(root)) == 0);
    fake_lvgl_fire_captured_animation_callbacks();
    assert(log.terminal_calls == test->terminal_calls);
    wallpaper_view_stop(); lv_obj_delete(screen);
}
static void test_wallpaper_view_navigation_matrix(void) {
    for (size_t i = 0; i < sizeof(k_view_cases)/sizeof(k_view_cases[0]); ++i)
        run_view_navigation_case(&k_view_cases[i], 12, 40, 80, 220);
}
```

The host LVGL fake currently has no tick symbol. Add these exact declarations to `fakes/include/lvgl.h`:

```c
uint32_t lv_tick_get(void);
void fake_lvgl_set_tick(uint32_t tick);
```

Add `static uint32_t s_tick;` beside the other fake counters in `fake_lvgl.c`, set `s_tick=0U;` in `fake_lvgl_reset`, and add these complete bodies:

```c
uint32_t lv_tick_get(void) { return s_tick; }
void fake_lvgl_set_tick(uint32_t tick) { s_tick=tick; }
```

In `view_case_release`, replace `(void)release_ms` with `assert(release_ms==1234U);`. Both Task 3 host targets already compile `fakes/fake_lvgl.c`; no CMake source, include-directory, or link change is required.

The helper above uses the fake's captured callbacks because that fake completes animations explicitly rather than advancing a wall clock; it separately asserts every active settle duration is exactly 220 ms. The allocation-failure row exhausts fake animation slots, requires `wallpaper_view_present_queued` to return false, and expects no View terminal—the Task 4 Controller converts that synchronous false to ALLOCATION_FAILED.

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

Implement `resolve_item` and `resolve_neighbor` with this exact pure core; `find_cache_entry_const` is a const three-entry loop and `projected_slot_at` returns only previous/current/next when valid:

```c
static wallpaper_runtime_neighbor_result_t resolve_slot(
    const wallpaper_runtime_t *runtime, const app_ui_wallpaper_slot_t *slot,
    int8_t direction, wallpaper_runtime_neighbor_t *out)
{
    if (runtime == NULL || out == NULL || slot == NULL || !slot->valid)
        return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
    memset(out, 0, sizeof(*out));
    out->item_id = slot->item.item_id;
    out->catalog_revision = runtime->state.carousel.catalog_revision;
    out->cache_generation = runtime->image_cache.generation;
    out->visible_index = slot->visible_index;
    out->direction = direction;
    const wallpaper_cache_entry_t *entry =
        find_cache_entry_const(runtime, out->item_id);
    if (entry == NULL || entry->state == WALLPAPER_CACHE_EMPTY ||
        entry->state == WALLPAPER_CACHE_STALE)
        return WALLPAPER_RUNTIME_NEIGHBOR_LOADING;
    if (entry->state == WALLPAPER_CACHE_FAILED)
        return WALLPAPER_RUNTIME_NEIGHBOR_FAILED;
    if (entry->state != WALLPAPER_CACHE_READY || entry->descriptor == NULL)
        return WALLPAPER_RUNTIME_NEIGHBOR_LOADING;
    out->descriptor = entry->descriptor;
    return WALLPAPER_RUNTIME_NEIGHBOR_READY;
}

wallpaper_runtime_neighbor_result_t wallpaper_runtime_resolve_neighbor(
    const wallpaper_runtime_t *runtime, uint32_t anchor_item_id,
    uint16_t anchor_visible_index, int8_t direction,
    wallpaper_runtime_neighbor_t *out)
{
    if (runtime == NULL || out == NULL || !runtime->state_seen ||
        runtime->obscured || (direction != -1 && direction != 1) ||
        runtime->state.navigation.projection.status !=
            APP_UI_WALLPAPER_PROJECTION_READY ||
        runtime->state.navigation.selection.item_id != anchor_item_id ||
        runtime->state.navigation.selection.visible_index != anchor_visible_index ||
        runtime->state.carousel.current.item.item_id != anchor_item_id ||
        runtime->state.carousel.current.visible_index != anchor_visible_index ||
        runtime->state.carousel.total_count < 2U) {
        if (out != NULL) memset(out, 0, sizeof(*out));
        return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
    }
    const app_ui_wallpaper_slot_t *slot = direction > 0
        ? &runtime->state.carousel.next : &runtime->state.carousel.previous;
    return resolve_slot(runtime, slot, direction, out);
}

wallpaper_runtime_neighbor_result_t wallpaper_runtime_resolve_item(
    const wallpaper_runtime_t *runtime, uint32_t item_id,
    wallpaper_runtime_neighbor_t *out)
{
    if (out == NULL) return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
    memset(out, 0, sizeof(*out));
    if (runtime == NULL || !runtime->state_seen || runtime->obscured || item_id == 0U)
        return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
    const app_ui_wallpaper_slot_t *slots[3] = {
        &runtime->state.carousel.previous, &runtime->state.carousel.current,
        &runtime->state.carousel.next };
    for (size_t i = 0; i < 3U; ++i)
        if (slots[i]->valid && slots[i]->item.item_id == item_id)
            return resolve_slot(runtime, slots[i], 0, out);
    return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
}
```

- [ ] **Step 6: Implement isolated local presentation state**

Add View-only `gesture_id`, `presentation_generation`, `settle_generation`, target descriptor/identity, and one terminal-seen flag. Zero is skipped. Implement one `navigation_terminal_once(result)` helper: compare the captured session/gesture/presentation generation, return immediately when `terminal_seen`, otherwise set it before invoking `navigation_presentation_terminal`. DOWN increments gesture and settle generation; qualifying UP increments presentation generation and calls `navigation_release` exactly once. DEFERRED never binds a descriptor and clamps `x` to [-40,40]. `wallpaper_view_present_queued()` rejects NULL/zero identity/NULL descriptor or another active generation, binds the supplied Runtime-owned descriptor, and starts the normal 220 ms generation-fenced native slide. Animation-ready calls `navigation_terminal_once(COMPLETED)` only for the captured generation. Cancellation increments settle generation before centering/clearing sources and calls `navigation_terminal_once(PREEMPTED)`; promotion uses `INTERRUPTED_PROMOTED`. Keep delete/hold/preview and source lifetime unchanged.

Task 3 adds the complete dormant-compatible production bodies now; Task 4 only changes which callback table is populated:

```c
static wallpaper_navigation_preview_t s_navigation_preview;
static uint64_t s_navigation_release_ms;
static uint32_t s_navigation_gesture_id,s_navigation_presentation_generation;
static bool s_navigation_terminal_seen,s_navigation_preview_valid;
static void navigation_terminal_once(wallpaper_navigation_presentation_result_t result) {
    if(s_navigation_terminal_seen||s_callbacks==NULL||
       s_callbacks->navigation_presentation_terminal==NULL||
       s_navigation_preview.session_epoch==0U||s_navigation_gesture_id==0U||
       s_navigation_presentation_generation==0U) return;
    s_navigation_terminal_seen=true;
    s_callbacks->navigation_presentation_terminal(
        s_navigation_preview.session_epoch,s_navigation_gesture_id,
        s_navigation_presentation_generation,result,s_callbacks->context);
}
static wallpaper_navigation_preview_result_t request_navigation_preview(
    int8_t direction) {
    memset(&s_navigation_preview,0,sizeof(s_navigation_preview));
    if(s_callbacks==NULL||s_callbacks->navigation_preview==NULL)
        return WALLPAPER_NAV_PREVIEW_REJECTED;
    const wallpaper_navigation_preview_result_t result=
        s_callbacks->navigation_preview(s_navigation_gesture_id,direction,
            &s_navigation_preview,s_callbacks->context);
    if(result==WALLPAPER_NAV_PREVIEW_READY) {
        const wallpaper_view_neighbor_t neighbor={
            .image=s_navigation_preview.neighbor.descriptor,
            .item_id=s_navigation_preview.neighbor.item_id,.direction=direction};
        if(!bind_horizontal_neighbor(&neighbor))
            return WALLPAPER_NAV_PREVIEW_REJECTED;
    } else clear_horizontal_neighbor();
    s_navigation_preview.result=result;return result;
}
static void resolve_navigation_release(void) {
    if(!s_release_pending) return;
    if(!s_release_wants_commit||s_callbacks==NULL||
       s_callbacks->navigation_release==NULL) {begin_horizontal_settle(false);return;}
    ++s_navigation_presentation_generation;
    if(s_navigation_presentation_generation==0U)++s_navigation_presentation_generation;
    s_navigation_terminal_seen=false;
    const wallpaper_navigation_release_result_t result=
        s_callbacks->navigation_release(s_navigation_gesture_id,
            s_drag.navigation_direction,&s_navigation_preview,
            s_navigation_presentation_generation,s_navigation_release_ms,
            s_callbacks->context);
    if(result==WALLPAPER_NAV_RELEASE_SUBMITTED_READY||
       result==WALLPAPER_NAV_RELEASE_QUEUED_READY) begin_horizontal_settle(true);
    else begin_horizontal_settle(false);
}
static void resolve_release(void) {
    if(s_callbacks!=NULL&&s_callbacks->navigation_release!=NULL) {
        resolve_navigation_release();return;
    }
    if(!s_release_pending) return;
    if(!s_navigation_accepted||!s_release_wants_commit) {
        begin_horizontal_settle(false);return;
    }
    if((s_data.transition_active||s_navigation_target_selected)&&
       s_data.neighbor_image!=NULL) begin_horizontal_settle(true);
    else if(s_data.neighbor_failed) begin_horizontal_settle(false);
    else start_ack_timer();
}
static bool start_queued_x_animation(lv_obj_t *object,int32_t from,int32_t to,
    lv_anim_completed_cb_t ready,uint32_t generation) {
    lv_anim_t animation;lv_anim_init(&animation);lv_anim_set_var(&animation,object);
    lv_anim_set_exec_cb(&animation,set_image_x);lv_anim_set_values(&animation,from,to);
    lv_anim_set_duration(&animation,WALLPAPER_VIEW_SETTLE_MS);
    lv_anim_set_path_cb(&animation,lv_anim_path_ease_out);
    lv_anim_set_ready_cb(&animation,ready);
    lv_anim_set_user_data(&animation,(void *)(uintptr_t)generation);
    return lv_anim_start(&animation)!=NULL;
}
bool wallpaper_view_present_queued(
    const wallpaper_view_navigation_presentation_t *presentation) {
    if(presentation==NULL||presentation->session_epoch==0U||
       presentation->gesture_id==0U||presentation->presentation_generation==0U||
       presentation->target.descriptor==NULL||presentation->target.item_id==0U||
       (presentation->target.direction!=-1&&presentation->target.direction!=1)||
       s_settling) return false;
    const wallpaper_view_neighbor_t neighbor={.image=presentation->target.descriptor,
        .item_id=presentation->target.item_id,.direction=presentation->target.direction};
    if(!bind_horizontal_neighbor(&neighbor)) return false;
    s_navigation_preview=(wallpaper_navigation_preview_t){
        .result=WALLPAPER_NAV_PREVIEW_READY,.neighbor=presentation->target,
        .session_epoch=presentation->session_epoch};
    s_navigation_gesture_id=presentation->gesture_id;
    s_navigation_presentation_generation=presentation->presentation_generation;
    s_navigation_terminal_seen=false;s_settling=true;s_settle_commits=true;
    s_active_horizontal_settle_generation=next_horizontal_settle_generation();
    const int32_t extent=wallpaper_view_extent();
    const int32_t origin=presentation->target.direction>0?extent:-extent;
    if(!start_queued_x_animation(s_neighbor_image,origin,0,NULL,0U)||
       !start_queued_x_animation(s_current_image,0,
           presentation->target.direction>0?-extent:extent,settle_ready,
           s_active_horizontal_settle_generation)) {
        cancel_animations();s_settling=false;s_settle_commits=false;
        clear_horizontal_neighbor();position_horizontal(0);return false;
    }
    return true;
}
wallpaper_navigation_presentation_result_t
wallpaper_view_cancel_navigation_presentation(wallpaper_navigation_preempt_reason_t reason) {
    (void)reason;cancel_animations();s_settling=false;s_settle_commits=false;
    position_horizontal(0);clear_horizontal_neighbor();
    navigation_terminal_once(WALLPAPER_NAV_PRESENTATION_PREEMPTED);
    return WALLPAPER_NAV_PRESENTATION_PREEMPTED;
}
```

Use the already-linked LVGL clock (`lv_tick_get`) and call this complete final-callback branch before the old branch in `input_event_cb`; Task 3 adds no `esp_timer` include or host fake dependency:

```c
static bool handle_final_navigation_event(lv_event_code_t code) {
    if(s_callbacks==NULL||s_callbacks->navigation_preview==NULL||
       s_callbacks->navigation_release==NULL) return false;
    lv_point_t point;read_point(&point);
    if(code==LV_EVENT_PRESSED) {
        interrupt_settle_for_new_gesture();
        ++s_navigation_gesture_id;if(s_navigation_gesture_id==0U)++s_navigation_gesture_id;
        s_navigation_preview=(wallpaper_navigation_preview_t){0};
        s_navigation_preview_valid=false;s_release_pending=false;
        s_release_wants_commit=false;wallpaper_view_drag_begin(&s_drag,point.x,point.y);
        return true;
    }
    if(code==LV_EVENT_PRESSING) {
        if(wallpaper_view_drag_update(&s_drag,point.x,point.y)!=
           WALLPAPER_VIEW_DRAG_HORIZONTAL) return true;
        const int8_t direction=s_drag.offset<0?1:-1;
        if(!s_navigation_preview_valid||
           s_navigation_preview.neighbor.direction!=direction) {
            s_navigation_preview_valid=true;
            (void)request_navigation_preview(direction);
        }
        int32_t offset=s_drag.offset;
        if(s_navigation_preview.result==WALLPAPER_NAV_PREVIEW_DEFERRED) {
            if(offset>40)offset=40;else if(offset<-40)offset=-40;
        } else if(s_navigation_preview.result==WALLPAPER_NAV_PREVIEW_REJECTED)
            offset/=4;
        position_horizontal(offset);return true;
    }
    if(code==LV_EVENT_RELEASED||code==LV_EVENT_PRESS_LOST||
       code==LV_EVENT_CANCEL) {
        s_release_pending=true;
        s_release_wants_commit=code==LV_EVENT_RELEASED&&
            abs(s_drag.offset)>=WALLPAPER_VIEW_COMMIT_PX&&s_navigation_preview_valid&&
            s_navigation_preview.result!=WALLPAPER_NAV_PREVIEW_REJECTED;
        s_navigation_release_ms=(uint64_t)lv_tick_get();
        resolve_release();return true;
    }
    return false;
}
```

Replace the two production functions with these complete dormant-compatible bodies:

```c
static void settle_ready(lv_anim_t *animation) {
    const uint32_t generation=
        (uint32_t)(uintptr_t)lv_anim_get_user_data(animation);
    if(generation==0U||generation!=s_active_horizontal_settle_generation) return;
    if(s_callbacks!=NULL&&s_callbacks->navigation_presentation_terminal!=NULL) {
        s_active_horizontal_settle_generation=0U;
        const bool committed=s_settle_commits;
        s_settling=false;s_settle_commits=false;s_settle_select_current=false;
        if(committed)
            navigation_terminal_once(WALLPAPER_NAV_PRESENTATION_COMPLETED);
        complete_interaction();return;
    }
    s_active_horizontal_settle_generation=0U;
    const bool commit=s_settle_commits;
    const bool select_current=s_settle_select_current;
    s_settling=false;s_settle_commits=false;s_settle_select_current=false;
    if(s_callbacks==NULL) return;
    if(commit&&s_callbacks->transition_complete!=NULL&&
       s_data.neighbor_item_id!=0U)
        s_callbacks->transition_complete(
            s_data.neighbor_item_id,s_callbacks->context);
    else if(select_current&&s_callbacks->transition_cancel!=NULL&&
            s_data.current_item_id!=0U)
        s_callbacks->transition_cancel(
            s_data.current_item_id,s_callbacks->context);
    complete_interaction();
}
static void interrupt_settle_for_new_gesture(void) {
    if(!s_settling) return;
    if(s_callbacks!=NULL&&s_callbacks->navigation_presentation_terminal!=NULL) {
        if(s_vertical_settling) return;
        const bool committed=s_settle_commits;
        cancel_animations();s_settling=false;s_settle_commits=false;
        s_settle_select_current=false;
        if(committed) navigation_terminal_once(
            WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED);
        complete_interaction();return;
    }
    const bool vertical_settle=s_vertical_settling;
    const bool authoritative_commit=!vertical_settle&&s_settle_commits&&
        s_navigation_target_selected;
    const bool cancel_transition=!authoritative_commit&&
        (s_settle_commits||s_settle_select_current);
    cancel_animations();s_settling=false;s_vertical_settling=false;
    s_settle_commits=false;s_settle_select_current=false;
    if(vertical_settle) return;
    if(valid(s_current_image)) lv_obj_set_pos(s_current_image,0,0);
    if(valid(s_neighbor_image)) {
        const int32_t origin=s_data.neighbor_image==NULL?0:
            (s_data.neighbor_direction>0?wallpaper_view_extent():
             -wallpaper_view_extent());
        lv_obj_set_pos(s_neighbor_image,origin,0);
    }
    if(authoritative_commit) complete_interaction();
    else if(cancel_transition&&s_callbacks!=NULL&&
            s_callbacks->transition_cancel!=NULL&&s_data.current_item_id!=0U)
        s_callbacks->transition_cancel(
            s_data.current_item_id,s_callbacks->context);
}
```

- [ ] **Step 7: Run GREEN and compatibility gate**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target wallpaper_runtime_test_run wallpaper_surface_test_run app_interaction_bindings_test_run home_navigation_test_run wallpaper_rebind_modal_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
```

Expected: direct final API tests pass; old Controller still emits only old commands and remains green; new lookup tests prove zero side effects; architecture gate records compatibility as Task 5 debt rather than claiming single ownership early.

- [ ] **Step 8: Commit and review Task 3**

```powershell
git add -- esp32/components/ui/apps/wallpaper/wallpaper_runtime.h esp32/components/ui/apps/wallpaper/wallpaper_runtime.c esp32/components/ui/apps/wallpaper/wallpaper_view.h esp32/components/ui/apps/wallpaper/wallpaper_view.c esp32/tests/host/fakes/include/lvgl.h esp32/tests/host/fakes/fake_lvgl.c esp32/tests/host/wallpaper_runtime_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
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
- Modify: `esp32/components/ui/ui.c`
- Modify: `esp32/components/ui/pages/ui_global_settings_bridge.c`
- Modify: `esp32/components/ui/pages/ui_wallpaper_rebind_modal.c`
- Modify: `esp32/components/ui/CMakeLists.txt`
- Modify: `esp32/tests/host/app_interaction_bindings_test.c`
- Modify: `esp32/tests/host/wallpaper_rebind_modal_test.c`
- Modify: `esp32/tests/host/CMakeLists.txt`
- Modify: `esp32/tests/architecture/launcher-wallpaper-layering.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1`

**Interfaces:**
- Consumes: Task 2 command/receipt/projection, Task 3 pure lookup/local presentation, Task 1 closer/lane.
- Produces: exact active-head/intent/visit enums and records; `WALLPAPER_NAVIGATION_QUEUE_CAPACITY 32U`; exact preempt/modal/tick APIs; sole production COMMIT/STATUS producer while closer remains sole BEGIN/END producer; state-first/tick-last ordering; bounded traces/parser.
- Compatibility: dormant old Runtime/Task/View symbols remain compiled only for focused legacy tests until Task 5. No firmware caller reaches them after this commit.

- [ ] **Step 1: Write the production-coupled RED model before changing production**

Extend `app_interaction_bindings_test.c`'s existing real Task/Controller/Runtime/View/Surface fixture with an eight-value fake `app_wallpaper_navigation_enqueue` lane and helpers `navigation_pump_lane_to_task`, `navigation_publish_task_state`, and `navigation_deliver_normalized_final`. Do not mock Controller, Runtime, View, Task, or the command router. Wire the exact real sources into the existing target:

```cmake
# wallpaper_navigation.c remains in this target from Task 1.
target_sources(app_interaction_bindings_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/tasks/task_runtime_command_router.c
    ${EEBADGE_PROJECT_ROOT}/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.c)
```

Add these named cases and runner calls:

```c
wallpaper_navigation_session_closer_init();
test_navigation_two_contact_topological_orders();
test_navigation_catalog_size_matrix_twenty_releases();
test_navigation_capacity_thirty_three_and_rejects_thirty_four();
test_navigation_deadline_and_uncertainty_matrix();
test_navigation_preemption_invalidation_and_reentry_matrix();
```

Use this exact value-lane fixture; `navigation_pump_lane_to_task` drains FIFO into the real `task_wallpaper_handle_command`, and `navigation_publish_task_state` repeatedly takes Task state and calls the same Runtime then Controller observer sequence as `ui_poll_timer`:

```c
static task_wallpaper_t s_wallpaper_task;
static app_ui_command_t s_navigation_lane[8];
static uint8_t s_navigation_head, s_navigation_count;
static uint64_t s_navigation_now_ms;
static uint8_t s_enqueue_failures_remaining;
static esp_err_t s_enqueue_failure = ESP_ERR_NO_MEM;
static app_ui_msg_t s_navigation_last_message;
static uint16_t s_fixture_total;
static bool s_fixture_holds_finals;
static bool s_held_worker_valid;
static task_wallpaper_worker_command_t s_held_worker;
static lv_obj_t *s_fixture_screen;
static void navigation_fixture_reset(void) {
    fake_lvgl_reset(); reset_command_counts(); reset_wallpaper_image_fake();
    memset(&s_wallpaper_task,0,sizeof(s_wallpaper_task));
    memset(s_navigation_lane,0,sizeof(s_navigation_lane));
    memset(&s_navigation_last_message,0,sizeof(s_navigation_last_message));
    memset(&s_held_worker,0,sizeof(s_held_worker));
    s_navigation_head=0U; s_navigation_count=0U; s_navigation_now_ms=0U;
    s_enqueue_failures_remaining=0U; s_enqueue_failure=ESP_ERR_NO_MEM;
    s_fixture_total=0U; s_fixture_holds_finals=false;
    s_held_worker_valid=false; s_fixture_screen=NULL;
}
static void navigation_fill_slot(app_ui_wallpaper_slot_t *slot,
    uint32_t item_id,uint16_t visible_index) {
    memset(slot,0,sizeof(*slot)); slot->valid=1U;
    slot->visible_index=visible_index; slot->item.item_id=item_id;
    slot->item.kind=APP_UI_WALLPAPER_ITEM_BUILT_IN;
    slot->item.available=1U;
}
esp_err_t app_wallpaper_navigation_enqueue(const app_ui_command_t *command) {
    if (command == NULL) return ESP_ERR_INVALID_ARG;
    assert(command->type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN ||
           command->type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END ||
           command->type == APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT ||
           command->type == APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS);
    if (s_enqueue_failures_remaining != 0U) {
        --s_enqueue_failures_remaining; return s_enqueue_failure;
    }
    if (s_navigation_count == 8U) return ESP_ERR_NO_MEM;
    s_navigation_lane[(s_navigation_head + s_navigation_count) % 8U] = *command;
    ++s_navigation_count;
    return ESP_OK;
}
static void navigation_pump_lane_to_task(uint64_t now_ms) {
    s_navigation_now_ms = now_ms;
    while (s_navigation_count != 0U) {
        const app_ui_command_t command = s_navigation_lane[s_navigation_head];
        s_navigation_head = (uint8_t)((s_navigation_head + 1U) % 8U);
        --s_navigation_count;
        assert(task_wallpaper_handle_command(&s_wallpaper_task, &command, now_ms));
    }
}
static void navigation_publish_task_state(void) {
    app_ui_msg_t message;
    while (task_wallpaper_take_state(&s_wallpaper_task, s_navigation_now_ms, &message)) {
        s_navigation_last_message = message;
        wallpaper_runtime_state(wallpaper_runtime_shared(), &message);
        wallpaper_controller_state(&message);
    }
}
static void fixture_projection_message(app_ui_msg_t *message,
    uint16_t total, uint16_t selected) {
    memset(message,0,sizeof(*message)); message->version=APP_UI_MSG_VERSION;
    message->size=sizeof(*message); message->app_id=APP_ID_WALLPAPER;
    app_ui_wallpaper_carousel_state_t *c=&message->payload.wallpaper.carousel;
    c->catalog_revision=1U; c->total_count=total;
    const uint16_t p=(uint16_t)((selected+total-1U)%total);
    const uint16_t n=(uint16_t)((selected+1U)%total);
    navigation_fill_slot(&c->previous,100U+p,p);
    navigation_fill_slot(&c->current,100U+selected,selected);
    navigation_fill_slot(&c->next,100U+n,n); c->selected_item_id=100U+selected;
    c->selected_visible_index=selected;
}
static void fixture_open(uint16_t total) {
    assert(total>=2U); navigation_fixture_reset(); s_fixture_total=total;
    task_wallpaper_init(&s_wallpaper_task);
    s_fixture_screen=lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(s_fixture_screen);
    app_ui_command_t open=APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER,APP_UI_CMD_OPEN_APP);
    open.sequence=1U; s_navigation_now_ms=1U;
    assert(task_wallpaper_handle_command(&s_wallpaper_task,&open,1U));
    navigation_publish_task_state();
    assert(s_navigation_last_message.payload.wallpaper.page==
           (uint8_t)WALLPAPER_PAGE_CAROUSEL);
    app_ui_command_t request=APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER,APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    request.sequence=2U; s_navigation_now_ms=2U;
    assert(task_wallpaper_handle_command(&s_wallpaper_task,&request,2U));
    task_wallpaper_worker_command_t load={0};
    assert(task_wallpaper_take_worker_command(&s_wallpaper_task,&load));
    app_ui_msg_t projection; fixture_projection_message(&projection,total,0U);
    task_wallpaper_worker_result_t result=normalized_fixture_result(&load,&projection);
    assert(task_wallpaper_enqueue_worker_result(&s_wallpaper_task,&result));
    assert(task_wallpaper_tick(&s_wallpaper_task,3U)); s_navigation_now_ms=3U;
    navigation_publish_task_state(); wallpaper_finish_cache_warm();
    wallpaper_navigation_session_closer_tick(4U);
    navigation_pump_lane_to_task(4U); navigation_publish_task_state();
    wallpaper_controller_navigation_snapshot_t ready;
    assert(wallpaper_controller_navigation_snapshot(&ready));
    assert(ready.visit_mode==WALLPAPER_NAVIGATION_VISIT_READY&&ready.input_enabled);
}
static wallpaper_navigation_release_result_t release(int8_t direction,uint64_t now_ms) {
    s_navigation_now_ms=now_ms; wallpaper_surface_t *surface=wallpaper_view_surface();
    const int32_t end_x=direction>0?120:280;
    wallpaper_press(surface->root,200,200);
    wallpaper_move(surface->root,direction>0?188:212,200);
    wallpaper_move(surface->root,end_x,200); wallpaper_release(surface->root,end_x,200);
    wallpaper_controller_navigation_tick(now_ms);
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    return (wallpaper_navigation_release_result_t)s.last_release_result;
}
static void deliver_worker_final(
    const task_wallpaper_worker_command_t *load,uint64_t now_ms) {
    app_ui_msg_t projection; fixture_projection_message(&projection,s_fixture_total,
        load->selected_visible_index);
    projection.payload.wallpaper.carousel.catalog_revision++;
    task_wallpaper_worker_result_t result=normalized_fixture_result(load,&projection);
    assert(task_wallpaper_enqueue_worker_result(&s_wallpaper_task,&result));
    assert(task_wallpaper_tick(&s_wallpaper_task,now_ms));
    navigation_publish_task_state(); wallpaper_controller_navigation_tick(now_ms);
}
static void finish_worker(uint64_t now_ms) {
    s_navigation_now_ms=now_ms; navigation_pump_lane_to_task(now_ms);
    navigation_publish_task_state();
    task_wallpaper_worker_command_t load={0};
    assert(task_wallpaper_take_worker_command(&s_wallpaper_task,&load));
    if(s_fixture_holds_finals) {
        assert(!s_held_worker_valid); s_held_worker=load;
        s_held_worker_valid=true; return;
    }
    deliver_worker_final(&load,now_ms);
}
static void hold_worker_finals(void) { s_fixture_holds_finals=true; }
static void release_worker_finals_in_order(void) {
    s_fixture_holds_finals=false;
    if(s_held_worker_valid) {
        const task_wallpaper_worker_command_t held=s_held_worker;
        s_held_worker_valid=false; deliver_worker_final(&held,++s_navigation_now_ms);
        if(fake_lvgl_active_animation_count()!=0U) fake_lvgl_finish_animations();
    }
    for(uint32_t guard=0;guard<256U;++guard) {
        wallpaper_controller_navigation_snapshot_t s;
        assert(wallpaper_controller_navigation_snapshot(&s));
        if(s.phase==WALLPAPER_NAV_HEAD_IDLE&&s.fifo_count==0U) return;
        ++s_navigation_now_ms; wallpaper_controller_navigation_tick(s_navigation_now_ms);
        if(s.phase==WALLPAPER_NAV_HEAD_POSTING||s.phase==WALLPAPER_NAV_HEAD_ADMISSION||
           s.phase==WALLPAPER_NAV_HEAD_PROJECTION) finish_worker(++s_navigation_now_ms);
        if(fake_lvgl_active_animation_count()!=0U) fake_lvgl_finish_animations();
    }
    assert(!"navigation model did not converge");
}
static void finish_all_navigation(uint64_t deadline_ms) {
    release_worker_finals_in_order();
    wallpaper_controller_navigation_tick(deadline_ms);
    if(fake_lvgl_active_animation_count()!=0U) fake_lvgl_finish_animations();
}
static void fixture_close(void) {
    wallpaper_controller_leave();
    wallpaper_navigation_session_closer_tick(++s_navigation_now_ms);
    navigation_pump_lane_to_task(s_navigation_now_ms);navigation_publish_task_state();
    wallpaper_navigation_session_closer_tick(++s_navigation_now_ms);
    wallpaper_controller_destroy();
    if(s_fixture_screen!=NULL) lv_obj_delete(s_fixture_screen);
    s_fixture_screen=NULL;
}
```

Implement the five model bodies exactly as follows; fixture `release(direction, now)` drives DOWN, the 12-pixel crossing MOVE, the 80-pixel MOVE, and UP through the real View, while `finish_worker(now)` returns the latest real Task LOAD identity as a structurally valid normalized result and then performs `navigation_publish_task_state()`:

```c
static void test_navigation_two_contact_topological_orders(void) {
    for (uint8_t second = 0; second < 3; ++second)
    for (uint8_t animation = 0; animation < 4; ++animation)
    for (uint8_t duplicate = 0; duplicate < 3; ++duplicate) {
        fixture_open(4); wallpaper_controller_navigation_snapshot_t before,after;
        assert(wallpaper_controller_navigation_snapshot(&before));
        assert(release(+1,0)!=WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        if(animation==0) {                               /* settle before ACCEPTED */
            assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
            fake_lvgl_finish_animations();
        }
        if(second==0) assert(release(-1,1)!=WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        navigation_pump_lane_to_task(2); navigation_publish_task_state();
        if(animation==1) {                               /* settle after ACCEPTED, before final */
            assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
            fake_lvgl_finish_animations();
        }
        if(second==1) assert(release(-1,3)!=WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        if(animation==3)                                 /* capture, withhold, later fire stale */
            assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
        finish_worker(5);
        if(animation==2) {                               /* final before settle */
            assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
            fake_lvgl_finish_animations();
        }
        if(second==2) assert(release(-1,6)!=WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        if(duplicate==1) wallpaper_controller_state(&s_navigation_last_message);
        if(duplicate==2) {
            app_ui_msg_t stale=s_navigation_last_message;
            if(stale.sequence!=0U) --stale.sequence;
            wallpaper_controller_state(&stale);
        }
        finish_all_navigation(20);
        assert(wallpaper_controller_navigation_snapshot(&after));
        assert(after.qualified-before.qualified==2U);
        assert(after.task_applied-before.task_applied==2U);
        assert(after.presented-before.presented==2U);
        assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
        if(animation==3) {
            const uint32_t presented=after.presented;
            fake_lvgl_fire_captured_animation_callbacks();
            assert(wallpaper_controller_navigation_snapshot(&after));
            assert(after.presented==presented&&after.phase==WALLPAPER_NAV_HEAD_IDLE);
        }
        fixture_close();
    }
}
static void test_navigation_catalog_size_matrix_twenty_releases(void) {
    const uint8_t totals[] = {2,3,4,7}, holds[] = {1,2,3,20};
    for (size_t t=0;t<4;++t) for (uint8_t alternating=0;alternating<2;++alternating)
    for (size_t h=0;h<4;++h) {
        fixture_open(totals[t]); uint16_t model=0;
        wallpaper_controller_navigation_snapshot_t before,after;
        assert(wallpaper_controller_navigation_snapshot(&before));
        for (uint32_t g=1;g<=20;++g) {
            const int8_t d = alternating && !(g&1U) ? -1 : +1;
            const uint64_t release_ms=(uint64_t)g*10U;
            release(d,release_ms);
            model=(uint16_t)((model+totals[t]+d)%totals[t]);
            if(g==holds[h]) hold_worker_finals();
            wallpaper_controller_navigation_snapshot_t cadence;
            assert(wallpaper_controller_navigation_snapshot(&cadence));
            if(!s_held_worker_valid&&
               (cadence.phase==WALLPAPER_NAV_HEAD_POSTING||
                cadence.phase==WALLPAPER_NAV_HEAD_ADMISSION||
                cadence.phase==WALLPAPER_NAV_HEAD_PROJECTION))
                finish_worker(release_ms+1U);
            if(!s_fixture_holds_finals&&fake_lvgl_active_animation_count()!=0U)
                fake_lvgl_finish_animations();
            if(g<holds[h]) {
                assert(wallpaper_controller_navigation_snapshot(&cadence));
                assert(cadence.phase==WALLPAPER_NAV_HEAD_IDLE&&cadence.fifo_count==0U);
            } else if(g==holds[h]) {
                assert(s_fixture_holds_finals&&s_held_worker_valid);
            }
        }
        release_worker_finals_in_order(); finish_all_navigation(2000);
        assert(wallpaper_controller_navigation_snapshot(&after));
        assert(s_navigation_last_message.payload.wallpaper.navigation.selection.visible_index==model);
        assert(after.task_applied-before.task_applied==20U);
        assert(after.task_degraded==before.task_degraded);
        assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
        assert(after.input_enabled&&lv_obj_get_x(
            wallpaper_view_surface()->current_image)==0);
        fixture_close();
    }
}
static void test_navigation_capacity_thirty_three_and_rejects_thirty_four(void) {
    for (uint8_t alternating=0;alternating<2;++alternating) {
        fixture_open(7); hold_worker_finals();
        wallpaper_controller_navigation_snapshot_t before;
        assert(wallpaper_controller_navigation_snapshot(&before));
        for (uint32_t g=1;g<=33;++g)
            assert(release(alternating && !(g&1U) ? -1 : +1, g) !=
                   WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        assert(release(+1, 34) == WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        wallpaper_controller_navigation_snapshot_t s;
        assert(wallpaper_controller_navigation_snapshot(&s));
        assert(s.phase != WALLPAPER_NAV_HEAD_IDLE && s.fifo_count == 32U);
        assert(s.last_gesture_id==34U&&s.rejected-before.rejected==1U);
        assert(s_navigation_count<=8U);
        release_worker_finals_in_order(); finish_all_navigation(4000);
        assert(wallpaper_controller_navigation_snapshot(&s));
        assert(s.task_applied-before.task_applied==33U);
        assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&s.fifo_count==0U);
        fixture_close();
    }
}
static void run_post_attempt_case(uint8_t success_attempt,
    esp_err_t final_result,bool expect_reject) {
    fixture_open(3); wallpaper_controller_navigation_snapshot_t before,s;
    assert(wallpaper_controller_navigation_snapshot(&before));
    s_enqueue_failure=ESP_ERR_NO_MEM;
    s_enqueue_failures_remaining=expect_reject?3U:(uint8_t)(success_attempt-1U);
    (void)release(+1,0U);
    wallpaper_controller_navigation_tick(19U);
    wallpaper_controller_navigation_tick(20U);
    wallpaper_controller_navigation_tick(39U);
    wallpaper_controller_navigation_tick(40U);
    assert(wallpaper_controller_navigation_snapshot(&s));
    if(expect_reject) {
        assert(final_result==ESP_ERR_NO_MEM&&s.phase==WALLPAPER_NAV_HEAD_IDLE);
        assert(s.rejected==before.rejected+1U&&s.active_request_sequence==0U);
    } else {
        assert(s.phase==WALLPAPER_NAV_HEAD_ADMISSION&&s.active_request_sequence!=0U);
        finish_worker(41U); fake_lvgl_finish_animations();
    }
    fixture_close();
}
static void run_deadline_edge(uint64_t edge,bool receipt_before_tick) {
    fixture_open(3); (void)release(+1,0U);
    if(receipt_before_tick) {
        navigation_pump_lane_to_task(edge); navigation_publish_task_state();
        wallpaper_controller_navigation_tick(edge);
    } else {
        wallpaper_controller_navigation_tick(edge);
    }
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    if(edge<500U) assert(s.phase==WALLPAPER_NAV_HEAD_ADMISSION);
    else if(receipt_before_tick) assert(s.phase==WALLPAPER_NAV_HEAD_PROJECTION);
    else assert(s.phase==WALLPAPER_NAV_HEAD_UNCERTAIN);
    fixture_close();
}
static void run_status_case(app_ui_wallpaper_navigation_query_result_t result,
    wallpaper_navigation_visit_mode_t expected_mode) {
    fixture_open(3); (void)release(+1,0U);
    wallpaper_controller_navigation_tick(500U);
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.phase==WALLPAPER_NAV_HEAD_UNCERTAIN&&s.active_query_nonce!=0U);
    app_ui_msg_t answer=s_navigation_last_message; ++answer.sequence;
    app_ui_wallpaper_navigation_state_t *n=&answer.payload.wallpaper.navigation;
    n->query=(app_ui_wallpaper_navigation_query_state_t){
        .session_epoch=s.active_session_epoch,.query_nonce=s.active_query_nonce,
        .request_sequence=s.active_request_sequence,
        .requested_digest=s.active_payload_digest,
        .canonical_digest=s.active_payload_digest,.result=(uint8_t)result};
    if(result==APP_UI_WALLPAPER_NAV_QUERY_MATCH)
        n->receipt=(app_ui_wallpaper_navigation_receipt_t){
            .session_epoch=s.active_session_epoch,
            .request_sequence=s.active_request_sequence,
            .payload_digest=s.active_payload_digest,
            .result=APP_UI_WALLPAPER_NAV_ACCEPTED,.projecting=1U};
    wallpaper_controller_state(&answer);
    assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.visit_mode==expected_mode);
    if(result==APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED)
        assert(s.phase==WALLPAPER_NAV_HEAD_IDLE);
    if(result==APP_UI_WALLPAPER_NAV_QUERY_DIGEST_CONFLICT||
       result==APP_UI_WALLPAPER_NAV_QUERY_SESSION_MISMATCH)
        assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&
               s.visit_mode==WALLPAPER_NAVIGATION_FENCED_UNCERTAIN);
    fixture_close();
}
static void run_status_exhaustion_case(void) {
    fixture_open(3); (void)release(+1,0U);
    s_enqueue_failure=ESP_ERR_NO_MEM; s_enqueue_failures_remaining=3U;
    wallpaper_controller_navigation_tick(500U);
    wallpaper_controller_navigation_tick(520U);
    wallpaper_controller_navigation_tick(540U);
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&
           s.visit_mode==WALLPAPER_NAVIGATION_FENCED_UNCERTAIN);
    fixture_close();
}
static void run_second_500ms_timeout_case(void) {
    fixture_open(3); (void)release(+1,0U);
    wallpaper_controller_navigation_tick(500U);
    wallpaper_controller_navigation_tick(1000U);
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&
           s.visit_mode==WALLPAPER_NAVIGATION_FENCED_UNCERTAIN);
    fixture_close();
}
static void run_presentation_deadline_edge(uint64_t edge,bool expect_timeout) {
    fixture_open(3); (void)release(+1,0U); finish_worker(5U);
    wallpaper_controller_navigation_snapshot_t before,s;
    assert(wallpaper_controller_navigation_snapshot(&before));
    wallpaper_controller_navigation_tick(5U+edge);
    assert(wallpaper_controller_navigation_snapshot(&s));
    if(expect_timeout) assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&
        s.presented==before.presented+1U);
    else assert(s.phase==WALLPAPER_NAV_HEAD_PRESENTATION);
    fixture_close();
}
static void run_preempt_case(wallpaper_navigation_preempt_reason_t reason,
    wallpaper_navigation_head_phase_t phase) {
    fixture_open(3);
    if(phase==WALLPAPER_NAV_HEAD_POSTING) {
        s_enqueue_failures_remaining=1U; (void)release(+1,0U);
    } else {
        (void)release(+1,0U);
        if(phase==WALLPAPER_NAV_HEAD_PROJECTION||
           phase==WALLPAPER_NAV_HEAD_PRESENTATION) {
            navigation_pump_lane_to_task(1U); navigation_publish_task_state();
        }
        if(phase==WALLPAPER_NAV_HEAD_PRESENTATION) finish_worker(2U);
        if(phase==WALLPAPER_NAV_HEAD_UNCERTAIN) {
            assert(s_navigation_count==1U); /* COMMIT posted, receipt withheld */
            wallpaper_controller_navigation_tick(500U);
        }
    }
    wallpaper_controller_navigation_snapshot_t before,after;
    assert(wallpaper_controller_navigation_snapshot(&before));
    assert(before.phase==phase);
    wallpaper_controller_preempt_navigation(reason);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.fifo_count==0U&&after.input_enabled==0U);
    if(phase==WALLPAPER_NAV_HEAD_POSTING)
        assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.rejected==before.rejected+1U);
    if(phase==WALLPAPER_NAV_HEAD_ADMISSION||phase==WALLPAPER_NAV_HEAD_PROJECTION||
       phase==WALLPAPER_NAV_HEAD_UNCERTAIN)
        assert(after.phase==before.phase&&after.submitted==before.submitted);
    if(phase==WALLPAPER_NAV_HEAD_PRESENTATION) {
        assert(after.presented==before.presented+1U);
        assert(after.phase==WALLPAPER_NAV_HEAD_IDLE);
    }
    fixture_close();
}
static void deliver_controller_replacement(uint8_t reason,uint32_t item,
    uint16_t index,bool increment_generation) {
    app_ui_msg_t m=s_navigation_last_message; ++m.sequence;
    app_ui_wallpaper_committed_selection_t *selection=
        &m.payload.wallpaper.navigation.selection;
    if(increment_generation) ++selection->generation;
    selection->item_id=item; selection->visible_index=index; selection->reason=reason;
    m.payload.wallpaper.navigation.projection.status=APP_UI_WALLPAPER_PROJECTION_READY;
    m.payload.wallpaper.carousel.current.item.item_id=item;
    m.payload.wallpaper.carousel.current.visible_index=index;
    wallpaper_runtime_state(wallpaper_runtime_shared(),&m);
    wallpaper_controller_state(&m); s_navigation_last_message=m;
}
static void run_identity_survives_revision_case(void) {
    fixture_open(4); const uint32_t generation=
        s_navigation_last_message.payload.wallpaper.navigation.selection.generation;
    ++s_navigation_last_message.payload.wallpaper.carousel.catalog_revision;
    wallpaper_controller_state(&s_navigation_last_message);
    assert(s_navigation_last_message.payload.wallpaper.navigation.selection.generation==generation);
    fixture_close();
}
static void run_identity_survives_reorder_case(void) {
    fixture_open(4); const uint32_t generation=
        s_navigation_last_message.payload.wallpaper.navigation.selection.generation;
    deliver_controller_replacement(APP_UI_WALLPAPER_SELECTION_REORDER,100U,2U,false);
    assert(s_navigation_last_message.payload.wallpaper.navigation.selection.generation==generation);
    fixture_close();
}
static void run_reserve_replacement_case(void) {
    fixture_open(4); (void)release(+1,0U); (void)release(+1,1U);
    const uint32_t generation=s_navigation_last_message.payload.wallpaper.navigation.selection.generation;
    deliver_controller_replacement(APP_UI_WALLPAPER_SELECTION_RESERVE_EVICTION,900U,0U,true);
    wallpaper_controller_navigation_snapshot_t s; assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.fifo_count==0U&&s.anchor_item_id==900U&&
           s_navigation_last_message.payload.wallpaper.navigation.selection.generation==generation+1U);
    fixture_close();
}
static void run_factory_reset_replacement_case(void) {
    fixture_open(4); (void)release(+1,0U);
    deliver_controller_replacement(APP_UI_WALLPAPER_SELECTION_FACTORY_RESET,100U,0U,true);
    wallpaper_controller_navigation_snapshot_t s; assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.fifo_count==0U&&s.anchor_item_id==100U); fixture_close();
}
static void run_leave_begin_end_reentry_case(void) {
    fixture_open(3); wallpaper_controller_leave();
    assert(s_navigation_count>=1U);
    assert(s_navigation_lane[s_navigation_head].type==APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    wallpaper_controller_destroy(); lv_obj_delete(s_fixture_screen); s_fixture_screen=NULL;
    s_fixture_screen=lv_obj_create(NULL); build_and_enter_wallpaper_controller(s_fixture_screen);
    wallpaper_navigation_session_closer_tick(++s_navigation_now_ms);
    bool saw_end=false,saw_begin_after=false;
    for(uint8_t i=0;i<s_navigation_count;++i) {
        app_ui_command_type_t type=s_navigation_lane[(s_navigation_head+i)%8U].type;
        if(type==APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END) saw_end=true;
        if(type==APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN&&saw_end) saw_begin_after=true;
    }
    assert(saw_end&&saw_begin_after); fixture_close();
}
static void run_late_old_session_callback_case(void) {
    fixture_open(3); const app_ui_msg_t old=s_navigation_last_message;
    wallpaper_controller_leave(); wallpaper_controller_destroy();
    lv_obj_delete(s_fixture_screen); s_fixture_screen=lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(s_fixture_screen);
    wallpaper_navigation_session_closer_tick(++s_navigation_now_ms);
    navigation_pump_lane_to_task(++s_navigation_now_ms); navigation_publish_task_state();
    wallpaper_controller_navigation_snapshot_t before,after;
    assert(wallpaper_controller_navigation_snapshot(&before));
    wallpaper_controller_state(&old);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.active_session_epoch==before.active_session_epoch&&
           after.task_applied==before.task_applied);
    fixture_close();
}
static void test_navigation_deadline_and_uncertainty_matrix(void) {
    run_post_attempt_case(1, ESP_OK, false); run_post_attempt_case(2, ESP_OK, false);
    run_post_attempt_case(3, ESP_OK, false); run_post_attempt_case(3, ESP_ERR_NO_MEM, true);
    run_deadline_edge(499, false); run_deadline_edge(500, true);
    run_deadline_edge(500, false);
    run_status_case(APP_UI_WALLPAPER_NAV_QUERY_MATCH, WALLPAPER_NAVIGATION_VISIT_READY);
    run_status_case(APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED, WALLPAPER_NAVIGATION_VISIT_READY);
    run_status_case(APP_UI_WALLPAPER_NAV_QUERY_DIGEST_CONFLICT, WALLPAPER_NAVIGATION_FENCED_UNCERTAIN);
    run_status_case(APP_UI_WALLPAPER_NAV_QUERY_SESSION_MISMATCH, WALLPAPER_NAVIGATION_FENCED_UNCERTAIN);
    run_status_exhaustion_case(); run_second_500ms_timeout_case();
    run_presentation_deadline_edge(499, false); run_presentation_deadline_edge(500, true);
}
static void test_navigation_preemption_invalidation_and_reentry_matrix(void) {
    const wallpaper_navigation_preempt_reason_t p[] = {
        WALLPAPER_NAV_PREEMPT_SETTINGS, WALLPAPER_NAV_PREEMPT_REBIND_MODAL,
        WALLPAPER_NAV_PREEMPT_DELETE, WALLPAPER_NAV_PREEMPT_LEAVE };
    for (size_t i=0;i<4;++i) for (int phase=WALLPAPER_NAV_HEAD_POSTING;
         phase<=WALLPAPER_NAV_HEAD_UNCERTAIN;++phase)
        run_preempt_case(p[i], (wallpaper_navigation_head_phase_t)phase);
    run_identity_survives_revision_case(); run_identity_survives_reorder_case();
    run_reserve_replacement_case(); run_factory_reset_replacement_case();
    run_leave_begin_end_reentry_case(); run_late_old_session_callback_case();
}
```

The deadline helpers set the fake enqueue return sequence explicitly and call tick at 0/19/20/39/40 ms; attempt 1/2/3 success must enter ADMISSION and a third `ESP_ERR_NO_MEM` must reject without STATUS. `run_deadline_edge` delivers the canonical receipt immediately before or after the state-first poll at 499/500. STATUS helpers pump the real command through Task and deliver the exact nonce; conflict/mismatch/exhaustion/second-timeout require `FENCED_UNCERTAIN`, zero live timer, empty FIFO, and an immutable diagnostic snapshot. Presentation edge helpers deliver the terminal before or after the 499/500 state-first poll. Preemption helpers assert POSTING unposted work is locally rejected, ADMISSION/PROJECTION/UNCERTAIN remains submitted diagnostic, PRESENTATION gets exactly one View terminal, every timer identity is invalidated, Settings/rebind/delete behavior is preserved, and leave/re-entry observes END(A) before BEGIN(B).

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
typedef struct {
    wallpaper_navigation_active_head_t active;
    wallpaper_navigation_intent_t fifo[WALLPAPER_NAVIGATION_QUEUE_CAPACITY];
    wallpaper_navigation_head_phase_t phase;
    wallpaper_navigation_visit_mode_t visit_mode;
    uint8_t fifo_count, fifo_head, fifo_tail, reserved;
    uint32_t anchor_item_id, active_request_sequence, active_payload_digest;
    uint32_t active_target_item_id, active_presentation_generation;
    uint64_t active_session_epoch;
    uint32_t active_query_nonce;
    uint32_t qualified, submitted, queued, rejected;
    uint32_t task_applied, task_rejected, task_degraded, presented;
    uint32_t last_gesture_id;
    uint8_t last_release_result, input_enabled;
    uint8_t reserved2[2];
} wallpaper_controller_navigation_snapshot_t;
```

Keep `wallpaper_navigation_active_head_t` byte-for-byte equal to the approved spec. Add the frozen payload as this private sibling in Controller's existing private navigation state, never in the public active-head record:

```c
app_ui_wallpaper_navigation_command_t active_commit_payload;
bool active_commit_payload_valid;
```

Freeze that sibling once on IDLE->POSTING. Every initial/retry post uses this one function, so all three attempts retain the same request sequence, payload bytes, and digest; STATUS copies only the frozen request/digest proof:

```c
static esp_err_t post_frozen_commit(void) {
    wallpaper_navigation_active_head_t *active=&s_controller.navigation.active;
    assert(active->phase==WALLPAPER_NAV_HEAD_POSTING);
    assert(s_controller.navigation.active_commit_payload_valid);
    app_ui_command_t command=APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER,APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT);
    command.sequence=active->request_sequence;
    command.payload.wallpaper_navigation=
        s_controller.navigation.active_commit_payload;
    ++active->post_attempts;
    return app_wallpaper_navigation_enqueue(&command);
}
```

Add this declaration to `wallpaper_controller.h` and this complete immutable value-copy body to `wallpaper_controller.c`:

```c
bool wallpaper_controller_navigation_snapshot(
    wallpaper_controller_navigation_snapshot_t *snapshot);

bool wallpaper_controller_navigation_snapshot(
    wallpaper_controller_navigation_snapshot_t *snapshot) {
    if(snapshot==NULL) return false;
    const wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    *snapshot=(wallpaper_controller_navigation_snapshot_t){
        .active=n->active,.phase=n->active.phase,.visit_mode=n->visit_mode,
        .fifo_count=n->fifo_count,.fifo_head=n->fifo_head,.fifo_tail=n->fifo_tail,
        .anchor_item_id=n->anchor_item_id,
        .active_request_sequence=n->active.request_sequence,
        .active_payload_digest=n->active.payload_digest,
        .active_target_item_id=n->active_commit_payload.target_item_id,
        .active_presentation_generation=n->active.presentation_generation,
        .active_session_epoch=n->session_epoch,.active_query_nonce=n->active.query_nonce,
        .qualified=n->qualified,.submitted=n->submitted,.queued=n->queued,
        .rejected=n->rejected,.task_applied=n->task_applied,
        .task_rejected=n->task_rejected,.task_degraded=n->task_degraded,
        .presented=n->presented,.last_gesture_id=n->last_gesture_id,
        .last_release_result=n->last_release_result,.input_enabled=n->input_enabled};
    memcpy(snapshot->fifo,n->fifo,sizeof(snapshot->fifo));
    return true;
}
```

It reads no Runtime/View pointer and performs no callback, allocation, timer, or state transition; the fixture links this real body from `wallpaper_controller.c`.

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

Use this private Controller record in `wallpaper_controller.c`; it keeps the frozen COMMIT beside, rather than inside, the approved active-head type:

```c
typedef enum {
    WALLPAPER_NAV_TIMER_NONE=0,
    WALLPAPER_NAV_TIMER_POST_RETRY,
    WALLPAPER_NAV_TIMER_ADMISSION,
    WALLPAPER_NAV_TIMER_STATUS_RETRY,
    WALLPAPER_NAV_TIMER_STATUS_DEADLINE,
    WALLPAPER_NAV_TIMER_PRESENTATION,
} wallpaper_navigation_timer_kind_t;
typedef struct {
    wallpaper_navigation_active_head_t active;
    app_ui_wallpaper_navigation_command_t active_commit_payload;
    bool active_commit_payload_valid,active_presentation_started;
    wallpaper_navigation_intent_t fifo[WALLPAPER_NAVIGATION_QUEUE_CAPACITY];
    uint8_t fifo_head,fifo_tail,fifo_count;
    wallpaper_navigation_visit_mode_t visit_mode;
    uint64_t session_epoch,next_session_epoch,next_timer_identity,last_now_ms;
    uint64_t timer_identity,timer_due_ms;
    wallpaper_navigation_timer_kind_t timer_kind;
    uint32_t command_sequence,next_query_nonce;
    uint32_t anchor_item_id,anchor_catalog_revision,selection_generation;
    uint16_t anchor_visible_index;
    wallpaper_navigation_active_head_t unresolved_active;
    app_ui_wallpaper_navigation_command_t unresolved_payload;
    bool unresolved_valid,input_enabled;
    uint32_t qualified,submitted,queued,rejected;
    uint32_t task_applied,task_rejected,task_degraded,presented;
    uint32_t traced_receipt_request,traced_receipt_digest;
    uint32_t traced_projection_generation;
    uint32_t last_gesture_id;
    uint8_t last_release_result,traced_receipt_result,traced_projection_status;
} wallpaper_navigation_controller_private_t;
typedef struct {
    wallpaper_navigation_controller_private_t navigation;
} wallpaper_controller_state_t;
static wallpaper_controller_state_t s_controller;
```

Controller state embeds one `wallpaper_navigation_controller_private_t navigation`. Static assert `sizeof(wallpaper_navigation_intent_t) == 48U` and FIFO bytes 1536.

Have `wallpaper_controller.h` include `wallpaper_view.h` for `wallpaper_navigation_preempt_reason_t`, then publish these exact Controller signatures:

```c
void wallpaper_controller_preempt_navigation(
    wallpaper_navigation_preempt_reason_t reason);
bool wallpaper_controller_prepare_modal_preemption(void);
void wallpaper_controller_navigation_tick(uint64_t now_ms);
bool wallpaper_controller_navigation_snapshot(
    wallpaper_controller_navigation_snapshot_t *snapshot);
```

- [ ] **Step 4: Integrate session closer and implement preview/release admission**

Add these complete callbacks and lifecycle seams. They do not name a target in a queued intent; only the pure preview carries a transient descriptor/identity:

```c
static void consider_fifo(uint64_t now_ms);
static bool navigation_next_u32(uint32_t *counter,uint32_t *value) {
    if(counter==NULL||value==NULL||*counter==UINT32_MAX) return false;
    *value=++*counter; return *value!=0U;
}
static bool navigation_next_u64(uint64_t *counter,uint64_t *value) {
    if(counter==NULL||value==NULL||*counter==UINT64_MAX) return false;
    *value=++*counter; return *value!=0U;
}
static uint32_t navigation_predecessor_gesture(void) {
    const wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    if(n->fifo_count!=0U) {
        const uint8_t tail=(uint8_t)((n->fifo_tail+
            WALLPAPER_NAVIGATION_QUEUE_CAPACITY-1U)%WALLPAPER_NAVIGATION_QUEUE_CAPACITY);
        return n->fifo[tail].gesture_id;
    }
    return n->active.phase==WALLPAPER_NAV_HEAD_IDLE?0U:n->active.intent.gesture_id;
}
static wallpaper_navigation_preview_result_t navigation_preview(
    uint32_t gesture_id,int8_t direction,
    wallpaper_navigation_preview_t *preview,void *context) {
    (void)context; wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    if(preview==NULL) return WALLPAPER_NAV_PREVIEW_REJECTED;
    memset(preview,0,sizeof(*preview)); preview->result=WALLPAPER_NAV_PREVIEW_REJECTED;
    if(gesture_id==0U||(direction!=-1&&direction!=1)||!n->input_enabled||
       n->visit_mode!=WALLPAPER_NAVIGATION_VISIT_READY||
       s_state.delete_state!=APP_UI_WALLPAPER_DELETE_CLOSED||s_state.hold_active)
        return preview->result;
    preview->session_epoch=n->session_epoch;
    preview->selection_generation=n->selection_generation;
    const wallpaper_runtime_neighbor_result_t resolved=
        wallpaper_runtime_resolve_neighbor(&s_runtime,n->anchor_item_id,
            n->anchor_visible_index,direction,&preview->neighbor);
    if(resolved==WALLPAPER_RUNTIME_NEIGHBOR_READY)
        preview->result=WALLPAPER_NAV_PREVIEW_READY;
    else if((n->active.phase!=WALLPAPER_NAV_HEAD_IDLE||n->fifo_count!=0U)&&
            resolved!=WALLPAPER_RUNTIME_NEIGHBOR_FAILED)
        preview->result=WALLPAPER_NAV_PREVIEW_DEFERRED;
    return preview->result;
}
static wallpaper_navigation_release_result_t navigation_release(
    uint32_t gesture_id,int8_t direction,
    const wallpaper_navigation_preview_t *preview,
    uint32_t presentation_generation,uint64_t release_ms,void *context) {
    (void)context; wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    if(n->qualified!=UINT32_MAX) ++n->qualified;
    n->last_gesture_id=gesture_id;
    wallpaper_navigation_release_result_t rejected=WALLPAPER_NAV_RELEASE_REJECTED_BLOCKED;
    if(preview==NULL||gesture_id==0U||presentation_generation==0U||
       (direction!=-1&&direction!=1)||preview->session_epoch!=n->session_epoch||
       !n->input_enabled||n->visit_mode!=WALLPAPER_NAVIGATION_VISIT_READY||
       s_state.delete_state!=APP_UI_WALLPAPER_DELETE_CLOSED||s_state.hold_active||
       (preview->result!=WALLPAPER_NAV_PREVIEW_READY&&
        preview->result!=WALLPAPER_NAV_PREVIEW_DEFERRED)) {
        if(preview!=NULL&&preview->session_epoch!=n->session_epoch)
            rejected=WALLPAPER_NAV_RELEASE_REJECTED_STALE;
        goto reject;
    }
    if(n->fifo_count==WALLPAPER_NAVIGATION_QUEUE_CAPACITY) {
        rejected=WALLPAPER_NAV_RELEASE_REJECTED_FULL; goto reject;
    }
    wallpaper_navigation_intent_t intent={
        .session_epoch=n->session_epoch,.release_ms=release_ms,
        .gesture_id=gesture_id,.predecessor_gesture_id=navigation_predecessor_gesture(),
        .selection_generation=preview->selection_generation,
        .catalog_revision=n->anchor_catalog_revision,
        .anchor_item_id=n->anchor_item_id,.anchor_visible_index=n->anchor_visible_index,
        .direction=direction,.preview_result=(uint8_t)preview->result,
        .presentation_generation=presentation_generation};
    n->fifo[n->fifo_tail]=intent;
    n->fifo_tail=(uint8_t)((n->fifo_tail+1U)%WALLPAPER_NAVIGATION_QUEUE_CAPACITY);
    ++n->fifo_count;
    const bool submits_now=n->active.phase==WALLPAPER_NAV_HEAD_IDLE&&n->fifo_count==1U;
    wallpaper_navigation_release_result_t accepted;
    if(submits_now) accepted=WALLPAPER_NAV_RELEASE_SUBMITTED_READY;
    else if(preview->result==WALLPAPER_NAV_PREVIEW_READY)
        accepted=WALLPAPER_NAV_RELEASE_QUEUED_READY;
    else accepted=WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED;
    if(accepted==WALLPAPER_NAV_RELEASE_SUBMITTED_READY) {
        if(n->submitted!=UINT32_MAX) ++n->submitted;
    } else if(n->queued!=UINT32_MAX) ++n->queued;
    n->last_release_result=(uint8_t)accepted; consider_fifo(release_ms);
    return accepted;
reject:
    if(n->rejected!=UINT32_MAX) ++n->rejected;
    n->last_release_result=(uint8_t)rejected; return rejected;
}
static bool navigation_begin_visit(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    uint64_t epoch=0U;
    if(!navigation_next_u64(&n->next_session_epoch,&epoch)) {
        n->visit_mode=WALLPAPER_NAVIGATION_SESSION_UNAVAILABLE;
        n->input_enabled=false; return false;
    }
    memset(&n->active,0,sizeof(n->active)); memset(n->fifo,0,sizeof(n->fifo));
    n->fifo_head=n->fifo_tail=n->fifo_count=0U; n->session_epoch=epoch;
    n->visit_mode=WALLPAPER_NAVIGATION_VISIT_READY;n->input_enabled=false;
    n->active_commit_payload_valid=false;n->active_presentation_started=false;
    n->unresolved_valid=false;
    if(!wallpaper_navigation_session_closer_request_begin(epoch,now_ms)) {
        n->visit_mode=WALLPAPER_NAVIGATION_SESSION_UNAVAILABLE;return false;
    }
    return true;
}
static void navigation_observe_session(uint64_t active_epoch,uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    wallpaper_navigation_session_closer_observe_active(active_epoch,now_ms);
    if(active_epoch==n->session_epoch&&n->visit_mode==WALLPAPER_NAVIGATION_VISIT_READY)
        n->input_enabled=true;
}
static void navigation_end_visit(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    n->input_enabled=false;
    wallpaper_controller_preempt_navigation(WALLPAPER_NAV_PREEMPT_LEAVE);
    (void)wallpaper_navigation_session_closer_request_end(n->session_epoch,now_ms);
}
```

Call `navigation_begin_visit(now_ms)` only after Controller/View build succeeds; call `navigation_observe_session(message->payload.wallpaper.navigation.active_session_epoch, now_ms)` before ordinary state reconciliation; call `navigation_end_visit(now_ms)` before immediate View/Controller destruction. A failed/partial build never calls `navigation_begin_visit`.

- [ ] **Step 5: Implement POSTING/ADMISSION/PROJECTION/PRESENTATION/UNCERTAIN exactly**

Use the explicit transition switch reproduced below. Allocate target identity only when the head is resolvable against the latest authoritative projection. POSTING retries only `ESP_ERR_NO_MEM`; invalid arg/state is terminal local proof. Successful post starts admission. A matching receipt drives ACCEPTED/APPLIED/REJECTED/DEGRADED. Admission timeout clears queued intents and runs exact STATUS query; only NOT_HANDLED proves uncommitted; conflict/mismatch/exhaustion/second timeout stores unresolved diagnostic and fences the visit.

```c
typedef enum {
    NAV_EVENT_RESOLVABLE=0,NAV_EVENT_POST_OK,NAV_EVENT_POST_NO_MEM,
    NAV_EVENT_POST_INVALID,NAV_EVENT_RECEIPT_ACCEPTED,NAV_EVENT_RECEIPT_APPLIED,
    NAV_EVENT_RECEIPT_REJECTED,NAV_EVENT_RECEIPT_DEGRADED,
    NAV_EVENT_ADMISSION_DEADLINE,NAV_EVENT_TASK_REPLACED,
    NAV_EVENT_PRESENTATION_TERMINAL,NAV_EVENT_PRESENTATION_DEADLINE,
    NAV_EVENT_QUERY_MATCH,NAV_EVENT_QUERY_NOT_HANDLED,NAV_EVENT_QUERY_CONFLICT,
    NAV_EVENT_QUERY_SESSION_MISMATCH,NAV_EVENT_STATUS_EXHAUSTED,
    NAV_EVENT_STATUS_DEADLINE,
} navigation_event_t;
static void begin_posting_from_fifo(uint64_t now_ms);
static void begin_admission(uint64_t due_ms);
static void arm_post_retry(uint64_t due_ms);
static void reject_unposted_head_and_descendants(uint64_t now_ms);
static void enter_projection(void);
static void enter_or_finish_presentation(
    const app_ui_wallpaper_navigation_state_t *state,uint64_t now_ms);
static void rebase_and_reject_descendants(
    const app_ui_wallpaper_navigation_state_t *state,uint64_t now_ms);
static void begin_status_uncertainty(uint64_t now_ms);
static void finish_presented_head_and_consider_fifo(uint64_t now_ms);
static void cancel_generation_center_cover_and_finish_timeout(uint64_t now_ms);
static void replay_canonical_receipt_once(
    const app_ui_wallpaper_navigation_state_t *state,uint64_t now_ms);
static void reject_proven_uncommitted_and_clear(uint64_t now_ms);
static void store_unresolved_clear_and_fence_visit(uint64_t now_ms);
static void navigation_transition(navigation_event_t event,
    const app_ui_wallpaper_navigation_state_t *state, uint64_t now_ms)
{
    wallpaper_navigation_active_head_t *active =
        &s_controller.navigation.active;
    switch (active->phase) {
    case WALLPAPER_NAV_HEAD_IDLE:
        if (event == NAV_EVENT_RESOLVABLE) begin_posting_from_fifo(now_ms);
        break;
    case WALLPAPER_NAV_HEAD_POSTING:
        if (event == NAV_EVENT_POST_OK) begin_admission(now_ms + 500U);
        else if (event == NAV_EVENT_POST_NO_MEM && active->post_attempts < 3U)
            arm_post_retry(now_ms + 20U);
        else if (event == NAV_EVENT_POST_NO_MEM || event == NAV_EVENT_POST_INVALID)
            reject_unposted_head_and_descendants(now_ms);
        break;
    case WALLPAPER_NAV_HEAD_ADMISSION:
        if (event == NAV_EVENT_RECEIPT_ACCEPTED) enter_projection();
        else if (event == NAV_EVENT_RECEIPT_APPLIED) enter_or_finish_presentation(state, now_ms);
        else if (event == NAV_EVENT_RECEIPT_REJECTED || event == NAV_EVENT_RECEIPT_DEGRADED)
            rebase_and_reject_descendants(state,now_ms);
        else if (event == NAV_EVENT_ADMISSION_DEADLINE) begin_status_uncertainty(now_ms);
        break;
    case WALLPAPER_NAV_HEAD_PROJECTION:
        if (event == NAV_EVENT_RECEIPT_APPLIED) enter_or_finish_presentation(state, now_ms);
        else if (event == NAV_EVENT_RECEIPT_REJECTED ||
                 event == NAV_EVENT_RECEIPT_DEGRADED ||
                 event == NAV_EVENT_TASK_REPLACED)
            rebase_and_reject_descendants(state,now_ms);
        break;
    case WALLPAPER_NAV_HEAD_PRESENTATION:
        if (event == NAV_EVENT_PRESENTATION_TERMINAL)
            finish_presented_head_and_consider_fifo(now_ms);
        else if (event == NAV_EVENT_PRESENTATION_DEADLINE)
            cancel_generation_center_cover_and_finish_timeout(now_ms);
        break;
    case WALLPAPER_NAV_HEAD_UNCERTAIN:
        if (event == NAV_EVENT_RECEIPT_ACCEPTED || event == NAV_EVENT_RECEIPT_APPLIED ||
            event == NAV_EVENT_RECEIPT_REJECTED || event == NAV_EVENT_RECEIPT_DEGRADED ||
            event == NAV_EVENT_QUERY_MATCH)
            replay_canonical_receipt_once(state, now_ms);
        else if (event == NAV_EVENT_QUERY_NOT_HANDLED)
            reject_proven_uncommitted_and_clear(now_ms);
        else if (event == NAV_EVENT_QUERY_CONFLICT ||
                 event == NAV_EVENT_QUERY_SESSION_MISMATCH ||
                 event == NAV_EVENT_STATUS_EXHAUSTED ||
                 event == NAV_EVENT_STATUS_DEADLINE)
            store_unresolved_clear_and_fence_visit(now_ms);
        break;
    }
}
```

Implement every switch helper with these bodies:

```c
static void navigation_counter_add(uint32_t *counter,uint32_t amount) {
    if(UINT32_MAX-*counter<amount) *counter=UINT32_MAX; else *counter+=amount;
}
static void cancel_navigation_timer(void) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    n->timer_kind=WALLPAPER_NAV_TIMER_NONE;n->timer_identity=0U;n->timer_due_ms=0U;
}
static bool arm_navigation_timer(
    wallpaper_navigation_timer_kind_t kind,uint64_t due_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    uint64_t identity=0U; cancel_navigation_timer();
    if(!navigation_next_u64(&n->next_timer_identity,&identity)) return false;
    n->timer_kind=kind;n->timer_identity=identity;n->timer_due_ms=due_ms;return true;
}
static void reject_fifo_entries(void) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    navigation_counter_add(&n->rejected,n->fifo_count);
    memset(n->fifo,0,sizeof(n->fifo));n->fifo_head=n->fifo_tail=n->fifo_count=0U;
}
static void clear_active_head(void) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    cancel_navigation_timer();memset(&n->active,0,sizeof(n->active));
    memset(&n->active_commit_payload,0,sizeof(n->active_commit_payload));
    n->active_commit_payload_valid=false;n->active_presentation_started=false;
}
static void begin_posting_from_fifo(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    assert(n->active.phase==WALLPAPER_NAV_HEAD_IDLE&&n->fifo_count!=0U);
    wallpaper_runtime_neighbor_t target={0};
    const wallpaper_navigation_intent_t candidate=n->fifo[n->fifo_head];
    assert(wallpaper_runtime_resolve_neighbor(&s_runtime,n->anchor_item_id,
        n->anchor_visible_index,candidate.direction,&target)==
        WALLPAPER_RUNTIME_NEIGHBOR_READY);
    n->active.intent=candidate;n->fifo[n->fifo_head]=(wallpaper_navigation_intent_t){0};
    n->fifo_head=(uint8_t)((n->fifo_head+1U)%WALLPAPER_NAVIGATION_QUEUE_CAPACITY);
    --n->fifo_count;
    uint32_t request=0U;
    if(!navigation_next_u32(&n->command_sequence,&request)) {
        n->active.phase=WALLPAPER_NAV_HEAD_POSTING;
        reject_unposted_head_and_descendants(now_ms);return;
    }
    n->active.phase=WALLPAPER_NAV_HEAD_POSTING;n->active.request_sequence=request;
    n->active.post_attempts=0U;n->active.query_nonce=0U;
    n->active_presentation_started=false;
    n->active.presentation_generation=candidate.presentation_generation;
    n->active.presentation_terminal_seen=candidate.presentation_terminal_seen;
    n->active.presentation_result=candidate.presentation_result;
    n->active_commit_payload=(app_ui_wallpaper_navigation_command_t){
        .session_epoch=n->session_epoch,.source_item_id=n->anchor_item_id,
        .target_item_id=target.item_id,
        .source_catalog_revision=n->anchor_catalog_revision,
        .source_visible_index=n->anchor_visible_index,
        .target_visible_index=target.visible_index,.direction=candidate.direction};
    n->active.payload_digest=app_wallpaper_navigation_payload_digest(
        &n->active_commit_payload);n->active_commit_payload_valid=true;
    const esp_err_t posted=post_frozen_commit();
    navigation_transition(posted==ESP_OK?NAV_EVENT_POST_OK:
        posted==ESP_ERR_NO_MEM?NAV_EVENT_POST_NO_MEM:NAV_EVENT_POST_INVALID,NULL,now_ms);
}
static void begin_admission(uint64_t due_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    n->active.phase=WALLPAPER_NAV_HEAD_ADMISSION;
    if(!arm_navigation_timer(WALLPAPER_NAV_TIMER_ADMISSION,due_ms))
        store_unresolved_clear_and_fence_visit(due_ms-WALLPAPER_NAVIGATION_ADMISSION_MS);
}
static void arm_post_retry(uint64_t due_ms) {
    if(!arm_navigation_timer(WALLPAPER_NAV_TIMER_POST_RETRY,due_ms))
        reject_unposted_head_and_descendants(due_ms-WALLPAPER_NAVIGATION_POST_RETRY_MS);
}
static void reject_unposted_head_and_descendants(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    (void)now_ms;navigation_counter_add(&n->rejected,1U);reject_fifo_entries();
    clear_active_head();consider_fifo(now_ms);
}
static void enter_projection(void) {
    cancel_navigation_timer();s_controller.navigation.active.phase=WALLPAPER_NAV_HEAD_PROJECTION;
}
static bool try_start_deferred_presentation(void) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    if(n->active.intent.preview_result!=WALLPAPER_NAV_PREVIEW_DEFERRED) return true;
    if(n->active_presentation_started) return true;
    wallpaper_runtime_neighbor_t target={0};
    const wallpaper_runtime_neighbor_result_t result=wallpaper_runtime_resolve_item(
        &s_runtime,n->active_commit_payload.target_item_id,&target);
    if(result==WALLPAPER_RUNTIME_NEIGHBOR_LOADING) return false;
    if(result!=WALLPAPER_RUNTIME_NEIGHBOR_READY) {
        n->active.presentation_terminal_seen=1U;
        n->active.presentation_result=WALLPAPER_NAV_PRESENTATION_ALLOCATION_FAILED;
        return true;
    }
    const wallpaper_view_navigation_presentation_t presentation={
        .session_epoch=n->session_epoch,.gesture_id=n->active.intent.gesture_id,
        .presentation_generation=n->active.presentation_generation,.target=target};
    if(!wallpaper_view_present_queued(&presentation)) {
        n->active.presentation_terminal_seen=1U;
        n->active.presentation_result=WALLPAPER_NAV_PRESENTATION_ALLOCATION_FAILED;
    } else n->active_presentation_started=true;
    return true;
}
static void enter_or_finish_presentation(
    const app_ui_wallpaper_navigation_state_t *state,uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    assert(state!=NULL);cancel_navigation_timer();
    n->anchor_item_id=state->selection.item_id;
    n->anchor_visible_index=state->selection.visible_index;
    n->anchor_catalog_revision=state->selection.catalog_revision;
    n->selection_generation=state->selection.generation;
    navigation_counter_add(&n->task_applied,1U);
    n->active.phase=WALLPAPER_NAV_HEAD_PRESENTATION;
    if(n->active.presentation_terminal_seen||
       (try_start_deferred_presentation()&&n->active.presentation_terminal_seen)) {
        finish_presented_head_and_consider_fifo(now_ms);return;
    }
    if(!arm_navigation_timer(WALLPAPER_NAV_TIMER_PRESENTATION,
        now_ms+WALLPAPER_NAVIGATION_PRESENTATION_DEADLINE_MS))
        cancel_generation_center_cover_and_finish_timeout(now_ms);
}
static void rebase_and_reject_descendants(
    const app_ui_wallpaper_navigation_state_t *state,uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    assert(state!=NULL);n->anchor_item_id=state->selection.item_id;
    n->anchor_visible_index=state->selection.visible_index;
    n->anchor_catalog_revision=state->selection.catalog_revision;
    n->selection_generation=state->selection.generation;
    if(state->receipt.result==APP_UI_WALLPAPER_NAV_REJECTED)
        navigation_counter_add(&n->task_rejected,1U);
    else navigation_counter_add(&n->task_degraded,1U);
    reject_fifo_entries();clear_active_head();consider_fifo(now_ms);
}
static void post_status_query(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    app_ui_command_t command=APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER,APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS);
    if(!navigation_next_u32(&n->command_sequence,&command.sequence)) {
        store_unresolved_clear_and_fence_visit(now_ms);return;
    }
    command.payload.wallpaper_navigation_status=
        (app_ui_wallpaper_navigation_status_command_t){
            .session_epoch=n->session_epoch,
            .request_sequence=n->active.request_sequence,
            .payload_digest=n->active.payload_digest,
            .query_nonce=n->active.query_nonce};
    ++n->active.status_post_attempts;
    const esp_err_t result=app_wallpaper_navigation_enqueue(&command);
    if(result==ESP_OK) {
        if(!arm_navigation_timer(WALLPAPER_NAV_TIMER_STATUS_DEADLINE,
            now_ms+WALLPAPER_NAVIGATION_STATUS_DEADLINE_MS))
            store_unresolved_clear_and_fence_visit(now_ms);
    } else if(result==ESP_ERR_NO_MEM&&
              n->active.status_post_attempts<WALLPAPER_NAVIGATION_STATUS_MAX_ATTEMPTS) {
        if(!arm_navigation_timer(WALLPAPER_NAV_TIMER_STATUS_RETRY,
            now_ms+WALLPAPER_NAVIGATION_STATUS_RETRY_MS))
            store_unresolved_clear_and_fence_visit(now_ms);
    } else navigation_transition(NAV_EVENT_STATUS_EXHAUSTED,NULL,now_ms);
}
static void begin_status_uncertainty(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    cancel_navigation_timer();reject_fifo_entries();
    n->active.phase=WALLPAPER_NAV_HEAD_UNCERTAIN;n->active.status_post_attempts=0U;
    if(!navigation_next_u32(&n->next_query_nonce,&n->active.query_nonce)) {
        store_unresolved_clear_and_fence_visit(now_ms);return;
    }
    post_status_query(now_ms);
}
static void finish_presented_head_and_consider_fifo(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    navigation_counter_add(&n->presented,1U);clear_active_head();consider_fifo(now_ms);
}
static void cancel_generation_center_cover_and_finish_timeout(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    (void)wallpaper_view_cancel_navigation_presentation(WALLPAPER_NAV_PREEMPT_LEAVE);
    n->active.presentation_terminal_seen=1U;
    n->active.presentation_result=WALLPAPER_NAV_PRESENTATION_TIMEOUT_RECOVERED;
    finish_presented_head_and_consider_fifo(now_ms);
}
static void replay_canonical_receipt_once(
    const app_ui_wallpaper_navigation_state_t *state,uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    assert(state!=NULL);cancel_navigation_timer();n->active.phase=WALLPAPER_NAV_HEAD_ADMISSION;
    navigation_event_t event=NAV_EVENT_RECEIPT_DEGRADED;
    if(state->receipt.result==APP_UI_WALLPAPER_NAV_ACCEPTED) event=NAV_EVENT_RECEIPT_ACCEPTED;
    else if(state->receipt.result==APP_UI_WALLPAPER_NAV_APPLIED) event=NAV_EVENT_RECEIPT_APPLIED;
    else if(state->receipt.result==APP_UI_WALLPAPER_NAV_REJECTED) event=NAV_EVENT_RECEIPT_REJECTED;
    navigation_transition(event,state,now_ms);
}
static void reject_proven_uncommitted_and_clear(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    navigation_counter_add(&n->rejected,1U);clear_active_head();consider_fifo(now_ms);
}
static void store_unresolved_clear_and_fence_visit(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    (void)now_ms;n->unresolved_active=n->active;
    n->unresolved_payload=n->active_commit_payload;n->unresolved_valid=true;
    reject_fifo_entries();clear_active_head();
    n->visit_mode=WALLPAPER_NAVIGATION_FENCED_UNCERTAIN;n->input_enabled=false;
}
static void consider_fifo(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    if(n->active.phase!=WALLPAPER_NAV_HEAD_IDLE||n->fifo_count==0U||
       n->visit_mode!=WALLPAPER_NAVIGATION_VISIT_READY) return;
    wallpaper_runtime_neighbor_t target={0};
    const wallpaper_navigation_intent_t *head=&n->fifo[n->fifo_head];
    const wallpaper_runtime_neighbor_result_t result=wallpaper_runtime_resolve_neighbor(
        &s_runtime,n->anchor_item_id,n->anchor_visible_index,head->direction,&target);
    if(result==WALLPAPER_RUNTIME_NEIGHBOR_READY) {
        navigation_transition(NAV_EVENT_RESOLVABLE,NULL,now_ms);return;
    }
    if(result==WALLPAPER_RUNTIME_NEIGHBOR_FAILED||
       now_ms-head->release_ms>=WALLPAPER_NAVIGATION_QUEUE_DEADLINE_MS)
        reject_fifo_entries();
}
```

Receipt/query dispatch and tick order are executable and identity-fenced as follows:

```c
static void navigation_observe_task_state(
    const app_ui_wallpaper_navigation_state_t *state,uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    if(state==NULL||n->active.phase==WALLPAPER_NAV_HEAD_IDLE) return;
    const bool receipt_match=state->receipt.session_epoch==n->session_epoch&&
        state->receipt.request_sequence==n->active.request_sequence&&
        state->receipt.payload_digest==n->active.payload_digest&&
        state->receipt.result!=APP_UI_WALLPAPER_NAV_NONE;
    if(receipt_match) {
        navigation_event_t event=NAV_EVENT_RECEIPT_DEGRADED;
        if(state->receipt.result==APP_UI_WALLPAPER_NAV_ACCEPTED) event=NAV_EVENT_RECEIPT_ACCEPTED;
        else if(state->receipt.result==APP_UI_WALLPAPER_NAV_APPLIED) event=NAV_EVENT_RECEIPT_APPLIED;
        else if(state->receipt.result==APP_UI_WALLPAPER_NAV_REJECTED) event=NAV_EVENT_RECEIPT_REJECTED;
        navigation_transition(event,state,now_ms);return;
    }
    if(n->active.phase==WALLPAPER_NAV_HEAD_UNCERTAIN&&
       state->query.session_epoch==n->session_epoch&&
       state->query.query_nonce==n->active.query_nonce&&
       state->query.request_sequence==n->active.request_sequence&&
       state->query.requested_digest==n->active.payload_digest) {
        const navigation_event_t event=
            state->query.result==APP_UI_WALLPAPER_NAV_QUERY_MATCH?NAV_EVENT_QUERY_MATCH:
            state->query.result==APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED?NAV_EVENT_QUERY_NOT_HANDLED:
            state->query.result==APP_UI_WALLPAPER_NAV_QUERY_DIGEST_CONFLICT?NAV_EVENT_QUERY_CONFLICT:
            NAV_EVENT_QUERY_SESSION_MISMATCH;
        navigation_transition(event,state,now_ms);return;
    }
    if(state->selection.generation!=n->selection_generation&&
       state->selection.reason!=APP_UI_WALLPAPER_SELECTION_NAVIGATION)
        navigation_transition(NAV_EVENT_TASK_REPLACED,state,now_ms);
}
static void navigation_observe_accepted_state(
    const app_ui_msg_t *message,uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    const app_ui_wallpaper_state_t *wallpaper=&message->payload.wallpaper;
    navigation_observe_session(wallpaper->navigation.active_session_epoch,now_ms);
    if(n->active.phase==WALLPAPER_NAV_HEAD_IDLE&&
       wallpaper->navigation.active_session_epoch==n->session_epoch&&
       wallpaper->navigation.selection.item_id!=0U&&
       wallpaper->carousel.current.valid&&
       wallpaper->carousel.current.item.item_id==wallpaper->navigation.selection.item_id&&
       wallpaper->carousel.current.visible_index==
           wallpaper->navigation.selection.visible_index) {
        n->anchor_item_id=wallpaper->navigation.selection.item_id;
        n->anchor_visible_index=wallpaper->navigation.selection.visible_index;
        n->anchor_catalog_revision=wallpaper->navigation.selection.catalog_revision;
        n->selection_generation=wallpaper->navigation.selection.generation;
    }
    navigation_observe_task_state(&wallpaper->navigation,now_ms);
}
void wallpaper_controller_navigation_tick(uint64_t now_ms) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    n->last_now_ms=now_ms;
    if(n->active.phase==WALLPAPER_NAV_HEAD_PRESENTATION&&
       n->active.intent.preview_result==WALLPAPER_NAV_PREVIEW_DEFERRED&&
       !n->active.presentation_terminal_seen&&try_start_deferred_presentation()&&
       n->active.presentation_terminal_seen)
        finish_presented_head_and_consider_fifo(now_ms);
    consider_fifo(now_ms); /* final READY lookup occurs before queue expiry */
    if(n->timer_kind==WALLPAPER_NAV_TIMER_NONE||now_ms<n->timer_due_ms) return;
    const wallpaper_navigation_timer_kind_t kind=n->timer_kind;
    cancel_navigation_timer();
    if(kind==WALLPAPER_NAV_TIMER_POST_RETRY) {
        const esp_err_t result=post_frozen_commit();
        navigation_transition(result==ESP_OK?NAV_EVENT_POST_OK:
            result==ESP_ERR_NO_MEM?NAV_EVENT_POST_NO_MEM:NAV_EVENT_POST_INVALID,NULL,now_ms);
    } else if(kind==WALLPAPER_NAV_TIMER_ADMISSION)
        navigation_transition(NAV_EVENT_ADMISSION_DEADLINE,NULL,now_ms);
    else if(kind==WALLPAPER_NAV_TIMER_STATUS_RETRY) post_status_query(now_ms);
    else if(kind==WALLPAPER_NAV_TIMER_STATUS_DEADLINE)
        navigation_transition(NAV_EVENT_STATUS_DEADLINE,NULL,now_ms);
    else if(kind==WALLPAPER_NAV_TIMER_PRESENTATION) {
        if(n->active.presentation_terminal_seen)
            navigation_transition(NAV_EVENT_PRESENTATION_TERMINAL,NULL,now_ms);
        else navigation_transition(NAV_EVENT_PRESENTATION_DEADLINE,NULL,now_ms);
    }
}
```

In `apply_state_message`, call the observer for every state that has passed `wallpaper_app_state_valid` and the strictly-newer accepted-sequence fence. The exact placement is immediately after the accepted value copy and before deferred/render/cache reconciliation:

```c
s_state=message->payload.wallpaper;
s_state_sequence=message->sequence;
s_state_seen=true;
navigation_observe_accepted_state(
    message,(uint64_t)esp_timer_get_time()/1000U);
/* existing Runtime cache/surface reconciliation and render follow */
```

Equal/stale messages return before this block. Thus the initial authoritative OPEN+catalog state seeds the IDLE anchor before the first gesture, and the first pure `navigation_preview` can return READY.

APPLIED advances the anchor but does not drain until the matching presentation terminal. Retain early terminals by session/gesture/presentation generation. QUEUED_READY never presents twice; QUEUED_DEFERRED calls `wallpaper_view_present_queued` only after APPLIED and descriptor READY. Loading waits under the 500 ms presentation watchdog; failure/allocation maps ALLOCATION_FAILED; timeout generation-cancels and maps TIMEOUT_RECOVERED.

At each 10000 ms queue deadline, make one last pure READY resolution first. At each 500 ms presentation deadline, consume an already recorded acknowledgement first. Expiry/rejection removes the named entry and all descendants whose predecessor chain is no longer provable.

- [ ] **Step 6: Switch Controller callback wiring atomically and remove Controller rollback calls**

Store early/late View terminals in the active head or exact FIFO record, then use only the final callbacks in production:

```c
static void navigation_presentation_terminal(uint64_t session_epoch,
    uint32_t gesture_id,uint32_t presentation_generation,
    wallpaper_navigation_presentation_result_t result,void *context) {
    (void)context;wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    if(session_epoch!=n->session_epoch||gesture_id==0U||presentation_generation==0U)
        return;
    if(n->active.phase!=WALLPAPER_NAV_HEAD_IDLE&&
       n->active.intent.gesture_id==gesture_id&&
       n->active.presentation_generation==presentation_generation) {
        if(n->active.presentation_terminal_seen) return;
        n->active.presentation_terminal_seen=1U;
        n->active.presentation_result=(uint8_t)result;
        if(n->active.phase==WALLPAPER_NAV_HEAD_PRESENTATION)
            navigation_transition(NAV_EVENT_PRESENTATION_TERMINAL,NULL,n->last_now_ms);
        return;
    }
    for(uint8_t i=0U;i<n->fifo_count;++i) {
        wallpaper_navigation_intent_t *intent=
            &n->fifo[(n->fifo_head+i)%WALLPAPER_NAVIGATION_QUEUE_CAPACITY];
        if(intent->gesture_id==gesture_id&&
           intent->presentation_generation==presentation_generation) {
            if(!intent->presentation_terminal_seen) {
                intent->presentation_terminal_seen=1U;
                intent->presentation_result=(uint8_t)result;
            }
            return;
        }
    }
}
static const wallpaper_view_callbacks_t s_callbacks={
    .navigation_preview=navigation_preview,
    .navigation_release=navigation_release,
    .navigation_presentation_terminal=navigation_presentation_terminal,
    .delete_reveal=delete_reveal,.delete_tap=delete_tap,.delete_close=delete_close,
    .hold_begin=hold_begin,.hold_release=hold_release,.hold_cancel=hold_cancel,
    .preview_request=preview_request,.preview_close=preview_close,
    .interaction_complete=interaction_complete,.context=NULL};
```

Task 4 makes no edit to `wallpaper_view.c`: Task 3 already compiled the only View implementation and the only storage names (`s_navigation_preview`, `s_navigation_release_ms`, `s_navigation_gesture_id`, `s_navigation_presentation_generation`, `s_navigation_terminal_seen`). The Controller callback table above is the atomic activation seam. Consequently Task 4 does not redeclare View storage, does not replace `resolve_release`, `settle_ready`, `interrupt_settle_for_new_gesture`, `wallpaper_view_present_queued`, or `wallpaper_view_cancel_navigation_presentation`, and does not add a second gesture handler. `PRESSED` reaches Task 3's `interrupt_settle_for_new_gesture()` before incrementing `s_navigation_gesture_id`, so an active committed settle emits exactly one `INTERRUPTED_PROMOTED` before the new preview.

At the Task 4 boundary, the architecture gate scans Controller call sites and requires the final callback table plus zero Controller calls to the split strings `('wallpaper_runtime_'+'move')`, `('wallpaper_runtime_'+'transition')`, `('transition_'+'complete')`, or `('transition_'+'cancel')`. It records the dormant compatibility definitions inside Runtime/View as Task 5 debt and does not treat those definitions as active callers. It also rejects every old `APP_UI_CMD_WALLPAPER_` navigation producer in Controller. Task 5 widens the gate to forbid the definitions repository-wide.

- [ ] **Step 7: Rework Settings, modal, delete, leave, and UI poll ordering**

Implement the shared preemption rule directly:

```c
void wallpaper_controller_preempt_navigation(
    wallpaper_navigation_preempt_reason_t reason) {
    wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    n->input_enabled=false;wallpaper_view_cancel_input();reject_fifo_entries();
    if(n->active.phase==WALLPAPER_NAV_HEAD_POSTING) {
        reject_unposted_head_and_descendants(n->last_now_ms);return;
    }
    if(n->active.phase==WALLPAPER_NAV_HEAD_PRESENTATION) {
        const wallpaper_navigation_presentation_result_t result=
            wallpaper_view_cancel_navigation_presentation(reason);
        if(n->active.phase==WALLPAPER_NAV_HEAD_PRESENTATION) {
            n->active.presentation_terminal_seen=1U;
            n->active.presentation_result=(uint8_t)result;
            navigation_transition(NAV_EVENT_PRESENTATION_TERMINAL,NULL,n->last_now_ms);
        }
        return;
    }
    if(reason==WALLPAPER_NAV_PREEMPT_LEAVE&&
       n->active.phase!=WALLPAPER_NAV_HEAD_IDLE) {
        n->unresolved_active=n->active;n->unresolved_payload=n->active_commit_payload;
        n->unresolved_valid=true;clear_active_head();
    }
}
bool wallpaper_controller_prepare_modal_preemption(void) {
    if(!wallpaper_controller_visit_active()) return true;
    wallpaper_controller_preempt_navigation(WALLPAPER_NAV_PREEMPT_REBIND_MODAL);
    if(wallpaper_view_delete_revealed()||wallpaper_view_delete_reveal_pending()) {
        if(!s_modal_delete_close_pending) {
            s_modal_delete_close_pending=true;s_modal_delete_close_posted=false;
            s_modal_delete_close_started_sequence=s_runtime.state_sequence;
        }
        advance_modal_preemption();
    }
    return !s_modal_preemption_aborted&&!s_modal_delete_close_pending&&
        s_state.delete_state==APP_UI_WALLPAPER_DELETE_CLOSED&&
        !wallpaper_view_interaction_active()&&!wallpaper_view_delete_revealed();
}
static bool delete_reveal(void *context) {
    (void)context;wallpaper_controller_preempt_navigation(WALLPAPER_NAV_PREEMPT_DELETE);
    const wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    if(n->active.phase!=WALLPAPER_NAV_HEAD_IDLE||n->fifo_count!=0U||
       s_state.delete_state!=APP_UI_WALLPAPER_DELETE_CLOSED||s_state.hold_active)
        return false;
    return post_command(APP_UI_CMD_WALLPAPER_DELETE_REVEAL,effective_selected_item_id());
}
```

Replace the Settings bridge callback and Controller obscured setter with:

```c
static void settings_obscured_changed(bool obscured,void *context) {
    (void)context;
    if(!wallpaper_controller_visit_active()) return;
    if(obscured)
        wallpaper_controller_preempt_navigation(WALLPAPER_NAV_PREEMPT_SETTINGS);
    wallpaper_controller_set_settings_obscured(obscured);
}
void wallpaper_controller_set_settings_obscured(bool obscured) {
    if(!wallpaper_controller_visit_active()) return;
    s_settings_obscured=obscured;
    wallpaper_runtime_set_obscured(&s_runtime,obscured||rebind_active_for(&s_state));
    if(!obscured) {
        wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
        n->input_enabled=n->visit_mode==WALLPAPER_NAVIGATION_VISIT_READY&&
            s_state.navigation.active_session_epoch==n->session_epoch;
        render();consider_fifo(n->last_now_ms);
    }
}
```

Delete every modal move-cancel field/retry branch. Keep the existing strictly-newer DELETE_CLOSE test and `advance_modal_preemption` only for delete settlement. `navigation_end_visit` is the sole Controller leave seam.

Replace `ui_poll_timer` with this state-first, tick-last body:

```c
static void ui_poll_timer(lv_timer_t *timer) {
    (void)timer;ensure_global_settings();app_ui_msg_t message;
    while(app_ui_receive(&message,0U)==ESP_OK) {
        if(message.type==APP_UI_STATE_BATTERY) {
            ui_global_settings_sheet_set_battery(message.payload.battery.percent);
            continue;
        }
        (void)app_registry_route_state(&message);
        if(message.type==APP_UI_STATE_WALLPAPER)
            ui_wallpaper_rebind_modal_state(&message);
    }
    const uint64_t now_ms=(uint64_t)esp_timer_get_time()/1000U;
    wallpaper_navigation_session_closer_tick(now_ms);
    wallpaper_controller_navigation_tick(now_ms);
}
```

No timer callback directly mutates Task selection.

- [ ] **Step 8: Add trace production and strict parser**

Emit these six formats exactly at ownership boundaries. Saturate counters. Delay PRESENT logging until request is assigned. Equal duplicate state does not log twice. Summary is emitted at visit terminal and after an explicit test diagnostic request.

Enable the same production helper in firmware and the production-coupled host target:

```cmake
# components/ui/CMakeLists.txt, after idf_component_register
target_compile_definitions(${COMPONENT_LIB} PRIVATE EEBADGE_NAVIGATION_TRACE=1)
# tests/host/CMakeLists.txt
target_compile_definitions(app_interaction_bindings_test PRIVATE
    EEBADGE_NAVIGATION_TRACE=1)
```

Include `<inttypes.h>` and `esp_log.h` in Controller and add these complete emitters:

```c
#ifndef EEBADGE_NAVIGATION_TRACE
#define EEBADGE_NAVIGATION_TRACE 0
#endif
static const char *navigation_reason_name(uint8_t value) {
    switch(value) {
    case APP_UI_WALLPAPER_NAV_REASON_NONE:return "none";
    case APP_UI_WALLPAPER_NAV_REASON_INVALID_COMMAND:return "invalid_command";
    case APP_UI_WALLPAPER_NAV_REASON_SESSION_MISMATCH:return "session_mismatch";
    case APP_UI_WALLPAPER_NAV_REASON_SEQUENCE_CONFLICT:return "sequence_conflict";
    case APP_UI_WALLPAPER_NAV_REASON_STALE_SOURCE:return "stale_source";
    case APP_UI_WALLPAPER_NAV_REASON_BUSY:return "busy";
    case APP_UI_WALLPAPER_NAV_REASON_DELETE_BUSY:return "delete_busy";
    case APP_UI_WALLPAPER_NAV_REASON_WORKER_TIMEOUT:return "worker_timeout";
    case APP_UI_WALLPAPER_NAV_REASON_TARGET_REPLACED:return "target_replaced";
    case APP_UI_WALLPAPER_NAV_REASON_FACTORY_RESET:return "factory_reset";
    default:return "invalid";
    }
}
static const char *navigation_release_name(wallpaper_navigation_release_result_t value) {
    switch(value) {
    case WALLPAPER_NAV_RELEASE_SUBMITTED_READY:return "submitted_ready";
    case WALLPAPER_NAV_RELEASE_QUEUED_READY:return "queued_ready";
    case WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED:return "queued_deferred";
    case WALLPAPER_NAV_RELEASE_REJECTED_FULL:return "rejected_full";
    case WALLPAPER_NAV_RELEASE_REJECTED_BLOCKED:return "rejected_blocked";
    case WALLPAPER_NAV_RELEASE_REJECTED_STALE:return "rejected_stale";
    default:return "rejected_invalid";
    }
}
static const char *navigation_task_name(uint8_t value) {
    switch(value) {
    case APP_UI_WALLPAPER_NAV_ACCEPTED:return "accepted";
    case APP_UI_WALLPAPER_NAV_APPLIED:return "applied";
    case APP_UI_WALLPAPER_NAV_REJECTED:return "rejected";
    case APP_UI_WALLPAPER_NAV_DEGRADED:return "degraded";
    default:return "none";
    }
}
static const char *navigation_projection_name(uint8_t value) {
    switch(value) {
    case APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT:return "in_flight";
    case APP_UI_WALLPAPER_PROJECTION_READY:return "ready";
    case APP_UI_WALLPAPER_PROJECTION_DEGRADED:return "degraded";
    default:return "none";
    }
}
static const char *navigation_present_name(uint8_t value) {
    switch(value) {
    case WALLPAPER_NAV_PRESENTATION_COMPLETED:return "completed";
    case WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED:return "interrupted_promoted";
    case WALLPAPER_NAV_PRESENTATION_ALLOCATION_FAILED:return "allocation_failed";
    case WALLPAPER_NAV_PRESENTATION_PREEMPTED:return "preempted";
    case WALLPAPER_NAV_PRESENTATION_TIMEOUT_RECOVERED:return "timeout_recovered";
    default:return "allocation_failed";
    }
}
static void navigation_trace_gesture(uint64_t session,uint32_t gesture,
    int8_t direction,wallpaper_navigation_release_result_t outcome) {
#if EEBADGE_NAVIGATION_TRACE
    ESP_LOGI("wallpaper_nav","EEBADGE_NAV_GESTURE session=%" PRIu64
        " gesture=%" PRIu32 " dir=%d outcome=%s",session,gesture,
        (int)direction,navigation_release_name(outcome));
#else
    (void)session;(void)gesture;(void)direction;(void)outcome;
#endif
}
static void navigation_trace_submit(const wallpaper_navigation_active_head_t *active) {
#if EEBADGE_NAVIGATION_TRACE
    ESP_LOGI("wallpaper_nav","EEBADGE_NAV_SUBMIT session=%" PRIu64
        " gesture=%" PRIu32 " request=%" PRIu32 " digest=%08" PRIx32,
        active->intent.session_epoch,active->intent.gesture_id,
        active->request_sequence,active->payload_digest);
#else
    (void)active;
#endif
}
static void navigation_trace_task(const app_ui_wallpaper_navigation_state_t *state) {
#if EEBADGE_NAVIGATION_TRACE
    ESP_LOGI("wallpaper_nav","EEBADGE_NAV_TASK session=%" PRIu64
        " request=%" PRIu32 " digest=%08" PRIx32 " result=%s reason=%s",
        state->receipt.session_epoch,state->receipt.request_sequence,
        state->receipt.payload_digest,navigation_task_name(state->receipt.result),
        navigation_reason_name(state->receipt.reason));
#else
    (void)state;
#endif
}
static void navigation_trace_projection(const app_ui_wallpaper_projection_state_t *p) {
#if EEBADGE_NAVIGATION_TRACE
    ESP_LOGI("wallpaper_nav","EEBADGE_NAV_PROJECTION generation=%" PRIu32
        " navigation_request=%" PRIu32 " worker_request=%" PRIu32
        " status=%s reason=%s",p->generation,p->navigation_request_sequence,
        p->worker_request_sequence,navigation_projection_name(p->status),
        navigation_reason_name(p->reason));
#else
    (void)p;
#endif
}
static void navigation_trace_present(const wallpaper_navigation_active_head_t *active) {
#if EEBADGE_NAVIGATION_TRACE
    ESP_LOGI("wallpaper_nav","EEBADGE_NAV_PRESENT session=%" PRIu64
        " gesture=%" PRIu32 " request=%" PRIu32 " result=%s",
        active->intent.session_epoch,active->intent.gesture_id,
        active->request_sequence,navigation_present_name(active->presentation_result));
#else
    (void)active;
#endif
}
static void navigation_trace_summary(void) {
#if EEBADGE_NAVIGATION_TRACE
    const wallpaper_navigation_controller_private_t *n=&s_controller.navigation;
    const uint32_t pending=(n->active.phase==WALLPAPER_NAV_HEAD_IDLE?0U:1U)+n->fifo_count;
    ESP_LOGI("wallpaper_nav","EEBADGE_NAV_SUMMARY qualified=%" PRIu32
        " submitted=%" PRIu32 " queued=%" PRIu32 " rejected=%" PRIu32
        " task_applied=%" PRIu32 " task_rejected=%" PRIu32
        " task_degraded=%" PRIu32 " presented=%" PRIu32 " pending=%" PRIu32,
        n->qualified,n->submitted,n->queued,n->rejected,n->task_applied,
        n->task_rejected,n->task_degraded,n->presented,pending);
#endif
}
```

Add `traced_receipt_request`, `traced_receipt_digest`, `traced_projection_generation`, `traced_receipt_result`, and `traced_projection_status` to the private Controller record. Insert these exact call points:

```c
/* navigation_release, immediately before each accepted/rejected return */
navigation_trace_gesture(n->session_epoch,gesture_id,direction,accepted);
navigation_trace_gesture(n->session_epoch,gesture_id,direction,rejected);
/* begin_admission, after the first successful durable enqueue */
navigation_trace_submit(&n->active);
/* navigation_observe_accepted_state, before navigation_observe_task_state */
if(wallpaper->navigation.receipt.result!=APP_UI_WALLPAPER_NAV_NONE&&
   (n->traced_receipt_request!=wallpaper->navigation.receipt.request_sequence||
    n->traced_receipt_digest!=wallpaper->navigation.receipt.payload_digest||
    n->traced_receipt_result!=wallpaper->navigation.receipt.result)) {
    navigation_trace_task(&wallpaper->navigation);
    n->traced_receipt_request=wallpaper->navigation.receipt.request_sequence;
    n->traced_receipt_digest=wallpaper->navigation.receipt.payload_digest;
    n->traced_receipt_result=wallpaper->navigation.receipt.result;
}
if(wallpaper->navigation.projection.status!=APP_UI_WALLPAPER_PROJECTION_NONE&&
   (n->traced_projection_generation!=wallpaper->navigation.projection.generation||
    n->traced_projection_status!=wallpaper->navigation.projection.status)) {
    navigation_trace_projection(&wallpaper->navigation.projection);
    n->traced_projection_generation=wallpaper->navigation.projection.generation;
    n->traced_projection_status=wallpaper->navigation.projection.status;
}
/* finish_presented_head_and_consider_fifo, before clear_active_head */
navigation_trace_present(&n->active);
/* after every terminal clear/reject/fence and explicit diagnostic request */
if(n->active.phase==WALLPAPER_NAV_HEAD_IDLE&&n->fifo_count==0U)
    navigation_trace_summary();
```

The first call records `SUBMITTED_READY`, `QUEUED_READY`, `QUEUED_DEFERRED`, or the exact rejection, so queued/rejected gestures are never silent. The terminal-summary call is added to `reject_unposted_head_and_descendants`, `rebase_and_reject_descendants`, `finish_presented_head_and_consider_fifo`, `reject_proven_uncommitted_and_clear`, and `store_unresolved_clear_and_fence_visit` after their final state mutation.

```text
EEBADGE_NAV_GESTURE session=<u64> gesture=<u32> dir=<-1|1> outcome=<submitted_ready|queued_ready|queued_deferred|rejected_*>
EEBADGE_NAV_SUBMIT session=<u64> gesture=<u32> request=<u32> digest=<hex32>
EEBADGE_NAV_TASK session=<u64> request=<u32> digest=<hex32> result=<accepted|applied|rejected|degraded> reason=<name>
EEBADGE_NAV_PROJECTION generation=<u32> navigation_request=<u32> worker_request=<u32> status=<in_flight|ready|degraded> reason=<name>
EEBADGE_NAV_PRESENT session=<u64> gesture=<u32> request=<u32> result=<completed|interrupted_promoted|allocation_failed|preempted|timeout_recovered>
EEBADGE_NAV_SUMMARY qualified=<u32> submitted=<u32> queued=<u32> rejected=<u32> task_applied=<u32> task_rejected=<u32> task_degraded=<u32> presented=<u32> pending=<u32>
```

Implement `parse_navigation_trace.py` with arguments `--input`, `--qualified`, `--applied`, `--rejected` and these complete parsing invariants:

```python
import argparse, re
from pathlib import Path
parser = argparse.ArgumentParser()
parser.add_argument("--input", required=True, type=Path)
parser.add_argument("--qualified", required=True, type=int)
parser.add_argument("--applied", required=True, type=int)
parser.add_argument("--rejected", required=True, type=int)
args = parser.parse_args()
def require(condition, reason):
    if not condition: raise SystemExit(reason)
def index_unique(source, kind, key_group):
    result = {}
    for event in source:
        if event[1] != kind: continue
        key = int(event[2][key_group])
        require(key not in result, f"duplicate {kind} {key}")
        result[key] = event
    return result
def task_events_for(source, request, digest):
    return [e for e in source if e[1] == "task" and
            e[2][1] == request and e[2][2].lower() == digest]
def present_events_for(source, gesture, request):
    return [e for e in source if e[1] == "present" and
            int(e[2][1]) == gesture and e[2][2] == request]
def later_present(source, gesture):
    return any(e[1] == "present" and int(e[2][1]) == gesture for e in source)
PATTERNS = {
 "gesture": re.compile(r"^EEBADGE_NAV_GESTURE session=(\d+) gesture=(\d+) dir=(-1|1) outcome=([a-z_]+)$"),
 "submit": re.compile(r"^EEBADGE_NAV_SUBMIT session=(\d+) gesture=(\d+) request=(\d+) digest=([0-9a-fA-F]{8})$"),
 "task": re.compile(r"^EEBADGE_NAV_TASK session=(\d+) request=(\d+) digest=([0-9a-fA-F]{8}) result=(accepted|applied|rejected|degraded) reason=([a-z_]+)$"),
 "projection": re.compile(r"^EEBADGE_NAV_PROJECTION generation=(\d+) navigation_request=(\d+) worker_request=(\d+) status=(in_flight|ready|degraded) reason=([a-z_]+)$"),
 "present": re.compile(r"^EEBADGE_NAV_PRESENT session=(\d+) gesture=(\d+) request=(\d+) result=(completed|interrupted_promoted|allocation_failed|preempted|timeout_recovered)$"),
 "summary": re.compile(r"^EEBADGE_NAV_SUMMARY qualified=(\d+) submitted=(\d+) queued=(\d+) rejected=(\d+) task_applied=(\d+) task_rejected=(\d+) task_degraded=(\d+) presented=(\d+) pending=(\d+)$"),
}
events = []
for line_no, raw in enumerate(args.input.read_text(encoding="utf-8").splitlines(), 1):
    marker = raw.find("EEBADGE_NAV_")
    if marker < 0:
        continue
    line = raw[marker:].strip()
    matched = False
    for kind, pattern in PATTERNS.items():
        match = pattern.fullmatch(line.strip())
        if match:
            events.append((line_no, kind, match.groups())); matched = True; break
    require(matched, f"malformed navigation line {line_no}")
summaries = [event for event in events if event[1] == "summary"]
require(len(summaries) == 1, "exactly one summary")
gestures = index_unique(events, "gesture", key_group=1)
require(sorted(gestures) == list(range(1, args.qualified + 1)), "contiguous gestures")
submits = index_unique(events, "submit", key_group=1)
requests = index_unique(events, "submit", key_group=2)
for gesture, (_, _, fields) in gestures.items():
    outcome = fields[3]
    if outcome.startswith("rejected_"):
        require(gesture not in submits and not later_present(events, gesture), "rejected has ownership line")
    else:
        require(gesture in submits, "accepted gesture missing submit")
for gesture, submit_event in submits.items():
    submit = submit_event[2]
    request, digest = submit[2], submit[3].lower()
    task = task_events_for(events, request, digest)
    require([entry[2][3] for entry in task] == ["accepted", "applied"], "task chain")
    present = present_events_for(events, gesture, request)
    require(len(present) == 1 and submit_event[0] < task[0][0] <
            task[1][0] < present[0][0], "ordered terminal chain")
summary = tuple(map(int, summaries[0][2]))
q, submitted, queued, rejected, applied, task_rejected, degraded, presented, pending = summary
require(q == args.qualified == submitted + queued + rejected, "summary partition")
require(applied == presented == args.applied == len(submits), "applied/presented count")
require(rejected == args.rejected and task_rejected == degraded == pending == 0, "terminal summary")
```

`index_unique` rejects duplicate keys and preserves line numbers; the filter helpers require exact request/digest/gesture tuples. Ignore unrelated serial lines, strip everything before the first `EEBADGE_NAV_` marker, and reject every marker-bearing line that matches none of the six regexes. Workflow builds normal 20 and overflow 34 fixtures in loops with request `1000 + gesture`, digest `'{0:x8}' -f $gesture`, and accepted/applied/present in order with exact summaries. A third PASS fixture wraps every normal line in the real ESP-IDF prefix `I (12345) wallpaper_nav: `. Clone the raw fixture arrays to create six failures: duplicate accepted TASK, missing PRESENT, rejected gesture 34 with SUBMIT, APPLIED before ACCEPTED, remove gesture 10 while keeping summary, and duplicate gesture ID. Require zero for all three PASS fixtures and nonzero for every mutation; the script itself is registered by its `.test.ps1` suffix.

Write `navigation-trace-parser.test.ps1` with this complete runner:

```powershell
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$parser=Join-Path $projectRoot 'tools/parse_navigation_trace.py'
$python=(Get-Command python.exe -ErrorAction Stop).Source
$temp=Join-Path $env:TEMP ('nav-parser-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -LiteralPath $temp | Out-Null
function New-ValidTrace([int]$Qualified,[int]$Applied,[int]$Rejected) {
    $lines=[Collections.Generic.List[string]]::new()
    for($g=1;$g-le $Qualified;$g++) {
        $isRejected=$g-gt $Applied
        $outcome=if($isRejected){'rejected_full'}elseif($g-eq 1){'submitted_ready'}else{'queued_ready'}
        $lines.Add("EEBADGE_NAV_GESTURE session=7 gesture=$g dir=1 outcome=$outcome")
        if($isRejected){continue}
        $request=1000+$g; $digest='{0:x8}' -f $g
        $lines.Add("EEBADGE_NAV_SUBMIT session=7 gesture=$g request=$request digest=$digest")
        $lines.Add("EEBADGE_NAV_TASK session=7 request=$request digest=$digest result=accepted reason=none")
        $lines.Add("EEBADGE_NAV_TASK session=7 request=$request digest=$digest result=applied reason=none")
        $lines.Add("EEBADGE_NAV_PRESENT session=7 gesture=$g request=$request result=completed")
    }
    $queued=$Applied-1
    $lines.Add("EEBADGE_NAV_SUMMARY qualified=$Qualified submitted=1 queued=$queued rejected=$Rejected task_applied=$Applied task_rejected=0 task_degraded=0 presented=$Applied pending=0")
    return @($lines)
}
function Write-Lines([string]$Name,[string[]]$Lines) {
    $path=Join-Path $temp "$Name.log"
    [IO.File]::WriteAllLines($path,$Lines,[Text.UTF8Encoding]::new($false)); return $path
}
function Invoke-Parser([string]$Path,[int]$Q,[int]$A,[int]$R,[bool]$Pass) {
    & $python $parser --input $Path --qualified $Q --applied $A --rejected $R *> $null
    $code=$LASTEXITCODE
    if($Pass-and $code-ne 0){throw "Expected parser PASS: $Path"}
    if(-not $Pass-and $code-eq 0){throw "Expected parser FAIL: $Path"}
}
$normal=New-ValidTrace 20 20 0
$overflow=New-ValidTrace 34 33 1
Invoke-Parser (Write-Lines normal $normal) 20 20 0 $true
Invoke-Parser (Write-Lines overflow $overflow) 34 33 1 $true
$prefixed=@($normal|ForEach-Object{"I (12345) wallpaper_nav: $_"})
Invoke-Parser (Write-Lines esp-log-prefix $prefixed) 20 20 0 $true
$duplicateTask=@($normal); $duplicateTask=$duplicateTask[0..2]+$duplicateTask[2]+$duplicateTask[3..($duplicateTask.Count-1)]
Invoke-Parser (Write-Lines duplicate-task $duplicateTask) 20 20 0 $false
$missingPresent=@($normal|Where-Object{$_-notmatch 'PRESENT session=7 gesture=10 '})
Invoke-Parser (Write-Lines missing-present $missingPresent) 20 20 0 $false
$rejectedSubmit = @(
    $overflow[0..($overflow.Count - 2)]
    'EEBADGE_NAV_SUBMIT session=7 gesture=34 request=1034 digest=00000022'
    $overflow[-1]
)
Invoke-Parser (Write-Lines rejected-submit $rejectedSubmit) 34 33 1 $false
$reordered=@($normal); $a=[Array]::IndexOf($reordered,
    'EEBADGE_NAV_TASK session=7 request=1001 digest=00000001 result=accepted reason=none')
$b=$a+1; $swap=$reordered[$a]; $reordered[$a]=$reordered[$b]; $reordered[$b]=$swap
Invoke-Parser (Write-Lines reordered $reordered) 20 20 0 $false
$missingGesture=@($normal|Where-Object{$_-notmatch 'GESTURE session=7 gesture=10 '})
Invoke-Parser (Write-Lines missing-gesture $missingGesture) 20 20 0 $false
$duplicateGesture = @($normal[0]) + @($normal)
Invoke-Parser (Write-Lines duplicate-gesture $duplicateGesture) 20 20 0 $false
Remove-Item -LiteralPath $temp -Recurse -Force
Write-Output 'EEBADGE_NAVIGATION_TRACE_PARSER_OK pass=3 mutations=6 prefix=esp_logi'
```

- [ ] **Step 9: Run GREEN model, focused tests, workflow, and architecture gates**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_interaction_bindings_test_run wallpaper_catalog_task_test_run wallpaper_runtime_test_run wallpaper_surface_test_run wallpaper_rebind_modal_test_run global_settings_sheet_test_run gesture_arena_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/workflow/navigation-trace-parser.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/launcher-wallpaper-layering.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
```

Expected: all two-contact orders and 2/3/4/7-item 20-release cases pass; 33 FIFO entries preserve order and 34 rejects; deadline/preemption/reentry matrices converge; production Controller is the only COMMIT producer and has no old Runtime/View navigation call; dormant compatibility definitions remain unreachable until Task 5 removes them.

- [ ] **Step 10: Commit and review Task 4**

```powershell
git add -- esp32/tools/parse_navigation_trace.py esp32/tests/workflow/navigation-trace-parser.test.ps1 esp32/components/ui/apps/wallpaper/wallpaper_controller.h esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/components/ui/ui.c esp32/components/ui/pages/ui_global_settings_bridge.c esp32/components/ui/pages/ui_wallpaper_rebind_modal.c esp32/components/ui/CMakeLists.txt esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/wallpaper_rebind_modal_test.c esp32/tests/host/CMakeLists.txt esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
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
- Modify: `esp32/tests/architecture/simulator-interaction-parity.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-ble-review.test.ps1`
- Modify: `esp32/tests/architecture/wallpaper-ble-layering.test.ps1`
- Modify: `esp32/tests/host/business-runtime-contract.test.ps1`
- Modify: `esp32/README.md`
- Modify: `esp32/components/ui/README.md`
- Modify: `docs/architecture/firmware-architecture.md`
- Modify: `docs/handover/2026-08-11-main-dev-hybrid-integration.md`

**Interfaces:**
- Consumes: Task 4 firmware already exclusively using the new path.
- Produces: active production/tests contain none of the exact retired tokens listed by the spec; carousel is stable projection only; Runtime fallback is visual only; all focused tests use final commands/state/interfaces.

- [ ] **Step 1: Add the final retired-token RED gate**

In the single-owner architecture gate, construct every retired token from split fragments so the gate never contains a contiguous self-match, scan `esp32/components`, all `esp32/tests`, active README/architecture/handover files, and fail on each reconstructed token. Exclude only frozen `docs/superpowers`, `.superpowers/sdd`, and historical evidence. Mutation fixtures stay in memory and append each reconstructed value to `"clean\n"`; call `Assert-NoRetiredToken -Text $mutant -Path '<mutation>'` and require one rejection per token. Also assert Runtime pure lookup declarations exist, Controller is sole COMMIT producer, lane commands do not appear in router/overwrite paths, and active docs cite the 2026-08-16 design.

Use this exact non-self-poisoning pattern in the gate and in the final audit:

```powershell
$retired = @(
    ('APP_UI_CMD_WALLPAPER_' + 'NEXT_PAGE'),
    ('APP_UI_CMD_WALLPAPER_' + 'PREVIOUS_PAGE'),
    ('APP_UI_CMD_WALLPAPER_' + 'SELECT'),
    ('WALLPAPER_TRANSACTION_' + 'MOVE_PENDING'),
    ('WALLPAPER_TRANSACTION_' + 'ACKNOWLEDGED'),
    ('WALLPAPER_TRANSACTION_' + 'SELECT_POSTED'),
    ('WALLPAPER_TRANSACTION_' + 'CANCEL_PENDING'),
    ('WALLPAPER_TRANSACTION_' + 'CANCEL_POSTED'),
    ('wallpaper_runtime_' + 'move'),
    ('wallpaper_runtime_' + 'transition'),
    ('transition_' + 'complete'),
    ('transition_' + 'cancel'),
    ('target_' + 'selected')
)
function Assert-NoRetiredToken([string]$Text, [string]$Path) {
    foreach ($token in $retired) {
        if ($Text.Contains($token)) { throw "Retired token '$token' in $Path" }
    }
}
Assert-NoRetiredToken -Text "clean`n" -Path '<clean-control>'
$mutationRejects = 0
foreach ($token in $retired) {
    $rejected = $false
    try {
        Assert-NoRetiredToken -Text ("clean`n" + $token) -Path '<mutation>'
    } catch {
        if (-not $_.Exception.Message.Contains($token)) { throw }
        $rejected = $true
    }
    if (-not $rejected) { throw "Mutation was not rejected: $token" }
    ++$mutationRejects
}
if ($mutationRejects -ne $retired.Count) {
    throw "Mutation rejection count $mutationRejects != $($retired.Count)"
}
```

- [ ] **Step 2: Run RED**

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1
```

Expected: fails on old commands, carousel transition fields, Task compatibility path, Runtime phases/move/transition/fallback select, View old callbacks/ACK timer/semantic fields, and legacy test names.

- [ ] **Step 3: Migrate remaining tests to the final protocol first**

Apply this exact test migration inventory. A row is complete only when every named `Remove` function is absent, every named `Keep/Add` function is called once by that file's `main`, and the assertions in `Proof` are present:

| Test file | Remove | Keep/Add | Proof |
|---|---|---|---|
| `app_events_test.c` | old field assertions inside `test_wallpaper_payload_is_a_bounded_value_contract` and `test_wallpaper_payload_round_trips_through_real_queue` | those two tests with final navigation fields, plus Task 1 `test_wallpaper_navigation_digest_vectors` and `test_wallpaper_navigation_lane_is_fifo_and_non_overwrite`, plus `test_reserved_command_holes_are_invalid` | values 4/5/6 fail `app_ui_command_post`; 27/28/29/30 equal the final constants; ninth lane enqueue is `ESP_ERR_NO_MEM`; eight FIFO values are byte-equal |
| `task_runtime_command_router_test.c` | `selection`/`selection_valid`, `selection_overwrite`, both selection sink initializers, and the NEXT/SELECT block in `main` | `test_navigation_lane_commands_bypass_event_router`, invoked at the start of `main` | all four navigation commands return false and invoke zero sinks; OPEN/CLOSE/playback/radio/normal counts retain their prior assertions |
| `domain_models_test.c` | `test_wallpaper_carousel_transition_refresh_and_hold`, `test_wallpaper_command_backpressure_has_no_partial_transition`, `test_wallpaper_carousel_domain_v11` | `test_wallpaper_committed_selection_projection`, `test_wallpaper_command_backpressure_has_no_partial_navigation_receipt`, `test_wallpaper_carousel_domain_v12` | `set_carousel` copies stable previous/current/next; no transition member or domain transition call compiles |
| `wallpaper_catalog_task_test.c` | `test_carousel_degeneracy_and_transition_contract`, `test_select_enqueue_failure_preserves_authoritative_transition`, `test_commit_invalidation_preserves_selection_and_reloads` | `test_carousel_degeneracy_is_stable_projection`, `test_navigation_commit_atomic_accept_and_worker_identity`, `test_navigation_duplicate_republish_and_digest_conflict`, `test_navigation_rejection_matrix_without_selection_mutation`, `test_navigation_projection_deadline_1499_1500_and_three_attempts`, `test_navigation_degraded_receipt_is_immutable_during_repair`, `test_navigation_status_before_and_after_terminal_repair` | accepted receipt is published before worker completion; APPLIED/REJECTED/DEGRADED and projection generation/worker request are asserted; retry repair never rewrites immutable receipt |
| `wallpaper_runtime_test.c` | `test_single_visit_attach_move_and_detach`, `test_command_failure_rolls_back_and_ack_timeout_reopens_move`, `test_management_intent_and_ack_are_runtime_owned`, `test_failed_management_cancel_retries_original_on_ack`, `test_failed_fallback_select_fences_gesture_until_ack`, `test_deferred_catalog_cancels_stale_fallback_retry`, `test_management_detach_cancels_recreated_fallback_timer`, `test_fallback_cannot_post_inside_active_transaction`, `test_expired_active_ack_cannot_post_fallback_select`, `test_fallback_retry_after_move_expiry_is_out_of_band`, `test_catalog_invalidation_cancels_backpressured_intent`, `test_transition_ack_posts_one_typed_selection_commit`, `test_obscured_move_has_no_business_side_effect`, `test_ack_expiry_boundary_precedes_matching`, `test_ack_timeout_clock_wrap_is_safe`, `test_removed_target_cannot_accept_stale_matching_ack`, `test_authoritative_cancel_reopens_acknowledged_transaction`, `test_acknowledged_select_post_failure_stays_fail_closed` | Task 3 `test_wallpaper_runtime_lookup_is_pure`, `test_wallpaper_runtime_resolve_item_is_pure`, and `test_failed_current_uses_visual_fallback_without_command`; retain cache/frame/preview tests | byte-purity runners pass and fallback increments no command counter |
| `app_interaction_bindings_test.c` | `test_rebind_modal_settles_admitted_horizontal_move`, `test_rebind_move_cancel_retries_then_waits_for_idle`, `test_rebind_move_retry_preserves_select_posted`, `test_rebind_move_retry_accepts_authoritative_idle`, `test_rebind_move_cancel_retry_exhaustion_aborts_request`, `test_settings_round_trip_preserves_pending_wallpaper_move`, `test_wallpaper_cancel_post_failure_retries_before_move_ack`, `test_wallpaper_real_horizontal_cached_event_chain`, `test_wallpaper_real_horizontal_cancel_and_new_gesture`, `test_wallpaper_horizontal_requires_ready_admitted_neighbor`, `test_wallpaper_authoritative_mismatch_rebounds_fail_closed`, `test_wallpaper_ready_authoritative_mismatch_rebinds_from_cache`, `test_wallpaper_uncached_authoritative_identity_fails_closed`, `test_wallpaper_cached_reverse_gesture_has_no_loader_calls`, `test_wallpaper_commit_keeps_target_visible_until_select_ack`, `test_wallpaper_cancel_is_queued_before_task_snapshot`, `test_wallpaper_commit_waits_for_task_snapshot`, `test_wallpaper_ack_timeout_rebounds_silent_transition`, `test_wallpaper_ack_timer_lifecycle_is_idempotent`, `test_wallpaper_real_direction_reversal_rebounds`, `test_wallpaper_carousel_neighbor_complete_and_cancel`, `test_wallpaper_carousel_repeated_wrap_stays_bounded`, `test_carousel_release_and_fresh_visit_are_balanced`, `test_wallpaper_task_runtime_direction_reversal_fence`, `test_wallpaper_task_runtime_repeated_swipes_reopen`, `test_wallpaper_task_runtime_press_during_commit_settle_reopens` | Task 3 `test_wallpaper_view_navigation_matrix` and Task 4 `test_navigation_two_contact_topological_orders`, `test_navigation_catalog_size_matrix_twenty_releases`, `test_navigation_capacity_thirty_three_and_rejects_thirty_four`, `test_navigation_deadline_and_uncertainty_matrix`, `test_navigation_preemption_invalidation_and_reentry_matrix`; retain delete/hold/preview/cache/frame/source tests | 79/80 threshold, READY/DEFERRED, allocation failure, promoted settle, cancel, 499/500 boundaries, held-worker cadences 1/2/3/20, 20/33/34 are all invoked |

Make the final runner lists explicit rather than retaining name-pattern dispatch:

```c
/* task_runtime_command_router_test.c */
static task_runtime_command_sinks_t final_routes(fake_sinks_t *sinks) {
    return (task_runtime_command_sinks_t){
        .normal_enqueue=normal_enqueue,.normal_context=sinks,
        .page_overwrite=page_overwrite,.page_context=sinks,
        .playback_overwrite=playback_overwrite,.playback_context=sinks,
        .playback_stop_overwrite=playback_stop_overwrite,
        .playback_stop_context=sinks,.radio_overwrite=radio_overwrite,
        .radio_context=sinks,.radio_stop_overwrite=radio_stop_overwrite,
        .radio_stop_context=sinks,.next_lifecycle_order=next_lifecycle_order,
        .lifecycle_order_context=sinks};
}
static void test_navigation_lane_commands_bypass_event_router(void) {
    const app_ui_command_type_t types[] = {
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN,
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END,
        APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT,
        APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS };
    for(size_t i=0;i<sizeof(types)/sizeof(types[0]);++i) {
        fake_sinks_t log={0};
        const task_runtime_command_sinks_t sinks=final_routes(&log);
        app_ui_command_t command=APP_UI_COMMAND_INITIALIZER(
            APP_ID_WALLPAPER,types[i]);
        assert(!task_runtime_route_ui_command(&command,&sinks));
        assert(log.normal_count==0U&&!log.page_valid&&!log.playback_valid&&
               !log.playback_stop_valid&&!log.radio_valid&&!log.radio_stop_valid);
    }
}
/* domain_models_test.c */
static void stable_slot(app_ui_wallpaper_slot_t *slot,
    uint32_t item_id,uint16_t visible_index) {
    memset(slot,0,sizeof(*slot));slot->valid=1U;
    slot->visible_index=visible_index;slot->item.item_id=item_id;
    slot->item.available=1U;
}
static void test_wallpaper_committed_selection_projection(void) {
    wallpaper_state_t state;wallpaper_state_init(&state);
    app_ui_wallpaper_carousel_state_t projection={
        .catalog_revision=7U,.selected_item_id=20U,
        .selected_visible_index=1U,.total_count=3U};
    stable_slot(&projection.previous,10U,0U);
    stable_slot(&projection.current,20U,1U);
    stable_slot(&projection.next,30U,2U);
    assert(wallpaper_state_set_carousel(&state,&projection));
    assert(memcmp(&state.carousel,&projection,sizeof(projection))==0);
}
/* wallpaper_runtime_test.c */
static void test_failed_current_uses_visual_fallback_without_command(void) {
    fake_lvgl_reset();
    fake_runtime_t fake={.post_result=true,.fail_item_id=22U};
    wallpaper_runtime_t runtime={0};
    const wallpaper_runtime_ports_t ports=fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime,&ports));
    const app_ui_msg_t message=catalog_message();
    wallpaper_runtime_state(&runtime,&message);
    runtime_surface_fixture_t fixture={0};
    build_and_attach_runtime_surface(&runtime,&fixture);
    wallpaper_runtime_snapshot_t snapshot={0};
    assert(wallpaper_runtime_snapshot(&runtime,&snapshot));
    assert(snapshot.display_is_fallback&&snapshot.display_item_id==33U);
    assert(snapshot.display_visible_index==2U&&snapshot.display_descriptor!=NULL);
    assert(fake.post_calls==0U);
    detach_and_destroy_runtime_surface(&runtime,&fixture);
    wallpaper_runtime_deinit(&runtime);
}
/* app_events_test.c */
static void test_reserved_command_holes_are_invalid(void) {
    for(int value=4;value<=6;++value) {
        app_ui_command_t command=APP_UI_COMMAND_INITIALIZER(
            APP_ID_WALLPAPER,(app_ui_command_type_t)value);
        assert(app_ui_command_post(&command)==ESP_ERR_INVALID_ARG);
    }
    assert(APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN==27);
    assert(APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END==28);
    assert(APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT==29);
    assert(APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS==30);
}
```

In `esp32/tests/host/CMakeLists.txt`, retain all test targets and append these production-coupling assertions; no source file is removed from a target in Task 5:

```cmake
get_target_property(APP_INTERACTION_SOURCES app_interaction_bindings_test SOURCES)
list(FIND APP_INTERACTION_SOURCES
    "${EEBADGE_PROJECT_ROOT}/components/ui/apps/wallpaper/wallpaper_controller.c"
    CONTROLLER_SOURCE_INDEX)
list(FIND APP_INTERACTION_SOURCES
    "${EEBADGE_PROJECT_ROOT}/components/ui/apps/wallpaper/wallpaper_navigation_session_closer.c"
    CLOSER_SOURCE_INDEX)
list(FIND APP_INTERACTION_SOURCES
    "${EEBADGE_PROJECT_ROOT}/components/app_events/wallpaper_navigation.c"
    DIGEST_SOURCE_INDEX)
if(CONTROLLER_SOURCE_INDEX LESS 0 OR CLOSER_SOURCE_INDEX LESS 0 OR
   DIGEST_SOURCE_INDEX LESS 0)
    message(FATAL_ERROR "app_interaction must link real controller/closer/digest")
endif()
```

- [ ] **Step 4: Remove old command/state/domain/Task compatibility**

Replace the command enum with this complete final declaration; there are no enum identifiers for 4/5/6 and no `wallpaper_select` payload union member:

```c
typedef enum {
    APP_UI_CMD_NONE=0,APP_UI_CMD_REQUEST_STATE=1,
    APP_UI_CMD_OPEN_APP=2,APP_UI_CMD_CLOSE_APP=3,
    APP_UI_CMD_CODEX_USAGE_REFRESH=7,
    APP_UI_CMD_CODEX_USAGE_NEXT_PAGE=8,
    APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE=9,
    APP_UI_CMD_HOLD_BEGIN=10,APP_UI_CMD_HOLD_RELEASE=11,
    APP_UI_CMD_HOLD_CANCEL=12,APP_UI_CMD_POMODORO_SET_DURATION=13,
    APP_UI_CMD_POMODORO_START=14,APP_UI_CMD_POMODORO_PAUSE=15,
    APP_UI_CMD_POMODORO_RESUME=16,APP_UI_CMD_POMODORO_RESET=17,
    APP_UI_CMD_WALLPAPER_DELETE_REVEAL=18,
    APP_UI_CMD_WALLPAPER_DELETE_ARM=19,
    APP_UI_CMD_WALLPAPER_DELETE_CLOSE=20,APP_UI_CMD_WALLPAPER_DELETE=21,
    APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST=22,
    APP_UI_CMD_WALLPAPER_PLAYBACK_STOP=23,
    APP_UI_CMD_WALLPAPER_CATALOG_REQUEST=24,
    APP_UI_CMD_WALLPAPER_RADIO_START=25,
    APP_UI_CMD_WALLPAPER_RADIO_STOP=26,
    APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN=27,
    APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END=28,
    APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT=29,
    APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS=30,
    APP_UI_CMD_COUNT=31
} app_ui_command_type_t;
```

Replace `ui_command_is_valid`'s type clause in `app_events.c` with the explicit hole fence:

```c
if(command==NULL) return false;
const int type=(int)command->type;
return command->version==APP_UI_COMMAND_VERSION&&
       command->size==sizeof(*command)&&app_id_is_valid(command->app_id)&&
       type>APP_UI_CMD_NONE&&type<APP_UI_CMD_COUNT&&
       type!=4&&type!=5&&type!=6;
```

Replace the carousel declaration with the stable projection, and retain the Task 1 `navigation` member in Wallpaper state:

```c
typedef struct {
    uint32_t catalog_revision,selected_item_id;
    uint16_t selected_visible_index,total_count;
    app_ui_wallpaper_slot_t previous,current,next;
} app_ui_wallpaper_carousel_state_t;
typedef struct {
    app_ui_wallpaper_carousel_state_t carousel;
    uint32_t playback_item_id,playback_request_sequence;
    app_ui_wallpaper_playback_permission_t playback_permission;
    uint32_t transfer_received_bytes,transfer_total_bytes;
    uint16_t custom_capacity,error_code;
    uint8_t page,hold_active,hold_percent,exit_requested,ble_lifecycle,ble_status;
    char passkey_text[APP_UI_WALLPAPER_PASSKEY_BYTES];
    uint8_t delete_state;uint16_t rebind_error_code;
    uint8_t rebind_state,rebind_seconds_remaining;
    app_ui_wallpaper_navigation_state_t navigation;
} app_ui_wallpaper_state_t;
_Static_assert(sizeof(app_ui_wallpaper_carousel_state_t)==276U,"carousel ABI");
_Static_assert(offsetof(app_ui_wallpaper_state_t,navigation)==320U,"navigation offset");
_Static_assert(sizeof(app_ui_wallpaper_state_t)==440U,"wallpaper ABI");
_Static_assert(sizeof(app_ui_msg_t)==464U,"message ABI");
_Static_assert(sizeof(app_ui_command_t)==56U,"command ABI");
```

In `wallpaper_state.h/.c`, delete the declarations and complete function definitions named `wallpaper_state_focus_next`, `wallpaper_state_focus_previous`, `wallpaper_state_finish_transition`, and `wallpaper_state_cancel_transition`. `wallpaper_state_select_item` remains because delete replacement, reserve eviction, factory reset, and reorder are Task-owned committed-selection operations. Replace its body with a direct stable-selection update:

```c
bool wallpaper_state_select_item(wallpaper_state_t *state,uint32_t item_id) {
    if(state==NULL||item_id==0U) return false;
    const app_ui_wallpaper_slot_t *slots[3]={
        &state->carousel.previous,&state->carousel.current,&state->carousel.next};
    for(size_t i=0;i<3U;++i) {
        if(!slots[i]->valid||slots[i]->item.item_id!=item_id) continue;
        state->carousel.selected_item_id=item_id;
        state->carousel.selected_visible_index=slots[i]->visible_index;
        return true;
    }
    return false;
}
```

In `task_wallpaper.h`, delete `TASK_WALLPAPER_RESULT_COMMIT_COMPLETE`, `task_wallpaper_commit_result_t`, and the worker-result union member `commit`; `TASK_WALLPAPER_RESULT_CATALOG` with `normalized_projection` is the sole catalog/projection final. In `task_wallpaper.c`, first delete this entire contiguous old handler range, from the NEXT branch opener through the SELECT call's final `);`; leave the following shared `} else if (command->type == APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) {` line in place for the replacement below:

```c
    } else if (command->type == APP_UI_CMD_WALLPAPER_NEXT_PAGE) {
        changed = navigate(task, true);
    } else if (command->type == APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE) {
        changed = navigate(task, false);
    } else if (command->type == APP_UI_CMD_WALLPAPER_SELECT) {
        changed = select_item(
            task, command->payload.wallpaper_select.item_id);
```

After that deletion, RADIO_STOP closes immediately against PLAYBACK_REQUEST. Delete the complete static definitions `navigate` and the old compatibility `select_item`, plus the `TASK_WALLPAPER_RESULT_COMMIT_COMPLETE` branch in `apply_worker_result`; only then delete the three enum identifiers and `wallpaper_select` union member. Replace the now-adjacent PLAYBACK_REQUEST condition line with the final navigation chain below. The function remains an `if/else if` chain; do not introduce bare `case` labels or convert it to a partial switch:

```c
    } else if(command->type==
              APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN) {
        changed=handle_navigation_begin(
            task,&command->payload.wallpaper_navigation_session);
    } else if(command->type==
              APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END) {
        changed=handle_navigation_end(
            task,&command->payload.wallpaper_navigation_session);
    } else if(command->type==APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT) {
        changed=handle_navigation_commit(task,command,now_ms);
    } else if(command->type==
              APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS) {
        changed=handle_navigation_status(
            task,&command->payload.wallpaper_navigation_status);
    } else if(command->type==APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) {
```

Replace the original `} else if (command->type == APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) {` line with this block. The first line closes RADIO_STOP; the last line opens the same PLAYBACK_REQUEST branch, whose complete original body and playback/delete/hold tail remain directly below it.

Only `test_wallpaper_task_bounds_worker_results_and_refreshes_after_commit` remains after the Task 5 test migration and needs a normalized final helper. `test_wallpaper_command_backpressure_has_no_partial_transition` is deleted as a complete function by Step 3 and has no final-fixture edit. `test_wallpaper_delete_business_serialization` has only a DELETE_ITEM request and no projection LOAD; remove its `commit_during_delete` initializer/enqueue/tick block and retain the immediately following `assert(!task_wallpaper_take_worker_command(&pending,&worker_command));` plus `assert(wallpaper_delete_owner_active(&pending));`. Do not create a normalized final in that delete-owner test.

Add these complete definitions only to `domain_models_test.c`:

```c
static task_wallpaper_worker_result_t final_projection_result(
    const task_wallpaper_worker_command_t *request,const app_ui_msg_t *fixture) {
    const app_ui_wallpaper_carousel_state_t *c=&fixture->payload.wallpaper.carousel;
    task_wallpaper_worker_result_t result={
        .catalog_epoch=request->catalog_epoch,
        .type=TASK_WALLPAPER_RESULT_CATALOG,
        .payload.normalized_projection={
            .worker_request_sequence=request->request_sequence,
            .projection_generation=request->projection_generation,
            .validated_catalog_revision=c->catalog_revision,
            .requested_item_id=request->item_id,
            .selected_item_id=c->current.item.item_id,
            .requested_former_visible_index=request->selected_visible_index,
            .selected_visible_index=c->current.visible_index,
            .replacement_visible_index=UINT16_MAX,.total_count=c->total_count,
            .custom_capacity=8U,
            .normalization_reason=TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM,
            .previous=c->previous,.current=c->current,.next=c->next}};
    return result;
}
static void finish_captured_load(task_wallpaper_t *task,
    const task_wallpaper_worker_command_t *load,const app_ui_msg_t *fixture,
    uint64_t now_ms) {
    assert(task!=NULL&&load!=NULL&&fixture!=NULL);
    assert(load->type==TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    const task_wallpaper_worker_result_t final=
        final_projection_result(load,fixture);
    assert(final.payload.normalized_projection.worker_request_sequence==
           load->request_sequence);
    assert(final.payload.normalized_projection.projection_generation==
           load->projection_generation);
    assert(final.payload.normalized_projection.selected_item_id==
           fixture->payload.wallpaper.carousel.current.item.item_id);
    assert(task_wallpaper_enqueue_worker_result(task,&final));
    assert(task_wallpaper_tick(task,now_ms));
}
```

In `test_wallpaper_task_bounds_worker_results_and_refreshes_after_commit`, keep the first call that consumes the upload-refresh LOAD and capture the value immediately. Replace its old assertion/final section with this exact order; `finish_captured_load` receives that saved value and never calls `task_wallpaper_take_worker_command`:

```c
const task_wallpaper_worker_result_t upload_invalidated={
    .catalog_epoch=task_wallpaper_catalog_epoch(&task),
    .type=TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED,
    .payload.catalog_invalidation={
        .reason=TASK_WALLPAPER_CATALOG_INVALIDATED_COMMIT,
        .catalog_revision=message.payload.wallpaper.carousel.catalog_revision+1U}};
assert(task_wallpaper_enqueue_worker_result(&task,&upload_invalidated));
assert(task_wallpaper_tick(&task,4U));
assert(task_wallpaper_take_worker_command(&task,&worker_command));
assert(worker_command.type==TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
const task_wallpaper_worker_command_t upload_refresh_load=worker_command;
app_ui_msg_t upload_projection=APP_UI_MSG_INITIALIZER(
    APP_ID_WALLPAPER,APP_UI_STATE_WALLPAPER);
upload_projection.payload.wallpaper.carousel=task.state.carousel;
upload_projection.payload.wallpaper.carousel.catalog_revision=
    upload_invalidated.payload.catalog_invalidation.catalog_revision;
finish_captured_load(
    &task,&upload_refresh_load,&upload_projection,5U);
```

Continue the test with CLOSE_APP at 6U and its state assertion at 6U; the old second COMMIT_COMPLETE enqueue/tick is deleted.

Remove `s_wallpaper_selection_queue` from its declaration, init failure predicate, `xQueueCreate`, cleanup, delete, drain, and sink initializer in `task_runtime.c`. The final start of every Runtime tick and final event-router sink table are:

```c
app_ui_command_t command;
now_ms=runtime_now_ms();
while(app_wallpaper_navigation_take(&command,0U)==ESP_OK)
    (void)task_wallpaper_handle_command(&s_wallpaper,&command,now_ms);
while(xQueueReceive(s_command_queue,&command,0)==pdTRUE)
    handle_command(&command,now_ms);
if(xQueueReceive(s_wallpaper_page_queue,&command,0)==pdTRUE)
    handle_command(&command,now_ms);

const task_runtime_command_sinks_t sinks={
    .normal_enqueue=enqueue_normal_command,.normal_context=s_command_queue,
    .page_overwrite=overwrite_lifecycle_command,.page_context=s_wallpaper_page_queue,
    .playback_overwrite=overwrite_lifecycle_command,
    .playback_context=s_playback_lifecycle_queue,
    .playback_stop_overwrite=overwrite_lifecycle_command,
    .playback_stop_context=s_playback_stop_queue,
    .radio_overwrite=overwrite_lifecycle_command,
    .radio_context=s_radio_lifecycle_queue,
    .radio_stop_overwrite=overwrite_lifecycle_command,
    .radio_stop_context=s_radio_stop_queue,
    .next_lifecycle_order=next_lifecycle_order,.lifecycle_order_context=NULL};
```

Replace `task_runtime_command_sinks_t` with that same six-sink shape (normal, page, playback, playback-stop, radio, radio-stop, then order/context). At the top of `task_runtime_route_ui_command`, before any sink selection, add:

```c
if(command->app_id==APP_ID_WALLPAPER&&
   (command->type==APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN||
    command->type==APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END||
    command->type==APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT||
    command->type==APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS)) return false;
```

- [ ] **Step 5: Remove Runtime/View rollback state and visual fallback posts**

In `wallpaper_runtime.h`, delete `WALLPAPER_RUNTIME_ACK_TIMEOUT_MS`, `wallpaper_transaction_phase_t`, the declarations of `wallpaper_runtime_move`/`wallpaper_runtime_transition`, and these exact members from `wallpaper_runtime_t`: `command_sequence`, `pending_item_id`, `cancel_item_id`, `cancel_started_sequence`, `fallback_item_id`, `fallback_source_item_id`, `pending_started_ms`, `fallback_visible_index`, `transaction_phase`, `pending_direction`, `fallback_select_posted`, `management_visual_committed`, and `fallback_retry_timer`. Keep `ports.post_command` because preview playback START/STOP still uses it. In `wallpaper_runtime.c`, delete the complete definitions `post_select`, `fallback_retry_timer_cb`, `schedule_fallback_retry`, `wallpaper_runtime_move`, and `wallpaper_runtime_transition`; replace `update_fallback` and `clear_fallback` with visual-only bodies:

```c
static void clear_fallback(wallpaper_runtime_t *runtime) {
    runtime->local_image_error=false;
}
static void update_fallback(wallpaper_runtime_t *runtime) {
    if(runtime==NULL||!runtime->state_seen) return;
    const wallpaper_cache_entry_t *current=find_cache_entry_const(
        &runtime->image_cache,runtime->state.carousel.current.item.item_id);
    runtime->local_image_error=current!=NULL&&
        current->state==WALLPAPER_CACHE_FAILED;
}
```

In `wallpaper_view.h`, delete `WALLPAPER_VIEW_ACK_TIMEOUT_MS`, `wallpaper_view_semantic_ack_t`, `swipe_begin`, `transition_complete`, `transition_cancel`, `wallpaper_view_apply_semantic_ack`, and the two `transition_active` fields plus `target_selected`. The complete final callback declaration is:

```c
typedef struct {
    wallpaper_navigation_preview_result_t (*navigation_preview)(
        uint32_t,int8_t,wallpaper_navigation_preview_t *,void *);
    wallpaper_navigation_release_result_t (*navigation_release)(
        uint32_t,int8_t,const wallpaper_navigation_preview_t *,
        uint32_t,uint64_t,void *);
    void (*navigation_presentation_terminal)(
        uint64_t,uint32_t,uint32_t,
        wallpaper_navigation_presentation_result_t,void *);
    bool (*delete_reveal)(void *);void (*delete_tap)(void *);
    bool (*delete_close)(void *);void (*hold_begin)(void *);
    void (*hold_release)(void *);void (*hold_cancel)(void *);
    bool (*preview_request)(uint32_t,void *);void (*preview_close)(void *);
    void (*interaction_complete)(void *);void *context;
} wallpaper_view_callbacks_t;
```

In `wallpaper_view.c`, delete the ACK timer storage, `ack_timeout_cb`, `start_ack_timer`, `interrupt_ack_for_new_gesture`, and `wallpaper_view_apply_semantic_ack`; delete assignments/reads of `s_navigation_accepted`, `s_navigation_target_selected`, `s_data.transition_active`, `s_settle_select_current`, and callback transition fields. Keep delete ACK/reveal timers because those implement the non-top delete menu. Use only the Task 3 bodies for gesture/release/queued/cancel/terminal and the Task 4 final `settle_ready`/interrupt bodies.

In `wallpaper_controller.c`, delete the complete definitions `clear_modal_move_runtime_transaction`, `wait_for_authoritative_modal_move_idle`, `settle_modal_move_without_cancel`, `post_modal_move_cancel`, `apply_interaction_semantic_ack`, `swipe_begin`, `transition_complete`, and `transition_cancel`; delete every call to `wallpaper_runtime_move`, `wallpaper_runtime_transition`, and `wallpaper_view_apply_semantic_ack`. The only replacements are:

```c
/* old swipe_begin caller */
const wallpaper_navigation_preview_result_t result=
    navigation_preview(gesture_id,direction,preview,NULL);
/* old transition-complete/cancel callback slots */
.navigation_release=navigation_release,
.navigation_presentation_terminal=navigation_presentation_terminal,
/* old modal-move settlement entry */
if(!wallpaper_controller_prepare_modal_preemption()) return false;
/* old leave/delete/settings cancellation entry */
wallpaper_controller_preempt_navigation(reason);
```

The following executable post-edit manifest covers every production/test file in this task and makes an omitted mechanical deletion fail before GREEN:

```powershell
$mustBeAbsent=@{
'esp32/components/app_events/include/eebadge/events/ui_command.h'=@('NEXT_PAGE','PREVIOUS_PAGE','wallpaper_select');
'esp32/components/app_events/include/eebadge/events/ui_state.h'=@('transition_target_item_id','transition_target_visible_index','transition_direction','transition_active');
'esp32/components/app/domain/wallpaper/wallpaper_state.h'=@('wallpaper_state_focus_next','wallpaper_state_focus_previous','wallpaper_state_finish_transition','wallpaper_state_cancel_transition');
'esp32/components/app/domain/wallpaper/wallpaper_state.c'=@('wallpaper_state_focus_next','wallpaper_state_focus_previous','wallpaper_state_finish_transition','wallpaper_state_cancel_transition');
'esp32/components/app/tasks/task_wallpaper.h'=@('TASK_WALLPAPER_RESULT_COMMIT_COMPLETE','task_wallpaper_commit_result_t');
'esp32/components/app/tasks/task_wallpaper.c'=@('static bool navigate(','static bool select_item(','TASK_WALLPAPER_RESULT_COMMIT_COMPLETE','APP_UI_CMD_WALLPAPER_NEXT_PAGE','APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE','APP_UI_CMD_WALLPAPER_SELECT');
'esp32/components/app/tasks/task_runtime.c'=@('s_wallpaper_selection_queue','selection_overwrite');
'esp32/components/app/tasks/task_runtime_command_router.h'=@('selection_overwrite','selection_context');
'esp32/components/app/tasks/task_runtime_command_router.c'=@('selection_overwrite','APP_UI_CMD_WALLPAPER_SELECT');
'esp32/components/ui/apps/wallpaper/wallpaper_runtime.h'=@('WALLPAPER_RUNTIME_ACK_TIMEOUT_MS','wallpaper_transaction_phase_t','wallpaper_runtime_move','wallpaper_runtime_transition','fallback_retry_timer');
'esp32/components/ui/apps/wallpaper/wallpaper_runtime.c'=@('post_select(','schedule_fallback_retry(','wallpaper_runtime_move(','wallpaper_runtime_transition(');
'esp32/components/ui/apps/wallpaper/wallpaper_view.h'=@('WALLPAPER_VIEW_ACK_TIMEOUT_MS','wallpaper_view_semantic_ack_t','transition_complete','transition_cancel','wallpaper_view_apply_semantic_ack');
'esp32/components/ui/apps/wallpaper/wallpaper_view.c'=@('ack_timeout_cb(','start_ack_timer(','interrupt_ack_for_new_gesture(','wallpaper_view_apply_semantic_ack(');
'esp32/components/ui/apps/wallpaper/wallpaper_controller.c'=@('wallpaper_runtime_move(','wallpaper_runtime_transition(','wallpaper_view_apply_semantic_ack(','static void transition_complete(','static void transition_cancel(');
'esp32/tests/host/domain_models_test.c'=@('TASK_WALLPAPER_RESULT_COMMIT_COMPLETE','APP_UI_CMD_WALLPAPER_NEXT_PAGE','APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE','APP_UI_CMD_WALLPAPER_SELECT');
'esp32/tests/host/wallpaper_catalog_task_test.c'=@('TASK_WALLPAPER_RESULT_COMMIT_COMPLETE','APP_UI_CMD_WALLPAPER_NEXT_PAGE','APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE','APP_UI_CMD_WALLPAPER_SELECT');
'esp32/tests/host/app_interaction_bindings_test.c'=@('TASK_WALLPAPER_RESULT_COMMIT_COMPLETE','APP_UI_CMD_WALLPAPER_NEXT_PAGE','APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE','APP_UI_CMD_WALLPAPER_SELECT')
}
foreach($entry in $mustBeAbsent.GetEnumerator()) {
    $text=Get-Content -Raw -LiteralPath $entry.Key
    foreach($token in $entry.Value) {
        if($text.Contains($token)){throw "$($entry.Key) retained $token"}
    }
}
```

- [ ] **Step 6: Reverse active docs and architecture contracts**

Append the following complete final-contract block to `simulator-interaction-parity.test.ps1` and remove its four old transition-field/domain-function assertions at lines 423-456:

```powershell
$state=Get-Content -Raw "$projectRoot/components/app_events/include/eebadge/events/ui_state.h"
$runtimeHeader=Get-Content -Raw "$projectRoot/components/ui/apps/wallpaper/wallpaper_runtime.h"
$viewHeader=Get-Content -Raw "$projectRoot/components/ui/apps/wallpaper/wallpaper_view.h"
$required=@('app_ui_wallpaper_committed_selection_t','app_ui_wallpaper_navigation_state_t',
'wallpaper_runtime_resolve_neighbor','wallpaper_runtime_resolve_item',
'navigation_preview','navigation_release','navigation_presentation_terminal',
'wallpaper_view_present_queued')
$joined=$state+"`n"+$runtimeHeader+"`n"+$viewHeader
foreach($token in $required){if(-not $joined.Contains($token)){throw "missing final parity token $token"}}
foreach($token in @('transition_target_item_id','transition_target_visible_index',
'transition_direction','transition_active','wallpaper_view_semantic_ack_t')){
 if($joined.Contains($token)){throw "retired parity token $token"}
}
```

Append this block to `wallpaper-ble-review.test.ps1`, replacing any older command/state ABI block:

```powershell
$command=Get-Content -Raw "$projectRoot/components/app_events/include/eebadge/events/ui_command.h"
$state=Get-Content -Raw "$projectRoot/components/app_events/include/eebadge/events/ui_state.h"
if($command -notmatch '#define\s+APP_UI_COMMAND_VERSION\s+8U' -or
   $state -notmatch '#define\s+APP_UI_MSG_VERSION\s+12U'){throw 'final ABI version mismatch'}
foreach($pair in @(@('SESSION_BEGIN','27'),@('SESSION_END','28'),
 @('COMMIT','29'),@('REQUEST_NAVIGATION_STATUS','30'))){
 if($command -notmatch ("APP_UI_CMD_WALLPAPER_(?:NAVIGATION_)?"+$pair[0]+"\s*=\s*"+$pair[1])){
  throw "navigation ABI mismatch $($pair[0])"
 }
}
foreach($token in @('transition_target_item_id','transition_active')){
 if($state.Contains($token)){throw "BLE review retained $token"}
}
```

Replace the navigation ownership portion of `wallpaper-ble-layering.test.ps1` with:

```powershell
$events=Get-Content -Raw "$projectRoot/components/app_events/app_events.c"
$runtime=Get-Content -Raw "$projectRoot/components/app/tasks/task_runtime.c"
$router=Get-Content -Raw "$projectRoot/components/app/tasks/task_runtime_command_router.c"
if($events -notmatch 'APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY' -or
   $runtime -notmatch 'app_wallpaper_navigation_take\s*\('){throw 'durable lane missing'}
if(($runtime+"`n"+$router) -match 's_wallpaper_selection_queue|selection_overwrite'){
 throw 'selection overwrite lane retained'
}
$take=$runtime.IndexOf('app_wallpaper_navigation_take')
$normalMatch=[regex]::Match($runtime,'xQueueReceive\s*\(\s*s_command_queue')
$pageMatch=[regex]::Match($runtime,'xQueueReceive\s*\(\s*s_wallpaper_page_queue')
if(-not $normalMatch.Success -or -not $pageMatch.Success){throw 'runtime drains missing'}
$normal=$normalMatch.Index;$page=$pageMatch.Index
if($take -lt 0 -or
   $take -gt $normal -or $take -gt $page){throw 'durable lane drain order regressed'}
```

Replace all of `business-runtime-contract.test.ps1` with this executable final contract:

```powershell
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$projectRoot=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$runtime=Get-Content -Raw "$projectRoot/components/app/tasks/task_runtime.c"
$router=Get-Content -Raw "$projectRoot/components/app/tasks/task_runtime_command_router.c"
function Require([string]$pattern,[string]$reason){
 if(($runtime+"`n"+$router) -notmatch $pattern){throw $reason}
}
Require 'while\s*\(\s*app_wallpaper_navigation_take\s*\(' 'durable lane is not drained'
Require 's_wallpaper_page_queue' 'page lifecycle mailbox missing'
Require 's_playback_stop_queue' 'playback stop mailbox missing'
Require 's_playback_lifecycle_queue' 'playback lifecycle mailbox missing'
Require 's_radio_stop_queue' 'radio stop mailbox missing'
Require 's_radio_lifecycle_queue' 'radio lifecycle mailbox missing'
Require 'task_runtime_command_order_after' 'lifecycle ordering fence missing'
if(($runtime+"`n"+$router) -match 's_wallpaper_selection_queue|selection_overwrite'){
 throw 'retired selection overwrite remains'
}
$laneMatch=[regex]::Match($runtime,'app_wallpaper_navigation_take')
$normalMatch=[regex]::Match($runtime,'xQueueReceive\s*\(\s*s_command_queue')
$pageMatch=[regex]::Match($runtime,'xQueueReceive\s*\(\s*s_wallpaper_page_queue')
if(-not $laneMatch.Success -or -not $normalMatch.Success -or
   -not $pageMatch.Success){throw 'required runtime drains missing'}
$lane=$laneMatch.Index;$normal=$normalMatch.Index;$page=$pageMatch.Index
if($lane -ge $normal -or $lane -ge $page){throw 'navigation lane must drain first'}
'business-runtime-contract: PASS'
```

Add these exact final checks to the other three Task 5 gates:

```powershell
# launcher-wallpaper-layering.test.ps1
if($controller -notmatch 'wallpaper_controller_prepare_modal_preemption' -or
   $controller -notmatch 'wallpaper_controller_preempt_navigation' -or
   $view -notmatch 'WALLPAPER_NAV_PREEMPT_SETTINGS|WALLPAPER_NAV_PREEMPT_DELETE'){
 throw 'Launcher/Settings/delete preemption topology regressed'
}
# wallpaper-value-contract.test.ps1
if($command -notmatch 'APP_UI_CMD_COUNT\s*=\s*31' -or
   $state -notmatch 'app_ui_wallpaper_navigation_state_t\s+navigation'){
 throw 'final navigation value contract missing'
}
# wallpaper-single-owner-navigation.test.ps1, after the mutation loop from Step 1
if($runtimeHeader -notmatch 'wallpaper_runtime_resolve_neighbor' -or
   $runtimeHeader -notmatch 'wallpaper_runtime_resolve_item' -or
   $controller -notmatch 'APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT' -or
   $router -match 'APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT'){
 throw 'single-owner producer/lookup contract regressed'
}
```

Replace the navigation paragraphs in the four active documents with these exact statements (one statement per listed file in Files order):

```text
esp32/README.md: Wallpaper navigation uses the app_events-owned durable capacity-8 lane; Task owns committed selection and immutable receipts, and Controller owns one active request plus a capacity-32 intent FIFO.
esp32/components/ui/README.md: Wallpaper Runtime performs const neighbor/item lookup only. Wallpaper View owns the 220 ms lv_image presentation and reports one generation-fenced terminal result; it never posts selection commands.
docs/architecture/firmware-architecture.md: COMMIT and STATUS cross the durable lane. Admission/status uncertainty is serialized by Controller; Task receipt truth is immutable, while projection repair is reported separately as READY or DEGRADED.
docs/handover/2026-08-11-main-dev-hybrid-integration.md: The navigation correction is docs/superpowers/specs/2026-08-16-wallpaper-single-owner-navigation-design.md. Launcher remains home, top-edge down opens global Settings, other downward gestures retain delete behavior, and Wallpaper uses native lv_image sources.
```

- [ ] **Step 7: Run repository-wide GREEN and retired-token audit**

```powershell
cmake --build esp32/.cache/host-tests/app-events --target app_events_test_run wallpaper_navigation_session_closer_test_run task_runtime_command_router_test_run domain_models_test_run wallpaper_catalog_task_test_run wallpaper_projection_normalizer_test_run wallpaper_runtime_test_run wallpaper_surface_test_run app_interaction_bindings_test_run wallpaper_rebind_modal_test_run global_settings_sheet_test_run gesture_arena_test_run home_navigation_test_run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/run-tests.ps1 -Suite architecture
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/host/business-runtime-contract.test.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File esp32/tests/workflow/navigation-trace-parser.test.ps1
$retired = @(
    ('APP_UI_CMD_WALLPAPER_'+'NEXT_PAGE'),('APP_UI_CMD_WALLPAPER_'+'PREVIOUS_PAGE'),
    ('APP_UI_CMD_WALLPAPER_'+'SELECT'),('WALLPAPER_TRANSACTION_'+'MOVE_PENDING'),
    ('WALLPAPER_TRANSACTION_'+'ACKNOWLEDGED'),('WALLPAPER_TRANSACTION_'+'SELECT_POSTED'),
    ('WALLPAPER_TRANSACTION_'+'CANCEL_PENDING'),('WALLPAPER_TRANSACTION_'+'CANCEL_POSTED'),
    ('wallpaper_runtime_'+'move'),('wallpaper_runtime_'+'transition'),
    ('transition_'+'complete'),('transition_'+'cancel'),('target_'+'selected'))
function Assert-NoRetiredToken([string]$Text,[string]$Path) {
    foreach($token in $retired) { if($Text.Contains($token)) { throw "$token in $Path" } }
}
$scanFiles = @(
    Get-ChildItem -Path @('esp32/components','esp32/tests') -Recurse -File |
        Where-Object Extension -in @('.c','.h','.ps1')
    Get-Item -LiteralPath @(
        'esp32/README.md',
        'esp32/components/ui/README.md',
        'docs/architecture/firmware-architecture.md',
        'docs/handover/2026-08-11-main-dev-hybrid-integration.md')
)
foreach ($file in $scanFiles) {
    Assert-NoRetiredToken (Get-Content -Raw -LiteralPath $file.FullName) $file.FullName
}
```

Expected: all commands exit 0; the split-token scan finds no retired value; frozen plans/specs/evidence are untouched.

- [ ] **Step 8: Commit and review Task 5**

```powershell
git add -- esp32/components/app_events/include/eebadge/events/ui_command.h esp32/components/app_events/include/eebadge/events/ui_state.h esp32/components/app/domain/wallpaper/wallpaper_state.h esp32/components/app/domain/wallpaper/wallpaper_state.c esp32/components/app/tasks/task_wallpaper.h esp32/components/app/tasks/task_wallpaper.c esp32/components/app/tasks/task_runtime.c esp32/components/app/tasks/task_runtime_command_router.h esp32/components/app/tasks/task_runtime_command_router.c esp32/components/ui/apps/wallpaper/wallpaper_runtime.h esp32/components/ui/apps/wallpaper/wallpaper_runtime.c esp32/components/ui/apps/wallpaper/wallpaper_view.h esp32/components/ui/apps/wallpaper/wallpaper_view.c esp32/components/ui/apps/wallpaper/wallpaper_controller.c esp32/tests/host/app_events_test.c esp32/tests/host/task_runtime_command_router_test.c esp32/tests/host/domain_models_test.c esp32/tests/host/wallpaper_catalog_task_test.c esp32/tests/host/wallpaper_runtime_test.c esp32/tests/host/app_interaction_bindings_test.c esp32/tests/host/CMakeLists.txt esp32/tests/host/business-runtime-contract.test.ps1 esp32/tests/architecture/launcher-wallpaper-layering.test.ps1 esp32/tests/architecture/wallpaper-value-contract.test.ps1 esp32/tests/architecture/wallpaper-single-owner-navigation.test.ps1 esp32/tests/architecture/simulator-interaction-parity.test.ps1 esp32/tests/architecture/wallpaper-ble-review.test.ps1 esp32/tests/architecture/wallpaper-ble-layering.test.ps1 esp32/README.md esp32/components/ui/README.md docs/architecture/firmware-architecture.md docs/handover/2026-08-11-main-dev-hybrid-integration.md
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

Run this exact block from repository root; it verifies the resolved cache containment before moving and requires the final runner count produced by the new architecture and workflow test files:

```powershell
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path 'C:\Users\landin\Desktop\kingham\EEBadge-fw-integration-main-dev').Path
$cacheRoot = [IO.Path]::GetFullPath((Join-Path $repo 'esp32/.cache'))
$hostCache = [IO.Path]::GetFullPath((Join-Path $cacheRoot 'host-tests'))
$cachePrefix = $cacheRoot.TrimEnd(
    [IO.Path]::DirectorySeparatorChar,
    [IO.Path]::AltDirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
if (-not $hostCache.StartsWith($cachePrefix, [StringComparison]::OrdinalIgnoreCase)) {
    throw "Unsafe host cache path: $hostCache"
}
if (Test-Path -LiteralPath $hostCache) {
    $cacheBackup = [IO.Path]::GetFullPath((Join-Path $cacheRoot (
        'host-tests-nav-' + (Get-Date -Format 'yyyyMMdd-HHmmssfff'))))
    if (-not $cacheBackup.StartsWith($cachePrefix, [StringComparison]::OrdinalIgnoreCase) -or
        (Test-Path -LiteralPath $cacheBackup)) { throw "Unsafe cache backup: $cacheBackup" }
    Move-Item -LiteralPath $hostCache -Destination $cacheBackup
}
$logRoot = Join-Path $env:TEMP ('eebadge-nav-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -LiteralPath $logRoot | Out-Null
$powerShell = (Get-Command powershell.exe -ErrorAction Stop).Source
$allOut = Join-Path $logRoot 'all.stdout.log'
$allErr = Join-Path $logRoot 'all.stderr.log'
$allProc = Start-Process $powerShell -WindowStyle Hidden -Wait -PassThru `
    -WorkingDirectory $repo `
    -ArgumentList @('-NoProfile','-ExecutionPolicy','Bypass',
        '-File','esp32/tests/run-tests.ps1','-Suite','all') `
    -RedirectStandardOutput $allOut -RedirectStandardError $allErr
if ($allProc.ExitCode -ne 0) { throw "all suite failed: $($allProc.ExitCode)" }
$sentinels = @(Select-String -LiteralPath $allOut `
    -Pattern '^EEBADGE_TESTS_OK suite=all count=[0-9]+ failures=0$')
if ($sentinels.Count -ne 1 -or
    $sentinels[0].Line -cne 'EEBADGE_TESTS_OK suite=all count=34 failures=0') {
    throw "Wrong final all sentinel: $($sentinels.Line -join ', ')"
}
$hostBuild = [IO.Path]::GetFullPath((Join-Path $repo 'esp32/.cache/host-tests/app-events'))
$focusedTargets = @(
    'app_events_test_run','wallpaper_catalog_task_test_run',
    'wallpaper_runtime_test_run','wallpaper_surface_test_run',
    'app_interaction_bindings_test_run','wallpaper_rebind_modal_test_run',
    'global_settings_sheet_test_run','wallpaper_navigation_session_closer_test_run',
    'wallpaper_projection_normalizer_test_run','task_runtime_command_router_test_run',
    'domain_models_test_run')
$focusOut = Join-Path $logRoot 'focused.stdout.log'
$focusErr = Join-Path $logRoot 'focused.stderr.log'
$focusProc = Start-Process (Get-Command cmake.exe).Source -WindowStyle Hidden -Wait -PassThru `
    -WorkingDirectory $repo `
    -ArgumentList (@('--build',$hostBuild,'--target') + $focusedTargets) `
    -RedirectStandardOutput $focusOut -RedirectStandardError $focusErr
if ($focusProc.ExitCode -ne 0) { throw "focused tests failed: $($focusProc.ExitCode)" }
```

The first seven entries are the acceptance set; closer, normalizer, real command-router, and domain targets are the four protocol-ownership additions. The closer and normalizer run targets are also `ALL`, so `app-events-host.test.ps1` executes them inside the 34-test aggregate.

- [ ] **Step 2: Run V1 then S3 clean builds serially and validate seven-artifact manifests**

```powershell
$esp32Root = Join-Path $repo 'esp32'
$env:PYTHONUTF8 = '1'; $env:PYTHONIOENCODING = 'utf-8'
foreach ($board in @('eebadge_v1','eebadge_s3')) {
    $out = Join-Path $logRoot "$board-build.stdout.log"
    $err = Join-Path $logRoot "$board-build.stderr.log"
    $proc = Start-Process $powerShell -WindowStyle Hidden -Wait -PassThru `
        -WorkingDirectory $esp32Root `
        -ArgumentList @('-NoProfile','-ExecutionPolicy','Bypass',
            '-File','tools/build.ps1','-Board',$board,'-Clean') `
        -RedirectStandardOutput $out -RedirectStandardError $err
    if ($proc.ExitCode -ne 0) { throw "$board build failed: $($proc.ExitCode)" }
}
. (Join-Path $esp32Root 'tools/common.ps1')
$projectRoot = Get-EEBadgeProjectRoot
$finalHead = Get-EEBadgeGitCommit -ProjectRoot $projectRoot
$finalDigest = Get-EEBadgeSourceDigest -ProjectRoot $projectRoot
$appSlotBytes = [int64](8 * 1024 * 1024)
$expect = @{
    eebadge_v1 = @{ Flash='16MB'; Touch='BOARD_HAS_TOUCH_CST820\s+1';
        Qspi='BOARD_LCD_QSPI_FREQ_HZ\s+\(80 \* 1000 \* 1000\)';
        Header='components/bsp_eebadge/boards/eebadge_v1/board.h' }
    eebadge_s3 = @{ Flash='32MB'; Touch='BOARD_HAS_TOUCH_CST9217\s+1';
        Qspi='BOARD_LCD_QSPI_FREQ_HZ\s+\(40 \* 1000 \* 1000\)';
        Header='components/bsp_eebadge/boards/eebadge_s3/board.h' }
}
$manifestEvidence = foreach ($board in @('eebadge_v1','eebadge_s3')) {
    $profile = Get-EEBadgeBoardProfile -ProjectRoot $projectRoot -Board $board
    $manifest = Get-ValidatedEEBadgeBuildManifest `
        -ManifestPath $profile.ManifestPath `
        -ExpectedProjectRoot $projectRoot `
        -ExpectedBuildRoot $profile.BuildRoot `
        -ExpectedGitCommit $finalHead `
        -ExpectedSourceDigest $finalDigest
    if (@($manifest.artifacts).Count -ne 7) { throw "$board artifact count" }
    $app = @($manifest.artifacts | Where-Object {
        (Split-Path -Leaf ([string]$_.path)) -ceq 'eebadge.bin' })
    $flasherRecord = @($manifest.artifacts | Where-Object {
        (Split-Path -Leaf ([string]$_.path)) -ceq 'flasher_args.json' })
    if ($app.Count -ne 1 -or $flasherRecord.Count -ne 1) { throw "$board manifest identity" }
    $headroom = $appSlotBytes - [int64]$app[0].size
    if ($headroom -lt 0) { throw "$board exceeds 8 MiB slot" }
    $flasher = [IO.File]::ReadAllText([string]$flasherRecord[0].path) | ConvertFrom-Json
    if ([string]$flasher.flash_settings.flash_size -cne $expect[$board].Flash) {
        throw "$board flash-size mismatch"
    }
    $header = [IO.File]::ReadAllText((Join-Path $projectRoot $expect[$board].Header))
    if ($header -notmatch $expect[$board].Touch -or $header -notmatch $expect[$board].Qspi) {
        throw "$board touch/LCD-QSPI mismatch"
    }
    [pscustomobject]@{ Board=$board; Head=$finalHead; SourceDigest=$finalDigest;
        Manifest=$profile.ManifestPath; Artifacts=7; AppBytes=[int64]$app[0].size;
        HeadroomBytes=$headroom; AppSha256=[string]$app[0].sha256 }
}
$manifestEvidence | Format-List
```

Do not use `flasher_args.json.flash_freq` as the LCD-QSPI proof; both esptool profiles currently use 80m. The QSPI80/QSPI40 evidence is the board header macro checked above.

- [ ] **Step 3: Run final integrity checks**

```powershell
git diff --check
if ($LASTEXITCODE -ne 0) { throw 'git diff --check failed' }
if (git ls-files -u) { throw 'Unmerged paths remain' }
$markers = rg -n '^(<<<<<<<|=======|>>>>>>>)' esp32 docs
if ($LASTEXITCODE -eq 0) { throw $markers }
git status --short
```

Expected: only `.superpowers/sdd/progress.md` is unrelated/unstaged; no retired token, conflict marker, manifest mismatch, or unexplained tracked change.

- [ ] **Step 4: Identify COM4 read-only, flash only matching V1, verify exact offsets, and capture boot hidden**

Create and launch this one hidden hardware script only after the user/fixture record confirms the connected 16 MB unit is V1/CST820. The script performs read-only PnP/chip/flash probes first, revalidates V1 provenance, flashes only V1 with no erase/NVS/storage argument, verifies exactly three offsets, then captures 25 seconds:

```powershell
$hardwareScript = Join-Path $logRoot 'v1-com4-hardware.ps1'
$bootLog = Join-Path $logRoot 'v1-boot-25s.log'
$hardwareSource = @'
param([string]$Repo,[string]$Port,[string]$BootLog,[switch]$PhysicalV1Confirmed)
Set-StrictMode -Version Latest; $ErrorActionPreference='Stop'
if (-not $PhysicalV1Confirmed) { throw 'Physical V1/CST820 confirmation required' }
$esp32Root = Join-Path $Repo 'esp32'
. (Join-Path $esp32Root 'tools/common.ps1')
$pnp = @(Get-PnpDevice -PresentOnly -Class Ports | Where-Object {
    [string]$_.FriendlyName -match "\($([regex]::Escape($Port))\)" })
if ($pnp.Count -ne 1) { throw "Expected exactly one present $Port" }
$device = Resolve-EEBadgeSerialPort -RequestedPort $Port `
    -Candidates @(Get-EEBadgeSerialCandidates)
if ($device.Port -cne $Port) { throw "Resolved wrong port: $($device.Port)" }
$root = Get-EEBadgeProjectRoot
$lock = Read-EEBadgeEnvironmentLock -ProjectRoot $root
$layout = Get-EEBadgeEnvironmentLayout -ProjectRoot $root
Assert-EEBadgeIdfCheckout -Lock $lock -Layout $layout
Enter-EEBadgeIdfEnvironment -ProjectRoot $root -Lock $lock -Layout $layout
$python = (Get-Command python.exe -ErrorAction Stop).Source
$chip = (& $python -m esptool --chip esp32s3 --port $Port chip_id 2>&1 | Out-String)
if ($LASTEXITCODE -ne 0 -or $chip -notmatch 'ESP32-S3') { throw "chip_id: $chip" }
$flash = (& $python -m esptool --chip esp32s3 --port $Port flash_id 2>&1 | Out-String)
if ($LASTEXITCODE -ne 0 -or $flash -notmatch '(?i)(16\s*MB|128\s*Mbit)') {
    throw "flash_id: $flash"
}
$profile = Get-EEBadgeBoardProfile -ProjectRoot $root -Board eebadge_v1
$head = Get-EEBadgeGitCommit -ProjectRoot $root
$digest = Get-EEBadgeSourceDigest -ProjectRoot $root
$manifest = Get-ValidatedEEBadgeBuildManifest `
    -ManifestPath $profile.ManifestPath -ExpectedProjectRoot $root `
    -ExpectedBuildRoot $profile.BuildRoot -ExpectedGitCommit $head `
    -ExpectedSourceDigest $digest
if (@($manifest.artifacts).Count -ne 7) { throw 'V1 manifest artifact count' }
& (Join-Path $esp32Root 'tools/flash.ps1') `
    -Board eebadge_v1 -Port $Port -Baud 460800
if ($LASTEXITCODE -ne 0) { throw 'V1 flash failed' }
$bootloader = Join-Path $profile.BuildRoot 'bootloader/bootloader.bin'
$partitions = Join-Path $profile.BuildRoot 'partition_table/partition-table.bin'
$application = Join-Path $profile.BuildRoot 'eebadge.bin'
& $python -m esptool --chip esp32s3 --port $Port verify_flash `
    0x0 $bootloader 0x8000 $partitions 0x10000 $application
if ($LASTEXITCODE -ne 0) { throw 'verify_flash failed' }
$serial = & (Join-Path $esp32Root 'tools/serial_capture.ps1') `
    -Port $Port -Seconds 25 -Baud 115200 2>&1
$serial | Set-Content -LiteralPath $BootLog -Encoding UTF8
if ($LASTEXITCODE -ne 0) { throw 'serial capture failed' }
$fatal = @(Select-String -LiteralPath $BootLog -Pattern (
    "(?i)(Guru Meditation Error|panic'ed|assert failed|abort\(\)|Backtrace:|" +
    "EEBADGE_WALLPAPER_COMPOSE|wallpaper.*(?:cache|source).*(?:failed|error))"))
if ($fatal.Count) { throw ($fatal | Out-String) }
$boots = @(Select-String -LiteralPath $BootLog -Pattern '^ESP-ROM:')
if ($boots.Count -gt 1) { throw "reset loop: $($boots.Count) ROM boots" }
Write-Output 'EEBADGE_COM4_V1_PROBE_FLASH_VERIFY_BOOT_OK offsets=0x0,0x8000,0x10000'
'@
[IO.File]::WriteAllText($hardwareScript,$hardwareSource,[Text.UTF8Encoding]::new($false))
$hardwareOut = Join-Path $logRoot 'v1-hardware.stdout.log'
$hardwareErr = Join-Path $logRoot 'v1-hardware.stderr.log'
$hardwareProc = Start-Process $powerShell -WindowStyle Hidden -Wait -PassThru `
    -WorkingDirectory $repo `
    -ArgumentList @('-NoProfile','-ExecutionPolicy','Bypass','-File',$hardwareScript,
        '-Repo',$repo,'-Port','COM4','-BootLog',$bootLog,'-PhysicalV1Confirmed') `
    -RedirectStandardOutput $hardwareOut -RedirectStandardError $hardwareErr
if ($hardwareProc.ExitCode -ne 0) { throw "V1 hardware step failed: $($hardwareProc.ExitCode)" }
```

There is no Launcher-ready serial sentinel. The automated boot result proves only no fatal/reset/compositor/cache-source signature; the report records Launcher-visible boot as `NEEDS_USER_ACTION` until the user confirms the screen. Never pass S3 artifacts to this script.

- [ ] **Step 5: Run physical rapid-swipe traces and parse direct evidence**

Perform at least:

1. 20 rapid same-direction swipes, including contact 2 before settle 1 ends.
2. 20 rapid alternating NEXT/PREV swipes with the same overlap.
3. Top Settings and non-top delete preemption during queued/projection/presentation phases.
4. Back/re-entry and continued navigation from Task's committed item.
5. If practical, hold worker progress and perform 34 releases for overflow; otherwise record hardware overflow `NOT RUN` while host overflow remains PASS.

Capture same/alternating logs and run this hidden parser block. Overflow parsing occurs only when a real log exists; otherwise it is explicitly NOT RUN and no undefined path is parsed:

Before each `Invoke-HiddenPhysicalCapture`, tell the user which physical profile is next and start its 60-second hidden capture only after the user says ready; the command never opens a foreground terminal.

```powershell
$traceParser = Join-Path $repo 'esp32/tools/parse_navigation_trace.py'
$sameLog = Join-Path $logRoot 'navigation-same-20.log'
$alternatingLog = Join-Path $logRoot 'navigation-alternating-20.log'
$overflowLog = Join-Path $logRoot 'navigation-overflow-34.log'
$parserPython = (Get-Command python.exe -ErrorAction Stop).Source
function Invoke-HiddenPhysicalCapture([string]$Output,[string]$Name) {
    $err=Join-Path $logRoot "$Name-capture.stderr.log"
    $proc=Start-Process $powerShell -WindowStyle Hidden -PassThru `
        -WorkingDirectory $esp32Root `
        -ArgumentList @('-NoProfile','-ExecutionPolicy','Bypass','-File',
            'tools/serial_capture.ps1','-Port','COM4','-Seconds','60','-Baud','115200') `
        -RedirectStandardOutput $Output -RedirectStandardError $err
    Write-Output "EEBADGE_PHYSICAL_ACTION_REQUIRED profile=$Name window_seconds=60"
    Wait-Process -Id $proc.Id
    $proc.Refresh()
    if ($proc.ExitCode -ne 0) { throw "$Name capture failed: $($proc.ExitCode)" }
}
Invoke-HiddenPhysicalCapture $sameLog 'same-20'
Invoke-HiddenPhysicalCapture $alternatingLog 'alternating-20'
function Invoke-HiddenTraceParser([string]$InputPath,[int]$Qualified,
    [int]$Applied,[int]$Rejected,[string]$Name) {
    if (-not (Test-Path -LiteralPath $InputPath -PathType Leaf)) {
        throw "Required trace missing: $InputPath"
    }
    $out=Join-Path $logRoot "$Name-parser.stdout.log"
    $err=Join-Path $logRoot "$Name-parser.stderr.log"
    $proc=Start-Process $parserPython -WindowStyle Hidden -Wait -PassThru `
        -WorkingDirectory $repo `
        -ArgumentList @($traceParser,'--input',$InputPath,'--qualified',"$Qualified",
            '--applied',"$Applied",'--rejected',"$Rejected") `
        -RedirectStandardOutput $out -RedirectStandardError $err
    if ($proc.ExitCode -ne 0) { throw "$Name trace failed: $($proc.ExitCode)" }
}
Invoke-HiddenTraceParser $sameLog 20 20 0 'same-20'
Invoke-HiddenTraceParser $alternatingLog 20 20 0 'alternating-20'
if (Test-Path -LiteralPath $overflowLog -PathType Leaf) {
    Invoke-HiddenTraceParser $overflowLog 34 33 1 'overflow-34'
    'EEBADGE_PHYSICAL_OVERFLOW_PASS'
} else {
    'EEBADGE_PHYSICAL_OVERFLOW_NOT_RUN reason=no_worker-hold_trace host_model_required_pass=1'
}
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
