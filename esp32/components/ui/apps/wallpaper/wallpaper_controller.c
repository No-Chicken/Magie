#include "wallpaper_controller.h"
#include "ui_metrics.h"

#include <assert.h>
#include <inttypes.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "eebadge/events/wallpaper_navigation.h"
#include "lv_lib_pm.h"
#include "wallpaper_app.h"
#include "wallpaper_navigation_session_closer.h"
#include "wallpaper_view.h"

#define WALLPAPER_CATALOG_RETRY_DELAY_MS 20U
#define WALLPAPER_CATALOG_MAX_ATTEMPTS 3U
#define WALLPAPER_MODAL_SETTLEMENT_RETRY_DELAY_MS 20U
#define WALLPAPER_MODAL_SETTLEMENT_MAX_ATTEMPTS 3U
#define WALLPAPER_NAVIGATION_POST_RETRY_MS 20U
#define WALLPAPER_NAVIGATION_POST_MAX_ATTEMPTS 3U
#define WALLPAPER_NAVIGATION_ADMISSION_MS 500U
#define WALLPAPER_NAVIGATION_STATUS_RETRY_MS 20U
#define WALLPAPER_NAVIGATION_STATUS_MAX_ATTEMPTS 3U
#define WALLPAPER_NAVIGATION_STATUS_DEADLINE_MS 500U
#define WALLPAPER_NAVIGATION_QUEUE_DEADLINE_MS 10000U
#define WALLPAPER_NAVIGATION_PRESENTATION_DEADLINE_MS 500U

#ifndef EEBADGE_NAVIGATION_TRACE
#define EEBADGE_NAVIGATION_TRACE 0
#endif

_Static_assert(
    sizeof(wallpaper_navigation_intent_t) == 48U,
    "wallpaper navigation intent must remain a frozen value record");
_Static_assert(
    sizeof(((wallpaper_controller_navigation_snapshot_t *)0)->fifo) == 1536U,
    "wallpaper navigation FIFO must remain 32 by 48 bytes");

typedef struct {
    uint64_t session_epoch;
    uint64_t admitted_ms;
    uint32_t gesture_id;
    uint32_t predecessor_gesture_id;
    uint32_t selection_generation;
    uint32_t catalog_revision;
    uint32_t anchor_item_id;
    uint32_t presentation_generation;
    uint32_t release_tick_ms;
    uint16_t anchor_visible_index;
    uint8_t flags;
    uint8_t reserved;
} wallpaper_navigation_fifo_entry_t;

_Static_assert(
    sizeof(wallpaper_navigation_fifo_entry_t) == 48U,
    "private wallpaper navigation FIFO entry must remain 48 bytes");

typedef enum {
    WALLPAPER_NAV_TIMER_NONE = 0,
    WALLPAPER_NAV_TIMER_POST_RETRY,
    WALLPAPER_NAV_TIMER_ADMISSION,
    WALLPAPER_NAV_TIMER_STATUS_RETRY,
    WALLPAPER_NAV_TIMER_STATUS_DEADLINE,
    WALLPAPER_NAV_TIMER_PRESENTATION,
} wallpaper_navigation_timer_kind_t;

typedef struct {
    wallpaper_navigation_active_head_t active;
    app_ui_wallpaper_navigation_command_t active_commit_payload;
    bool active_commit_payload_valid;
    bool active_presentation_started;
    wallpaper_navigation_fifo_entry_t fifo[WALLPAPER_NAVIGATION_QUEUE_CAPACITY];
    uint8_t fifo_head;
    uint8_t fifo_tail;
    uint8_t fifo_count;
    wallpaper_navigation_visit_mode_t visit_mode;
    uint64_t session_epoch;
    uint64_t next_session_epoch;
    uint64_t next_timer_identity;
    uint64_t last_now_ms;
    uint64_t timer_identity;
    uint64_t timer_due_ms;
    wallpaper_navigation_timer_kind_t timer_kind;
    uint32_t command_sequence;
    uint32_t next_query_nonce;
    uint32_t anchor_item_id;
    uint32_t anchor_catalog_revision;
    uint32_t selection_generation;
    uint32_t selection_lineage_generation;
    uint16_t anchor_visible_index;
    uint32_t local_anchor_item_id;
    uint32_t local_anchor_catalog_revision;
    uint16_t local_anchor_visible_index;
    bool local_anchor_resolved;
    wallpaper_navigation_active_head_t unresolved_active;
    app_ui_wallpaper_navigation_command_t unresolved_payload;
    bool unresolved_valid;
    bool input_enabled;
    bool suppress_drain;
    bool release_trace_in_progress;
    bool active_submit_traced;
    uint32_t qualified;
    uint32_t submitted;
    uint32_t queued;
    uint32_t rejected;
    uint32_t task_applied;
    uint32_t task_rejected;
    uint32_t task_degraded;
    uint32_t presented;
    uint32_t traced_receipt_request;
    uint32_t traced_receipt_digest;
    uint32_t traced_projection_generation;
    uint32_t last_gesture_id;
    uint8_t last_release_result;
    uint8_t traced_receipt_result;
    uint8_t traced_projection_status;
} wallpaper_navigation_controller_private_t;

_Static_assert(
    sizeof(((wallpaper_navigation_controller_private_t *)0)->fifo) == 1536U,
    "Controller-owned wallpaper navigation FIFO must total exactly 1536 bytes");

typedef struct {
    wallpaper_navigation_controller_private_t navigation;
} wallpaper_controller_state_t;

static wallpaper_controller_state_t s_controller;

typedef enum {
    WALLPAPER_MODAL_SETTLEMENT_NONE = 0,
    WALLPAPER_MODAL_SETTLEMENT_DELETE_CLOSE,
} wallpaper_modal_settlement_kind_t;

static lv_obj_t *s_face;
#define s_runtime (*wallpaper_runtime_shared())
/* The runtime owns accepted business state, cache, preview player,
   and frame tokens for the active Wallpaper visit. */
static app_ui_wallpaper_state_t s_state;
static app_ui_msg_t s_deferred_state;
static uint32_t s_state_sequence;
static uint32_t s_session_sequence_floor;
static bool s_rendered;
static bool s_exit_dispatched;
static bool s_deferred_state_valid;
static bool s_session_active;
static bool s_state_seen;
static bool s_reentry_requires_newer;
static bool s_session_sequence_floor_valid;
static bool s_radio_requested;
static bool s_settings_obscured;
static lv_timer_t *s_catalog_retry_timer;
static uintptr_t s_catalog_retry_identity_counter;
static uintptr_t s_catalog_retry_identity;
static uint64_t s_catalog_retry_visit_token;
static uint64_t s_visit_token;
static uint8_t s_catalog_attempts;
static uint64_t s_owned_visit_token;
static lv_timer_t *s_modal_settlement_retry_timer;
static uintptr_t s_modal_settlement_retry_identity_counter;
static uintptr_t s_modal_settlement_retry_identity;
static uint64_t s_modal_settlement_retry_visit_token;
static wallpaper_modal_settlement_kind_t
    s_modal_settlement_retry_kind;
static uint8_t s_modal_settlement_attempts;
static bool s_modal_delete_close_pending;
static bool s_modal_delete_close_posted;
static uint32_t s_modal_delete_close_item_id;
static uint32_t s_modal_delete_close_started_sequence;
static bool s_modal_preemption_aborted;
static wallpaper_controller_modal_abort_cb_t
    s_modal_preemption_abort_callback;
static void *s_modal_preemption_abort_context;
static uint32_t s_stale_destroy_callbacks;
static bool s_visit_built;
static bool s_visit_active;
static bool s_visit_owned;
static bool s_destroy_callback_due;
static bool s_catalog_posted;
static bool s_catalog_unavailable;

static void render(void);
static void apply_state_message(const app_ui_msg_t *message);
static void preview_stop(void);
static void catalog_retry_timer_cb(lv_timer_t *timer);
static void modal_settlement_retry_timer_cb(lv_timer_t *timer);
static void show_catalog_unavailable(void);
static void show_wallpaper_unavailable(lv_obj_t *face);
static void teardown_owned_visit(
    uint64_t visit_token, bool terminal_commands);
static bool post_command(
    app_ui_command_type_t type, uint32_t item_id);
static bool rebind_active_for(
    const app_ui_wallpaper_state_t *state);
static void reset_modal_preemption(bool notify_abort);
static void advance_modal_preemption(void);

typedef enum {
    NAV_EVENT_RESOLVABLE = 0,
    NAV_EVENT_POST_OK,
    NAV_EVENT_POST_NO_MEM,
    NAV_EVENT_POST_INVALID,
    NAV_EVENT_RECEIPT_ACCEPTED,
    NAV_EVENT_RECEIPT_APPLIED,
    NAV_EVENT_RECEIPT_REJECTED,
    NAV_EVENT_RECEIPT_DEGRADED,
    NAV_EVENT_ADMISSION_DEADLINE,
    NAV_EVENT_TASK_REPLACED,
    NAV_EVENT_PRESENTATION_TERMINAL,
    NAV_EVENT_PRESENTATION_DEADLINE,
    NAV_EVENT_QUERY_MATCH,
    NAV_EVENT_QUERY_NOT_HANDLED,
    NAV_EVENT_QUERY_CONFLICT,
    NAV_EVENT_QUERY_SESSION_MISMATCH,
    NAV_EVENT_STATUS_EXHAUSTED,
    NAV_EVENT_STATUS_DEADLINE,
} navigation_event_t;

static void consider_fifo(uint64_t now_ms);
static void begin_posting_from_fifo(uint64_t now_ms);
static void begin_admission(uint64_t due_ms);
static void arm_post_retry(uint64_t due_ms);
static void reject_unposted_head_and_descendants(uint64_t now_ms);
static void enter_projection(void);
static void enter_or_finish_presentation(
    const app_ui_wallpaper_navigation_state_t *state, uint64_t now_ms);
static void rebase_and_reject_descendants(
    const app_ui_wallpaper_navigation_state_t *state, uint64_t now_ms);
static void begin_status_uncertainty(uint64_t now_ms);
static void finish_presented_head_and_consider_fifo(uint64_t now_ms);
static void cancel_generation_center_cover_and_finish_timeout(
    uint64_t now_ms);
static void replay_canonical_receipt_once(
    const app_ui_wallpaper_navigation_state_t *state, uint64_t now_ms);
static void reject_proven_uncommitted_and_clear(uint64_t now_ms);
static void store_unresolved_clear_and_fence_visit(uint64_t now_ms);
static void navigation_transition(
    navigation_event_t event,
    const app_ui_wallpaper_navigation_state_t *state,
    uint64_t now_ms);

static bool navigation_next_u32(uint32_t *counter, uint32_t *value)
{
    if (counter == NULL || value == NULL || *counter == UINT32_MAX) {
        return false;
    }
    *value = ++*counter;
    return *value != 0U;
}

static bool navigation_next_u64(uint64_t *counter, uint64_t *value)
{
    if (counter == NULL || value == NULL || *counter == UINT64_MAX) {
        return false;
    }
    *value = ++*counter;
    return *value != 0U;
}

static uint64_t navigation_clock_observe(uint64_t observed_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    if (observed_ms > n->last_now_ms) {
        n->last_now_ms = observed_ms;
    }
    return n->last_now_ms;
}

static const char *navigation_reason_name(uint8_t value)
{
    switch (value) {
        case APP_UI_WALLPAPER_NAV_REASON_NONE:
            return "none";
        case APP_UI_WALLPAPER_NAV_REASON_INVALID_COMMAND:
            return "invalid_command";
        case APP_UI_WALLPAPER_NAV_REASON_SESSION_MISMATCH:
            return "session_mismatch";
        case APP_UI_WALLPAPER_NAV_REASON_SEQUENCE_CONFLICT:
            return "sequence_conflict";
        case APP_UI_WALLPAPER_NAV_REASON_STALE_SOURCE:
            return "stale_source";
        case APP_UI_WALLPAPER_NAV_REASON_BUSY:
            return "busy";
        case APP_UI_WALLPAPER_NAV_REASON_DELETE_BUSY:
            return "delete_busy";
        case APP_UI_WALLPAPER_NAV_REASON_WORKER_TIMEOUT:
            return "worker_timeout";
        case APP_UI_WALLPAPER_NAV_REASON_TARGET_REPLACED:
            return "target_replaced";
        case APP_UI_WALLPAPER_NAV_REASON_FACTORY_RESET:
            return "factory_reset";
        default:
            return "invalid";
    }
}

static const char *navigation_release_name(
    wallpaper_navigation_release_result_t value)
{
    switch (value) {
        case WALLPAPER_NAV_RELEASE_SUBMITTED_READY:
            return "submitted_ready";
        case WALLPAPER_NAV_RELEASE_QUEUED_READY:
            return "queued_ready";
        case WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED:
            return "queued_deferred";
        case WALLPAPER_NAV_RELEASE_REJECTED_FULL:
            return "rejected_full";
        case WALLPAPER_NAV_RELEASE_REJECTED_BLOCKED:
            return "rejected_blocked";
        case WALLPAPER_NAV_RELEASE_REJECTED_STALE:
            return "rejected_stale";
        default:
            return "rejected_invalid";
    }
}

static const char *navigation_task_name(uint8_t value)
{
    switch (value) {
        case APP_UI_WALLPAPER_NAV_ACCEPTED:
            return "accepted";
        case APP_UI_WALLPAPER_NAV_APPLIED:
            return "applied";
        case APP_UI_WALLPAPER_NAV_REJECTED:
            return "rejected";
        case APP_UI_WALLPAPER_NAV_DEGRADED:
            return "degraded";
        default:
            return "none";
    }
}

static const char *navigation_projection_name(uint8_t value)
{
    switch (value) {
        case APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT:
            return "in_flight";
        case APP_UI_WALLPAPER_PROJECTION_READY:
            return "ready";
        case APP_UI_WALLPAPER_PROJECTION_DEGRADED:
            return "degraded";
        default:
            return "none";
    }
}

static const char *navigation_present_name(uint8_t value)
{
    switch (value) {
        case WALLPAPER_NAV_PRESENTATION_COMPLETED:
            return "completed";
        case WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED:
            return "interrupted_promoted";
        case WALLPAPER_NAV_PRESENTATION_ALLOCATION_FAILED:
            return "allocation_failed";
        case WALLPAPER_NAV_PRESENTATION_PREEMPTED:
            return "preempted";
        case WALLPAPER_NAV_PRESENTATION_TIMEOUT_RECOVERED:
            return "timeout_recovered";
        default:
            return "allocation_failed";
    }
}

static void navigation_trace_gesture(
    uint64_t session,
    uint32_t gesture,
    int8_t direction,
    wallpaper_navigation_release_result_t outcome)
{
#if EEBADGE_NAVIGATION_TRACE
    ESP_LOGI(
        "wallpaper_nav",
        "EEBADGE_NAV_GESTURE session=%" PRIu64
        " gesture=%" PRIu32 " dir=%d outcome=%s",
        session,
        gesture,
        (int)direction,
        navigation_release_name(outcome));
#else
    (void)session;
    (void)gesture;
    (void)direction;
    (void)outcome;
#endif
}

static void navigation_trace_submit(
    const wallpaper_navigation_active_head_t *active)
{
#if EEBADGE_NAVIGATION_TRACE
    ESP_LOGI(
        "wallpaper_nav",
        "EEBADGE_NAV_SUBMIT session=%" PRIu64
        " gesture=%" PRIu32 " request=%" PRIu32 " digest=%08" PRIx32,
        active->intent.session_epoch,
        active->intent.gesture_id,
        active->request_sequence,
        active->payload_digest);
#else
    (void)active;
#endif
}

static void navigation_trace_task(
    const app_ui_wallpaper_navigation_state_t *state)
{
#if EEBADGE_NAVIGATION_TRACE
    ESP_LOGI(
        "wallpaper_nav",
        "EEBADGE_NAV_TASK session=%" PRIu64
        " request=%" PRIu32 " digest=%08" PRIx32
        " result=%s reason=%s",
        state->receipt.session_epoch,
        state->receipt.request_sequence,
        state->receipt.payload_digest,
        navigation_task_name(state->receipt.result),
        navigation_reason_name(state->receipt.reason));
#else
    (void)state;
#endif
}

static void navigation_trace_projection(
    uint64_t session,
    const app_ui_wallpaper_projection_state_t *projection)
{
#if EEBADGE_NAVIGATION_TRACE
    ESP_LOGI(
        "wallpaper_nav",
        "EEBADGE_NAV_PROJECTION session=%" PRIu64
        " generation=%" PRIu32
        " navigation_request=%" PRIu32 " worker_request=%" PRIu32
        " status=%s reason=%s",
        session,
        projection->generation,
        projection->navigation_request_sequence,
        projection->worker_request_sequence,
        navigation_projection_name(projection->status),
        navigation_reason_name(projection->reason));
#else
    (void)session;
    (void)projection;
#endif
}

static void navigation_trace_present(
    const wallpaper_navigation_active_head_t *active)
{
#if EEBADGE_NAVIGATION_TRACE
    ESP_LOGI(
        "wallpaper_nav",
        "EEBADGE_NAV_PRESENT session=%" PRIu64
        " gesture=%" PRIu32 " request=%" PRIu32 " result=%s",
        active->intent.session_epoch,
        active->intent.gesture_id,
        active->request_sequence,
        navigation_present_name(active->presentation_result));
#else
    (void)active;
#endif
}

static void navigation_trace_summary(void)
{
#if EEBADGE_NAVIGATION_TRACE
    const wallpaper_navigation_controller_private_t *n =
        &s_controller.navigation;
    if (n->release_trace_in_progress) {
        return;
    }
    const uint32_t pending =
        (n->active.phase == WALLPAPER_NAV_HEAD_IDLE ? 0U : 1U) +
        n->fifo_count;
    ESP_LOGI(
        "wallpaper_nav",
        "EEBADGE_NAV_SUMMARY qualified=%" PRIu32
        " submitted=%" PRIu32 " queued=%" PRIu32 " rejected=%" PRIu32
        " task_applied=%" PRIu32 " task_rejected=%" PRIu32
        " task_degraded=%" PRIu32 " presented=%" PRIu32
        " pending=%" PRIu32,
        n->qualified,
        n->submitted,
        n->queued,
        n->rejected,
        n->task_applied,
        n->task_rejected,
        n->task_degraded,
        n->presented,
        pending);
#endif
}

#define WALLPAPER_FIFO_DIRECTION_POSITIVE 0x01U
#define WALLPAPER_FIFO_PREVIEW_SHIFT 1U
#define WALLPAPER_FIFO_PREVIEW_MASK 0x06U
#define WALLPAPER_FIFO_PRESENT_SHIFT 3U
#define WALLPAPER_FIFO_PRESENT_MASK 0x38U
#define WALLPAPER_FIFO_TERMINAL 0x40U

static wallpaper_navigation_fifo_entry_t navigation_fifo_entry(
    const wallpaper_navigation_intent_t *intent, uint64_t admitted_ms)
{
    assert(intent != NULL);
    assert(intent->release_ms <= UINT32_MAX);
    return (wallpaper_navigation_fifo_entry_t){
        .session_epoch = intent->session_epoch,
        .admitted_ms = admitted_ms,
        .gesture_id = intent->gesture_id,
        .predecessor_gesture_id = intent->predecessor_gesture_id,
        .selection_generation = intent->selection_generation,
        .catalog_revision = intent->catalog_revision,
        .anchor_item_id = intent->anchor_item_id,
        .presentation_generation = intent->presentation_generation,
        .release_tick_ms = (uint32_t)intent->release_ms,
        .anchor_visible_index = intent->anchor_visible_index,
        .flags = (uint8_t)(
            (intent->direction > 0 ? WALLPAPER_FIFO_DIRECTION_POSITIVE : 0U) |
            (((uint8_t)intent->preview_result << WALLPAPER_FIFO_PREVIEW_SHIFT) &
             WALLPAPER_FIFO_PREVIEW_MASK) |
            (((uint8_t)intent->presentation_result << WALLPAPER_FIFO_PRESENT_SHIFT) &
             WALLPAPER_FIFO_PRESENT_MASK) |
            (intent->presentation_terminal_seen ? WALLPAPER_FIFO_TERMINAL : 0U)),
    };
}

static wallpaper_navigation_intent_t navigation_fifo_intent(
    const wallpaper_navigation_fifo_entry_t *entry)
{
    assert(entry != NULL);
    return (wallpaper_navigation_intent_t){
        .session_epoch = entry->session_epoch,
        .release_ms = entry->release_tick_ms,
        .gesture_id = entry->gesture_id,
        .predecessor_gesture_id = entry->predecessor_gesture_id,
        .selection_generation = entry->selection_generation,
        .catalog_revision = entry->catalog_revision,
        .anchor_item_id = entry->anchor_item_id,
        .anchor_visible_index = entry->anchor_visible_index,
        .direction = (entry->flags & WALLPAPER_FIFO_DIRECTION_POSITIVE) ? 1 : -1,
        .preview_result = (uint8_t)(
            (entry->flags & WALLPAPER_FIFO_PREVIEW_MASK) >>
            WALLPAPER_FIFO_PREVIEW_SHIFT),
        .presentation_generation = entry->presentation_generation,
        .presentation_result = (uint8_t)(
            (entry->flags & WALLPAPER_FIFO_PRESENT_MASK) >>
            WALLPAPER_FIFO_PRESENT_SHIFT),
        .presentation_terminal_seen =
            (entry->flags & WALLPAPER_FIFO_TERMINAL) ? 1U : 0U,
    };
}

static void navigation_fifo_set_terminal(
    wallpaper_navigation_fifo_entry_t *entry,
    wallpaper_navigation_presentation_result_t result)
{
    assert(entry != NULL);
    entry->flags = (uint8_t)(
        (entry->flags & (uint8_t)~WALLPAPER_FIFO_PRESENT_MASK) |
        (((uint8_t)result << WALLPAPER_FIFO_PRESENT_SHIFT) &
         WALLPAPER_FIFO_PRESENT_MASK) |
        WALLPAPER_FIFO_TERMINAL);
}

static uint32_t navigation_predecessor_gesture(void)
{
    const wallpaper_navigation_controller_private_t *n =
        &s_controller.navigation;
    if (n->fifo_count != 0U) {
        const uint8_t tail = (uint8_t)(
            (n->fifo_tail + WALLPAPER_NAVIGATION_QUEUE_CAPACITY - 1U) %
            WALLPAPER_NAVIGATION_QUEUE_CAPACITY);
        return n->fifo[tail].gesture_id;
    }
    return n->active.phase == WALLPAPER_NAV_HEAD_IDLE
        ? 0U
        : n->active.intent.gesture_id;
}

static bool navigation_contains_gesture(uint32_t gesture_id)
{
    const wallpaper_navigation_controller_private_t *n =
        &s_controller.navigation;
    if (
        n->active.phase != WALLPAPER_NAV_HEAD_IDLE &&
        n->active.intent.gesture_id == gesture_id) {
        return true;
    }
    for (uint8_t index = 0U; index < n->fifo_count; ++index) {
        if (
            n->fifo[(n->fifo_head + index) %
                    WALLPAPER_NAVIGATION_QUEUE_CAPACITY]
                    .gesture_id == gesture_id) {
            return true;
        }
    }
    return false;
}

static void navigation_reset_local_anchor(void)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    n->local_anchor_item_id = n->anchor_item_id;
    n->local_anchor_visible_index = n->anchor_visible_index;
    n->local_anchor_catalog_revision = n->anchor_catalog_revision;
    n->local_anchor_resolved = true;
}

static bool navigation_input_may_enable(void)
{
    const wallpaper_navigation_controller_private_t *n =
        &s_controller.navigation;
    const bool visually_preempted_active =
        n->active.phase != WALLPAPER_NAV_HEAD_IDLE &&
        n->active.presentation_terminal_seen &&
        n->active.presentation_result == WALLPAPER_NAV_PRESENTATION_PREEMPTED;
    return n->visit_mode == WALLPAPER_NAVIGATION_VISIT_READY &&
           s_state.navigation.active_session_epoch == n->session_epoch &&
           !s_settings_obscured && !rebind_active_for(&s_state) &&
           !visually_preempted_active;
}

static bool navigation_promoted_visual_is_pending(void)
{
    const wallpaper_navigation_active_head_t *active =
        &s_controller.navigation.active;
    return active->phase != WALLPAPER_NAV_HEAD_IDLE &&
           active->presentation_terminal_seen &&
           (active->presentation_result ==
                WALLPAPER_NAV_PRESENTATION_COMPLETED ||
            active->presentation_result ==
                WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED);
}

static void navigation_cancel_visual_to_authoritative_cover(
    wallpaper_navigation_preempt_reason_t reason)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    const bool previous_suppression = n->suppress_drain;
    n->suppress_drain = true;
    (void)wallpaper_view_cancel_navigation_presentation(reason);
    wallpaper_view_cancel_input();
    n->suppress_drain = previous_suppression;
}

static wallpaper_navigation_preview_result_t navigation_preview(
    uint32_t gesture_id,
    int8_t direction,
    wallpaper_navigation_preview_t *preview,
    void *context)
{
    (void)context;
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    if (preview == NULL) {
        return WALLPAPER_NAV_PREVIEW_REJECTED;
    }
    memset(preview, 0, sizeof(*preview));
    preview->result = WALLPAPER_NAV_PREVIEW_REJECTED;
    if (gesture_id == 0U || (direction != -1 && direction != 1) ||
        !n->input_enabled ||
        n->visit_mode != WALLPAPER_NAVIGATION_VISIT_READY ||
        s_state.delete_state != APP_UI_WALLPAPER_DELETE_CLOSED ||
        s_state.hold_active) {
        return preview->result;
    }
    preview->session_epoch = n->session_epoch;
    preview->selection_generation = n->selection_lineage_generation;
    if (!n->local_anchor_resolved) {
        if (n->active.phase != WALLPAPER_NAV_HEAD_IDLE || n->fifo_count != 0U) {
            preview->result = WALLPAPER_NAV_PREVIEW_DEFERRED;
        }
        return preview->result;
    }
    const wallpaper_runtime_neighbor_result_t resolved =
        wallpaper_runtime_resolve_neighbor(
            &s_runtime,
            n->local_anchor_item_id,
            n->local_anchor_visible_index,
            direction,
            &preview->neighbor);
    if (resolved == WALLPAPER_RUNTIME_NEIGHBOR_READY) {
        preview->result = WALLPAPER_NAV_PREVIEW_READY;
    } else if (
        (n->active.phase != WALLPAPER_NAV_HEAD_IDLE || n->fifo_count != 0U) &&
        resolved != WALLPAPER_RUNTIME_NEIGHBOR_FAILED) {
        preview->result = WALLPAPER_NAV_PREVIEW_DEFERRED;
    }
    return preview->result;
}

static wallpaper_navigation_release_result_t navigation_release(
    uint32_t gesture_id,
    int8_t direction,
    const wallpaper_navigation_preview_t *preview,
    uint32_t presentation_generation,
    uint64_t release_ms,
    void *context)
{
    (void)context;
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    const uint64_t admitted_ms = navigation_clock_observe(
        (uint64_t)esp_timer_get_time() / 1000U);
    if (n->qualified != UINT32_MAX) {
        ++n->qualified;
    }
    n->last_gesture_id = gesture_id;
    wallpaper_navigation_release_result_t rejected =
        WALLPAPER_NAV_RELEASE_REJECTED_BLOCKED;
    if (preview == NULL || gesture_id == 0U ||
        presentation_generation == 0U ||
        (direction != -1 && direction != 1) ||
        preview->session_epoch != n->session_epoch || !n->input_enabled ||
        preview->selection_generation != n->selection_lineage_generation ||
        n->visit_mode != WALLPAPER_NAVIGATION_VISIT_READY ||
        s_state.delete_state != APP_UI_WALLPAPER_DELETE_CLOSED ||
        s_state.hold_active ||
        (preview->result != WALLPAPER_NAV_PREVIEW_READY &&
         preview->result != WALLPAPER_NAV_PREVIEW_DEFERRED)) {
        if (preview != NULL &&
            (preview->session_epoch != n->session_epoch ||
             preview->selection_generation !=
                 n->selection_lineage_generation)) {
            rejected = WALLPAPER_NAV_RELEASE_REJECTED_STALE;
        }
        goto reject;
    }
    if (n->fifo_count == WALLPAPER_NAVIGATION_QUEUE_CAPACITY) {
        rejected = WALLPAPER_NAV_RELEASE_REJECTED_FULL;
        goto reject;
    }
    wallpaper_navigation_intent_t intent = {
        .session_epoch = n->session_epoch,
        .release_ms = release_ms,
        .gesture_id = gesture_id,
        .predecessor_gesture_id = navigation_predecessor_gesture(),
        .selection_generation = preview->selection_generation,
        .catalog_revision = n->local_anchor_catalog_revision,
        .anchor_item_id = n->local_anchor_item_id,
        .anchor_visible_index = n->local_anchor_visible_index,
        .direction = direction,
        .preview_result = (uint8_t)preview->result,
        .presentation_generation = presentation_generation,
    };
    n->fifo[n->fifo_tail] = navigation_fifo_entry(&intent, admitted_ms);
    n->fifo_tail = (uint8_t)(
        (n->fifo_tail + 1U) % WALLPAPER_NAVIGATION_QUEUE_CAPACITY);
    ++n->fifo_count;
    if (preview->result == WALLPAPER_NAV_PREVIEW_DEFERRED) {
        n->local_anchor_resolved = false;
    } else if (preview->neighbor.item_id != 0U) {
        n->local_anchor_item_id = preview->neighbor.item_id;
        n->local_anchor_visible_index = preview->neighbor.visible_index;
        n->local_anchor_catalog_revision =
            preview->neighbor.catalog_revision;
        n->local_anchor_resolved = true;
    }
    const bool submits_now =
        n->active.phase == WALLPAPER_NAV_HEAD_IDLE && n->fifo_count == 1U;
    wallpaper_navigation_release_result_t accepted;
    if (submits_now) {
        accepted = WALLPAPER_NAV_RELEASE_SUBMITTED_READY;
    } else if (preview->result == WALLPAPER_NAV_PREVIEW_READY) {
        accepted = WALLPAPER_NAV_RELEASE_QUEUED_READY;
    } else {
        accepted = WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED;
    }
    n->release_trace_in_progress = true;
    consider_fifo(admitted_ms);
    n->release_trace_in_progress = false;
    if (submits_now && !navigation_contains_gesture(gesture_id)) {
        n->last_release_result = WALLPAPER_NAV_RELEASE_REJECTED_BLOCKED;
        navigation_trace_gesture(
            n->session_epoch,
            gesture_id,
            direction,
            WALLPAPER_NAV_RELEASE_REJECTED_BLOCKED);
        navigation_trace_summary();
        return WALLPAPER_NAV_RELEASE_REJECTED_BLOCKED;
    }
    if (accepted == WALLPAPER_NAV_RELEASE_SUBMITTED_READY) {
        if (n->submitted != UINT32_MAX) {
            ++n->submitted;
        }
    } else if (n->queued != UINT32_MAX) {
        ++n->queued;
    }
    n->last_release_result = (uint8_t)accepted;
    navigation_trace_gesture(n->session_epoch, gesture_id, direction, accepted);
    if (
        n->active.phase != WALLPAPER_NAV_HEAD_IDLE &&
        n->active.intent.gesture_id == gesture_id &&
        !n->active_submit_traced &&
        n->active.phase != WALLPAPER_NAV_HEAD_POSTING) {
        navigation_trace_submit(&n->active);
        n->active_submit_traced = true;
    }
    return accepted;

reject:
    if (n->rejected != UINT32_MAX) {
        ++n->rejected;
    }
    n->last_release_result = (uint8_t)rejected;
    navigation_trace_gesture(n->session_epoch, gesture_id, direction, rejected);
    return rejected;
}

static bool navigation_begin_visit(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    uint64_t epoch = 0U;
    if (!navigation_next_u64(&n->next_session_epoch, &epoch)) {
        n->visit_mode = WALLPAPER_NAVIGATION_SESSION_UNAVAILABLE;
        n->input_enabled = false;
        return false;
    }
    memset(&n->active, 0, sizeof(n->active));
    memset(n->fifo, 0, sizeof(n->fifo));
    n->fifo_head = n->fifo_tail = n->fifo_count = 0U;
    n->last_now_ms = now_ms;
    n->session_epoch = epoch;
    n->visit_mode = WALLPAPER_NAVIGATION_VISIT_READY;
    n->input_enabled = false;
    n->active_commit_payload_valid = false;
    n->active_presentation_started = false;
    n->active_submit_traced = false;
    n->unresolved_valid = false;
    if (!wallpaper_navigation_session_closer_request_begin(epoch, now_ms)) {
        n->visit_mode = WALLPAPER_NAVIGATION_SESSION_UNAVAILABLE;
        return false;
    }
    return true;
}

static void navigation_observe_session(uint64_t active_epoch, uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    wallpaper_navigation_session_closer_observe_active(active_epoch, now_ms);
    if (active_epoch == n->session_epoch) {
        n->input_enabled = navigation_input_may_enable();
    }
}

static void navigation_end_visit(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    now_ms = navigation_clock_observe(now_ms);
    n->input_enabled = false;
    wallpaper_controller_preempt_navigation(WALLPAPER_NAV_PREEMPT_LEAVE);
    (void)wallpaper_navigation_session_closer_request_end(
        n->session_epoch, now_ms);
    navigation_trace_summary();
}

static esp_err_t post_frozen_commit(void)
{
    wallpaper_navigation_active_head_t *active =
        &s_controller.navigation.active;
    assert(active->phase == WALLPAPER_NAV_HEAD_POSTING);
    assert(s_controller.navigation.active_commit_payload_valid);
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT);
    command.sequence = active->request_sequence;
    command.payload.wallpaper_navigation =
        s_controller.navigation.active_commit_payload;
    ++active->post_attempts;
    return app_wallpaper_navigation_enqueue(&command);
}

static void navigation_counter_add(uint32_t *counter, uint32_t amount)
{
    if (UINT32_MAX - *counter < amount) {
        *counter = UINT32_MAX;
    } else {
        *counter += amount;
    }
}

static void cancel_navigation_timer(void)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    n->timer_kind = WALLPAPER_NAV_TIMER_NONE;
    n->timer_identity = 0U;
    n->timer_due_ms = 0U;
}

static bool arm_navigation_timer(
    wallpaper_navigation_timer_kind_t kind, uint64_t due_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    uint64_t identity = 0U;
    cancel_navigation_timer();
    if (!navigation_next_u64(&n->next_timer_identity, &identity)) {
        return false;
    }
    n->timer_kind = kind;
    n->timer_identity = identity;
    n->timer_due_ms = due_ms;
    return true;
}

static void reject_fifo_entries(void)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    navigation_counter_add(&n->rejected, n->fifo_count);
    memset(n->fifo, 0, sizeof(n->fifo));
    n->fifo_head = n->fifo_tail = n->fifo_count = 0U;
}

static void clear_active_head(void)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    cancel_navigation_timer();
    memset(&n->active, 0, sizeof(n->active));
    memset(&n->active_commit_payload, 0, sizeof(n->active_commit_payload));
    n->active_commit_payload_valid = false;
    n->active_presentation_started = false;
    n->active_submit_traced = false;
}

static void navigation_transition(
    navigation_event_t event,
    const app_ui_wallpaper_navigation_state_t *state,
    uint64_t now_ms)
{
    wallpaper_navigation_active_head_t *active =
        &s_controller.navigation.active;
    switch (active->phase) {
        case WALLPAPER_NAV_HEAD_IDLE:
            if (event == NAV_EVENT_RESOLVABLE) {
                begin_posting_from_fifo(now_ms);
            }
            break;
        case WALLPAPER_NAV_HEAD_POSTING:
            if (event == NAV_EVENT_TASK_REPLACED) {
                rebase_and_reject_descendants(state, now_ms);
            } else if (event == NAV_EVENT_POST_OK) {
                begin_admission(now_ms + WALLPAPER_NAVIGATION_ADMISSION_MS);
            } else if (
                event == NAV_EVENT_POST_NO_MEM &&
                active->post_attempts < WALLPAPER_NAVIGATION_POST_MAX_ATTEMPTS) {
                arm_post_retry(now_ms + WALLPAPER_NAVIGATION_POST_RETRY_MS);
            } else if (
                event == NAV_EVENT_POST_NO_MEM || event == NAV_EVENT_POST_INVALID) {
                reject_unposted_head_and_descendants(now_ms);
            }
            break;
        case WALLPAPER_NAV_HEAD_ADMISSION:
            if (event == NAV_EVENT_RECEIPT_ACCEPTED) {
                enter_projection();
            } else if (event == NAV_EVENT_RECEIPT_APPLIED) {
                enter_or_finish_presentation(state, now_ms);
            } else if (
                event == NAV_EVENT_RECEIPT_REJECTED ||
                event == NAV_EVENT_RECEIPT_DEGRADED ||
                event == NAV_EVENT_TASK_REPLACED) {
                rebase_and_reject_descendants(state, now_ms);
            } else if (event == NAV_EVENT_ADMISSION_DEADLINE) {
                begin_status_uncertainty(now_ms);
            }
            break;
        case WALLPAPER_NAV_HEAD_PROJECTION:
            if (event == NAV_EVENT_RECEIPT_APPLIED) {
                enter_or_finish_presentation(state, now_ms);
            } else if (
                event == NAV_EVENT_RECEIPT_REJECTED ||
                event == NAV_EVENT_RECEIPT_DEGRADED ||
                event == NAV_EVENT_TASK_REPLACED) {
                rebase_and_reject_descendants(state, now_ms);
            }
            break;
        case WALLPAPER_NAV_HEAD_PRESENTATION:
            if (event == NAV_EVENT_TASK_REPLACED) {
                rebase_and_reject_descendants(state, now_ms);
            } else if (event == NAV_EVENT_PRESENTATION_TERMINAL) {
                finish_presented_head_and_consider_fifo(now_ms);
            } else if (event == NAV_EVENT_PRESENTATION_DEADLINE) {
                cancel_generation_center_cover_and_finish_timeout(now_ms);
            }
            break;
        case WALLPAPER_NAV_HEAD_UNCERTAIN:
            if (event == NAV_EVENT_TASK_REPLACED) {
                rebase_and_reject_descendants(state, now_ms);
            } else if (
                event == NAV_EVENT_RECEIPT_ACCEPTED ||
                event == NAV_EVENT_RECEIPT_APPLIED ||
                event == NAV_EVENT_RECEIPT_REJECTED ||
                event == NAV_EVENT_RECEIPT_DEGRADED ||
                event == NAV_EVENT_QUERY_MATCH) {
                replay_canonical_receipt_once(state, now_ms);
            } else if (event == NAV_EVENT_QUERY_NOT_HANDLED) {
                reject_proven_uncommitted_and_clear(now_ms);
            } else if (
                event == NAV_EVENT_QUERY_CONFLICT ||
                event == NAV_EVENT_QUERY_SESSION_MISMATCH ||
                event == NAV_EVENT_STATUS_EXHAUSTED ||
                event == NAV_EVENT_STATUS_DEADLINE) {
                store_unresolved_clear_and_fence_visit(now_ms);
            }
            break;
    }
}

static void begin_posting_from_fifo(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    assert(
        n->active.phase == WALLPAPER_NAV_HEAD_IDLE && n->fifo_count != 0U);
    wallpaper_runtime_neighbor_t target = {0};
    const wallpaper_navigation_intent_t candidate =
        navigation_fifo_intent(&n->fifo[n->fifo_head]);
    assert(
        wallpaper_runtime_resolve_neighbor(
            &s_runtime,
            n->anchor_item_id,
            n->anchor_visible_index,
            candidate.direction,
            &target) == WALLPAPER_RUNTIME_NEIGHBOR_READY);
    n->active.intent = candidate;
    n->fifo[n->fifo_head] = (wallpaper_navigation_fifo_entry_t){0};
    n->fifo_head = (uint8_t)(
        (n->fifo_head + 1U) % WALLPAPER_NAVIGATION_QUEUE_CAPACITY);
    --n->fifo_count;
    uint32_t request = 0U;
    if (!navigation_next_u32(&n->command_sequence, &request)) {
        n->active.phase = WALLPAPER_NAV_HEAD_POSTING;
        reject_unposted_head_and_descendants(now_ms);
        return;
    }
    n->active.phase = WALLPAPER_NAV_HEAD_POSTING;
    n->active.request_sequence = request;
    n->active.post_attempts = 0U;
    n->active.query_nonce = 0U;
    n->active_presentation_started = false;
    n->active.presentation_generation = candidate.presentation_generation;
    n->active.presentation_terminal_seen =
        candidate.presentation_terminal_seen;
    n->active.presentation_result = candidate.presentation_result;
    n->active_commit_payload = (app_ui_wallpaper_navigation_command_t){
        .session_epoch = n->session_epoch,
        .source_item_id = n->anchor_item_id,
        .target_item_id = target.item_id,
        .source_catalog_revision = n->anchor_catalog_revision,
        .source_visible_index = n->anchor_visible_index,
        .target_visible_index = target.visible_index,
        .direction = candidate.direction,
    };
    n->active.payload_digest = app_wallpaper_navigation_payload_digest(
        &n->active_commit_payload);
    n->active_commit_payload_valid = true;
    const esp_err_t posted = post_frozen_commit();
    navigation_transition(
        posted == ESP_OK
            ? NAV_EVENT_POST_OK
            : posted == ESP_ERR_NO_MEM ? NAV_EVENT_POST_NO_MEM
                                       : NAV_EVENT_POST_INVALID,
        NULL,
        now_ms);
}

static void begin_admission(uint64_t due_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    n->active.phase = WALLPAPER_NAV_HEAD_ADMISSION;
    if (!n->release_trace_in_progress && !n->active_submit_traced) {
        navigation_trace_submit(&n->active);
        n->active_submit_traced = true;
    }
    if (!arm_navigation_timer(WALLPAPER_NAV_TIMER_ADMISSION, due_ms)) {
        store_unresolved_clear_and_fence_visit(
            due_ms - WALLPAPER_NAVIGATION_ADMISSION_MS);
    }
}

static void arm_post_retry(uint64_t due_ms)
{
    if (!arm_navigation_timer(WALLPAPER_NAV_TIMER_POST_RETRY, due_ms)) {
        reject_unposted_head_and_descendants(
            due_ms - WALLPAPER_NAVIGATION_POST_RETRY_MS);
    }
}

static void reject_unposted_head_and_descendants(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    navigation_cancel_visual_to_authoritative_cover(
        WALLPAPER_NAV_PREEMPT_LEAVE);
    navigation_counter_add(&n->rejected, 1U);
    reject_fifo_entries();
    clear_active_head();
    navigation_reset_local_anchor();
    render();
    consider_fifo(now_ms);
    if (!n->release_trace_in_progress &&
        n->active.phase == WALLPAPER_NAV_HEAD_IDLE && n->fifo_count == 0U) {
        navigation_trace_summary();
    }
}

static void enter_projection(void)
{
    cancel_navigation_timer();
    s_controller.navigation.active.phase = WALLPAPER_NAV_HEAD_PROJECTION;
}

static bool try_start_deferred_presentation(void)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    if (n->active.intent.preview_result != WALLPAPER_NAV_PREVIEW_DEFERRED) {
        return true;
    }
    if (n->active_presentation_started) {
        return true;
    }
    wallpaper_runtime_neighbor_t target = {0};
    const wallpaper_runtime_neighbor_result_t result =
        wallpaper_runtime_resolve_item(
            &s_runtime, n->active_commit_payload.target_item_id, &target);
    if (result == WALLPAPER_RUNTIME_NEIGHBOR_LOADING) {
        return false;
    }
    if (result != WALLPAPER_RUNTIME_NEIGHBOR_READY) {
        n->active.presentation_terminal_seen = 1U;
        n->active.presentation_result =
            WALLPAPER_NAV_PRESENTATION_ALLOCATION_FAILED;
        return true;
    }
    target.direction = n->active_commit_payload.direction;
    const wallpaper_view_navigation_presentation_t presentation = {
        .session_epoch = n->session_epoch,
        .gesture_id = n->active.intent.gesture_id,
        .presentation_generation = n->active.presentation_generation,
        .target = target,
    };
    if (!wallpaper_view_present_queued(&presentation)) {
        n->active.presentation_terminal_seen = 1U;
        n->active.presentation_result =
            WALLPAPER_NAV_PRESENTATION_ALLOCATION_FAILED;
    } else {
        n->active_presentation_started = true;
    }
    return true;
}

static void enter_or_finish_presentation(
    const app_ui_wallpaper_navigation_state_t *state, uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    assert(state != NULL);
    cancel_navigation_timer();
    n->anchor_item_id = state->selection.item_id;
    n->anchor_visible_index = state->selection.visible_index;
    n->anchor_catalog_revision = state->selection.catalog_revision;
    n->selection_generation = state->selection.generation;
    navigation_counter_add(&n->task_applied, 1U);
    n->active.phase = WALLPAPER_NAV_HEAD_PRESENTATION;
    if (
        n->active.presentation_terminal_seen ||
        (try_start_deferred_presentation() &&
         n->active.presentation_terminal_seen)) {
        finish_presented_head_and_consider_fifo(now_ms);
        return;
    }
    if (!arm_navigation_timer(
            WALLPAPER_NAV_TIMER_PRESENTATION,
            now_ms + WALLPAPER_NAVIGATION_PRESENTATION_DEADLINE_MS)) {
        cancel_generation_center_cover_and_finish_timeout(now_ms);
    }
}

static void rebase_and_reject_descendants(
    const app_ui_wallpaper_navigation_state_t *state, uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    assert(state != NULL);
    navigation_cancel_visual_to_authoritative_cover(
        WALLPAPER_NAV_PREEMPT_LEAVE);
    n->anchor_item_id = state->selection.item_id;
    n->anchor_visible_index = state->selection.visible_index;
    n->anchor_catalog_revision = state->selection.catalog_revision;
    n->selection_generation = state->selection.generation;
    n->selection_lineage_generation = state->selection.generation;
    navigation_reset_local_anchor();
    const bool task_replaced =
        state->selection.reason != APP_UI_WALLPAPER_SELECTION_NAVIGATION;
    if (task_replaced) {
        navigation_counter_add(&n->rejected, 1U);
    } else if (state->receipt.result == APP_UI_WALLPAPER_NAV_REJECTED) {
        navigation_counter_add(&n->task_rejected, 1U);
    } else if (state->receipt.result == APP_UI_WALLPAPER_NAV_DEGRADED) {
        navigation_counter_add(&n->task_degraded, 1U);
    }
    reject_fifo_entries();
    clear_active_head();
    render();
    consider_fifo(now_ms);
    if (n->active.phase == WALLPAPER_NAV_HEAD_IDLE && n->fifo_count == 0U) {
        navigation_trace_summary();
    }
}

static void post_status_query(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS);
    if (!navigation_next_u32(&n->command_sequence, &command.sequence)) {
        store_unresolved_clear_and_fence_visit(now_ms);
        return;
    }
    command.payload.wallpaper_navigation_status =
        (app_ui_wallpaper_navigation_status_command_t){
            .session_epoch = n->session_epoch,
            .request_sequence = n->active.request_sequence,
            .payload_digest = n->active.payload_digest,
            .query_nonce = n->active.query_nonce,
        };
    ++n->active.status_post_attempts;
    const esp_err_t result = app_wallpaper_navigation_enqueue(&command);
    if (result == ESP_OK) {
        if (!arm_navigation_timer(
                WALLPAPER_NAV_TIMER_STATUS_DEADLINE,
                now_ms + WALLPAPER_NAVIGATION_STATUS_DEADLINE_MS)) {
            store_unresolved_clear_and_fence_visit(now_ms);
        }
    } else if (
        result == ESP_ERR_NO_MEM &&
        n->active.status_post_attempts <
            WALLPAPER_NAVIGATION_STATUS_MAX_ATTEMPTS) {
        if (!arm_navigation_timer(
                WALLPAPER_NAV_TIMER_STATUS_RETRY,
                now_ms + WALLPAPER_NAVIGATION_STATUS_RETRY_MS)) {
            store_unresolved_clear_and_fence_visit(now_ms);
        }
    } else {
        navigation_transition(NAV_EVENT_STATUS_EXHAUSTED, NULL, now_ms);
    }
}

static void begin_status_uncertainty(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    cancel_navigation_timer();
    reject_fifo_entries();
    n->active.phase = WALLPAPER_NAV_HEAD_UNCERTAIN;
    n->active.status_post_attempts = 0U;
    if (!navigation_next_u32(&n->next_query_nonce, &n->active.query_nonce)) {
        store_unresolved_clear_and_fence_visit(now_ms);
        return;
    }
    post_status_query(now_ms);
}

static void finish_presented_head_and_consider_fifo(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    navigation_counter_add(&n->presented, 1U);
    navigation_trace_present(&n->active);
    clear_active_head();
    if (n->fifo_count == 0U) {
        navigation_reset_local_anchor();
    }
    n->input_enabled = navigation_input_may_enable();
    if (!n->suppress_drain) {
        consider_fifo(now_ms);
    }
    if (n->active.phase == WALLPAPER_NAV_HEAD_IDLE && n->fifo_count == 0U) {
        navigation_trace_summary();
    }
}

static void cancel_generation_center_cover_and_finish_timeout(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    n->active.presentation_terminal_seen = 1U;
    n->active.presentation_result =
        WALLPAPER_NAV_PRESENTATION_TIMEOUT_RECOVERED;
    assert(
        n->active.presentation_result ==
        WALLPAPER_NAV_PRESENTATION_TIMEOUT_RECOVERED);
    (void)wallpaper_view_cancel_navigation_presentation(
        WALLPAPER_NAV_PREEMPT_LEAVE);
    finish_presented_head_and_consider_fifo(now_ms);
}

static void replay_canonical_receipt_once(
    const app_ui_wallpaper_navigation_state_t *state, uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    assert(state != NULL);
    cancel_navigation_timer();
    n->active.phase = WALLPAPER_NAV_HEAD_ADMISSION;
    navigation_event_t event = NAV_EVENT_RECEIPT_DEGRADED;
    if (state->receipt.result == APP_UI_WALLPAPER_NAV_ACCEPTED) {
        event = NAV_EVENT_RECEIPT_ACCEPTED;
    } else if (state->receipt.result == APP_UI_WALLPAPER_NAV_APPLIED) {
        event = NAV_EVENT_RECEIPT_APPLIED;
    } else if (state->receipt.result == APP_UI_WALLPAPER_NAV_REJECTED) {
        event = NAV_EVENT_RECEIPT_REJECTED;
    }
    navigation_transition(event, state, now_ms);
}

static void reject_proven_uncommitted_and_clear(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    navigation_cancel_visual_to_authoritative_cover(
        WALLPAPER_NAV_PREEMPT_LEAVE);
    navigation_counter_add(&n->rejected, 1U);
    clear_active_head();
    navigation_reset_local_anchor();
    render();
    consider_fifo(now_ms);
    if (n->active.phase == WALLPAPER_NAV_HEAD_IDLE && n->fifo_count == 0U) {
        navigation_trace_summary();
    }
}

static void store_unresolved_clear_and_fence_visit(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    (void)now_ms;
    n->unresolved_active = n->active;
    n->unresolved_payload = n->active_commit_payload;
    n->unresolved_valid = true;
    reject_fifo_entries();
    clear_active_head();
    navigation_reset_local_anchor();
    n->visit_mode = WALLPAPER_NAVIGATION_FENCED_UNCERTAIN;
    n->input_enabled = false;
    if (n->active.phase == WALLPAPER_NAV_HEAD_IDLE && n->fifo_count == 0U) {
        navigation_trace_summary();
    }
}

static void consider_fifo(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    if (
        n->active.phase != WALLPAPER_NAV_HEAD_IDLE || n->fifo_count == 0U ||
        n->visit_mode != WALLPAPER_NAVIGATION_VISIT_READY) {
        return;
    }
    wallpaper_runtime_neighbor_t target = {0};
    const wallpaper_navigation_fifo_entry_t *head_entry =
        &n->fifo[n->fifo_head];
    const wallpaper_navigation_intent_t head =
        navigation_fifo_intent(head_entry);
    if (head.selection_generation != n->selection_lineage_generation) {
        navigation_cancel_visual_to_authoritative_cover(
            WALLPAPER_NAV_PREEMPT_LEAVE);
        reject_fifo_entries();
        navigation_reset_local_anchor();
        render();
        navigation_trace_summary();
        return;
    }
    const wallpaper_runtime_neighbor_result_t result =
        wallpaper_runtime_resolve_neighbor(
            &s_runtime,
            n->anchor_item_id,
            n->anchor_visible_index,
            head.direction,
            &target);
    if (result == WALLPAPER_RUNTIME_NEIGHBOR_READY) {
        navigation_transition(NAV_EVENT_RESOLVABLE, NULL, now_ms);
        return;
    }
    const uint64_t admitted_ms = head_entry->admitted_ms;
    if (
        result == WALLPAPER_RUNTIME_NEIGHBOR_FAILED ||
        (now_ms >= admitted_ms &&
         now_ms - admitted_ms >= WALLPAPER_NAVIGATION_QUEUE_DEADLINE_MS)) {
        navigation_cancel_visual_to_authoritative_cover(
            WALLPAPER_NAV_PREEMPT_LEAVE);
        reject_fifo_entries();
        navigation_reset_local_anchor();
        render();
        navigation_trace_summary();
    }
}

static void navigation_observe_task_state(
    const app_ui_wallpaper_navigation_state_t *state, uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    if (state == NULL) {
        return;
    }
    const bool authoritative_replacement =
        state->selection.generation != n->selection_generation &&
        state->selection.reason != APP_UI_WALLPAPER_SELECTION_NAVIGATION;
    if (authoritative_replacement) {
        if (n->active.phase != WALLPAPER_NAV_HEAD_IDLE) {
            navigation_transition(NAV_EVENT_TASK_REPLACED, state, now_ms);
        } else if (n->fifo_count != 0U) {
            const bool previous_suppression = n->suppress_drain;
            n->suppress_drain = true;
            (void)wallpaper_view_cancel_navigation_presentation(
                WALLPAPER_NAV_PREEMPT_LEAVE);
            n->suppress_drain = previous_suppression;
            n->anchor_item_id = state->selection.item_id;
            n->anchor_visible_index = state->selection.visible_index;
            n->anchor_catalog_revision = state->selection.catalog_revision;
            n->selection_generation = state->selection.generation;
            n->selection_lineage_generation = state->selection.generation;
            reject_fifo_entries();
            navigation_reset_local_anchor();
            render();
            navigation_trace_summary();
        }
        return;
    }
    if (n->active.phase == WALLPAPER_NAV_HEAD_IDLE) {
        return;
    }
    const bool receipt_match =
        state->receipt.session_epoch == n->session_epoch &&
        state->receipt.request_sequence == n->active.request_sequence &&
        state->receipt.payload_digest == n->active.payload_digest &&
        state->receipt.result != APP_UI_WALLPAPER_NAV_NONE;
    if (receipt_match) {
        navigation_event_t event = NAV_EVENT_RECEIPT_DEGRADED;
        if (state->receipt.result == APP_UI_WALLPAPER_NAV_ACCEPTED) {
            event = NAV_EVENT_RECEIPT_ACCEPTED;
        } else if (state->receipt.result == APP_UI_WALLPAPER_NAV_APPLIED) {
            event = NAV_EVENT_RECEIPT_APPLIED;
        } else if (state->receipt.result == APP_UI_WALLPAPER_NAV_REJECTED) {
            event = NAV_EVENT_RECEIPT_REJECTED;
        }
        navigation_transition(event, state, now_ms);
        return;
    }
    if (
        n->active.phase == WALLPAPER_NAV_HEAD_UNCERTAIN &&
        state->query.session_epoch == n->session_epoch &&
        state->query.query_nonce == n->active.query_nonce &&
        state->query.request_sequence == n->active.request_sequence &&
        state->query.requested_digest == n->active.payload_digest) {
        const navigation_event_t event =
            state->query.result == APP_UI_WALLPAPER_NAV_QUERY_MATCH
            ? NAV_EVENT_QUERY_MATCH
            : state->query.result == APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED
            ? NAV_EVENT_QUERY_NOT_HANDLED
            : state->query.result == APP_UI_WALLPAPER_NAV_QUERY_DIGEST_CONFLICT
            ? NAV_EVENT_QUERY_CONFLICT
            : NAV_EVENT_QUERY_SESSION_MISMATCH;
        navigation_transition(event, state, now_ms);
        return;
    }
}

static void navigation_observe_accepted_state(
    const app_ui_msg_t *message, uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    now_ms = navigation_clock_observe(now_ms);
    const app_ui_wallpaper_state_t *wallpaper = &message->payload.wallpaper;
    navigation_observe_session(
        wallpaper->navigation.active_session_epoch, now_ms);
    const bool authoritative_replacement =
        wallpaper->navigation.selection.generation !=
            n->selection_generation &&
        wallpaper->navigation.selection.reason !=
            APP_UI_WALLPAPER_SELECTION_NAVIGATION;
    navigation_observe_task_state(&wallpaper->navigation, now_ms);
    if (
        n->active.phase == WALLPAPER_NAV_HEAD_IDLE &&
        n->fifo_count == 0U &&
        wallpaper->navigation.active_session_epoch == n->session_epoch &&
        wallpaper->navigation.selection.item_id != 0U &&
        wallpaper->carousel.current.valid &&
        wallpaper->carousel.current.item.item_id ==
            wallpaper->navigation.selection.item_id &&
        wallpaper->carousel.current.visible_index ==
            wallpaper->navigation.selection.visible_index) {
        n->anchor_item_id = wallpaper->navigation.selection.item_id;
        n->anchor_visible_index =
            wallpaper->navigation.selection.visible_index;
        n->anchor_catalog_revision =
            wallpaper->navigation.selection.catalog_revision;
        n->selection_generation = wallpaper->navigation.selection.generation;
        n->selection_lineage_generation =
            wallpaper->navigation.selection.generation;
        navigation_reset_local_anchor();
    }
    if (
        !authoritative_replacement &&
        wallpaper->navigation.receipt.result != APP_UI_WALLPAPER_NAV_NONE &&
        (n->traced_receipt_request !=
             wallpaper->navigation.receipt.request_sequence ||
         n->traced_receipt_digest !=
             wallpaper->navigation.receipt.payload_digest ||
         n->traced_receipt_result != wallpaper->navigation.receipt.result)) {
        navigation_trace_task(&wallpaper->navigation);
        n->traced_receipt_request =
            wallpaper->navigation.receipt.request_sequence;
        n->traced_receipt_digest = wallpaper->navigation.receipt.payload_digest;
        n->traced_receipt_result = wallpaper->navigation.receipt.result;
    } else if (
        authoritative_replacement &&
        wallpaper->navigation.receipt.result != APP_UI_WALLPAPER_NAV_NONE) {
        n->traced_receipt_request =
            wallpaper->navigation.receipt.request_sequence;
        n->traced_receipt_digest = wallpaper->navigation.receipt.payload_digest;
        n->traced_receipt_result = wallpaper->navigation.receipt.result;
    }
    if (
        wallpaper->navigation.projection.status !=
            APP_UI_WALLPAPER_PROJECTION_NONE &&
        (n->traced_projection_generation !=
             wallpaper->navigation.projection.generation ||
         n->traced_projection_status !=
             wallpaper->navigation.projection.status)) {
        navigation_trace_projection(
            wallpaper->navigation.active_session_epoch,
            &wallpaper->navigation.projection);
        n->traced_projection_generation =
            wallpaper->navigation.projection.generation;
        n->traced_projection_status =
            wallpaper->navigation.projection.status;
    }
}

void wallpaper_controller_navigation_tick(uint64_t now_ms)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    now_ms = navigation_clock_observe(now_ms);
    if (
        n->active.phase == WALLPAPER_NAV_HEAD_PRESENTATION &&
        n->active.intent.preview_result == WALLPAPER_NAV_PREVIEW_DEFERRED &&
        !n->active.presentation_terminal_seen &&
        try_start_deferred_presentation() &&
        n->active.presentation_terminal_seen) {
        finish_presented_head_and_consider_fifo(now_ms);
    }
    consider_fifo(now_ms);
    if (
        n->timer_kind == WALLPAPER_NAV_TIMER_NONE || now_ms < n->timer_due_ms) {
        return;
    }
    const wallpaper_navigation_timer_kind_t kind = n->timer_kind;
    cancel_navigation_timer();
    if (kind == WALLPAPER_NAV_TIMER_POST_RETRY) {
        const esp_err_t result = post_frozen_commit();
        navigation_transition(
            result == ESP_OK
                ? NAV_EVENT_POST_OK
                : result == ESP_ERR_NO_MEM ? NAV_EVENT_POST_NO_MEM
                                           : NAV_EVENT_POST_INVALID,
            NULL,
            now_ms);
    } else if (kind == WALLPAPER_NAV_TIMER_ADMISSION) {
        navigation_transition(NAV_EVENT_ADMISSION_DEADLINE, NULL, now_ms);
    } else if (kind == WALLPAPER_NAV_TIMER_STATUS_RETRY) {
        post_status_query(now_ms);
    } else if (kind == WALLPAPER_NAV_TIMER_STATUS_DEADLINE) {
        navigation_transition(NAV_EVENT_STATUS_DEADLINE, NULL, now_ms);
    } else if (kind == WALLPAPER_NAV_TIMER_PRESENTATION) {
        if (n->active.presentation_terminal_seen) {
            navigation_transition(
                NAV_EVENT_PRESENTATION_TERMINAL, NULL, now_ms);
        } else {
            navigation_transition(
                NAV_EVENT_PRESENTATION_DEADLINE, NULL, now_ms);
        }
    }
}

static void navigation_presentation_terminal(
    uint64_t session_epoch,
    uint32_t gesture_id,
    uint32_t presentation_generation,
    wallpaper_navigation_presentation_result_t result,
    void *context)
{
    (void)context;
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    if (
        session_epoch != n->session_epoch || gesture_id == 0U ||
        presentation_generation == 0U) {
        return;
    }
    if (
        n->active.phase != WALLPAPER_NAV_HEAD_IDLE &&
        n->active.intent.gesture_id == gesture_id &&
        n->active.presentation_generation == presentation_generation) {
        if (n->active.presentation_terminal_seen) {
            return;
        }
        n->active.presentation_terminal_seen = 1U;
        n->active.presentation_result = (uint8_t)result;
        if (n->active.phase == WALLPAPER_NAV_HEAD_PRESENTATION) {
            navigation_transition(
                NAV_EVENT_PRESENTATION_TERMINAL, NULL, n->last_now_ms);
        }
        return;
    }
    for (uint8_t i = 0U; i < n->fifo_count; ++i) {
        wallpaper_navigation_fifo_entry_t *intent =
            &n->fifo[(n->fifo_head + i) %
                     WALLPAPER_NAVIGATION_QUEUE_CAPACITY];
        if (
            intent->gesture_id == gesture_id &&
            intent->presentation_generation == presentation_generation) {
            if ((intent->flags & WALLPAPER_FIFO_TERMINAL) == 0U) {
                navigation_fifo_set_terminal(intent, result);
            }
            return;
        }
    }
}

bool wallpaper_controller_navigation_snapshot(
    wallpaper_controller_navigation_snapshot_t *snapshot)
{
    if (snapshot == NULL) {
        return false;
    }
    const wallpaper_navigation_controller_private_t *n =
        &s_controller.navigation;
    *snapshot = (wallpaper_controller_navigation_snapshot_t){
        .active = n->active,
        .phase = n->active.phase,
        .visit_mode = n->visit_mode,
        .fifo_count = n->fifo_count,
        .fifo_head = n->fifo_head,
        .fifo_tail = n->fifo_tail,
        .anchor_item_id = n->anchor_item_id,
        .active_request_sequence = n->active.request_sequence,
        .active_payload_digest = n->active.payload_digest,
        .active_target_item_id = n->active_commit_payload.target_item_id,
        .active_presentation_generation = n->active.presentation_generation,
        .active_session_epoch = n->session_epoch,
        .active_query_nonce = n->active.query_nonce,
        .qualified = n->qualified,
        .submitted = n->submitted,
        .queued = n->queued,
        .rejected = n->rejected,
        .task_applied = n->task_applied,
        .task_rejected = n->task_rejected,
        .task_degraded = n->task_degraded,
        .presented = n->presented,
        .last_gesture_id = n->last_gesture_id,
        .last_release_result = n->last_release_result,
        .input_enabled = n->input_enabled,
    };
    for (uint8_t index = 0U;
         index < WALLPAPER_NAVIGATION_QUEUE_CAPACITY; ++index) {
        if (n->fifo[index].gesture_id != 0U) {
            snapshot->fifo[index] = navigation_fifo_intent(&n->fifo[index]);
        }
    }
    return true;
}

static bool management_obscured(
    const app_ui_wallpaper_state_t *state)
{
    return s_settings_obscured || rebind_active_for(state);
}

static bool post_command(
    app_ui_command_type_t type, uint32_t item_id)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.payload.wallpaper_item.item_id = item_id;
    return app_ui_command_post(&command) == ESP_OK;
}

bool wallpaper_controller_visit_active(void)
{
    return s_visit_owned && s_visit_active && s_visit_built &&
        s_owned_visit_token == s_visit_token &&
        s_runtime.initialized;
}

#if !defined(ESP_PLATFORM)
void wallpaper_controller_test_seed_visit_token(uint64_t token)
{
    s_visit_token = token;
}
#endif

static bool next_catalog_retry_identity(uintptr_t *identity)
{
    if (identity == NULL ||
        s_catalog_retry_identity_counter == UINTPTR_MAX) {
        return false;
    }
    ++s_catalog_retry_identity_counter;
    *identity = s_catalog_retry_identity_counter;
    return true;
}

static void cancel_catalog_retry(void)
{
    if (s_catalog_retry_timer != NULL) {
        lv_timer_t *const timer = s_catalog_retry_timer;
        s_catalog_retry_timer = NULL;
        s_catalog_retry_identity = 0U;
        s_catalog_retry_visit_token = 0U;
        lv_timer_del(timer);
    }
}

static bool post_catalog_for_visit(void)
{
    if (!wallpaper_controller_visit_active() || s_catalog_posted ||
        s_catalog_unavailable ||
        s_catalog_attempts >= WALLPAPER_CATALOG_MAX_ATTEMPTS ||
        s_catalog_retry_timer != NULL) {
        return false;
    }
    ++s_catalog_attempts;
    if (post_command(APP_UI_CMD_WALLPAPER_CATALOG_REQUEST, 0U)) {
        s_catalog_posted = true;
        cancel_catalog_retry();
        post_command(APP_UI_CMD_OPEN_APP, 0U);
        if (post_command(APP_UI_CMD_WALLPAPER_RADIO_START, 0U)) {
            s_radio_requested = true;
        }
        return true;
    }
    if (s_catalog_attempts == WALLPAPER_CATALOG_MAX_ATTEMPTS) {
        show_catalog_unavailable();
        return false;
    }
    uintptr_t retry_identity = 0U;
    if (!next_catalog_retry_identity(&retry_identity)) {
        show_catalog_unavailable();
        return false;
    }
    s_catalog_retry_identity = retry_identity;
    s_catalog_retry_visit_token = s_visit_token;
    s_catalog_retry_timer = lv_timer_create(
        catalog_retry_timer_cb, WALLPAPER_CATALOG_RETRY_DELAY_MS,
        (void *)retry_identity);
    if (s_catalog_retry_timer == NULL) {
        s_catalog_retry_identity = 0U;
        s_catalog_retry_visit_token = 0U;
        show_catalog_unavailable();
    }
    return false;
}

static void catalog_retry_timer_cb(lv_timer_t *timer)
{
    if (timer == NULL || timer != s_catalog_retry_timer) {
        return;
    }
    const uintptr_t retry_identity =
        (uintptr_t)lv_timer_get_user_data(timer);
    if (retry_identity == 0U ||
        retry_identity != s_catalog_retry_identity ||
        s_catalog_retry_visit_token != s_visit_token ||
        !wallpaper_controller_visit_active()) {
        return;
    }
    s_catalog_retry_timer = NULL;
    s_catalog_retry_identity = 0U;
    s_catalog_retry_visit_token = 0U;
    lv_timer_del(timer);
    (void)post_catalog_for_visit();
}

static wallpaper_runtime_preview_snapshot_t preview_snapshot(void)
{
    wallpaper_runtime_preview_snapshot_t snapshot = {0};
    (void)wallpaper_runtime_preview_snapshot(&s_runtime, &snapshot);
    return snapshot;
}

static bool present_preview_frame(
    const lv_image_dsc_t *descriptor,
    uint8_t slot, uint32_t sequence, void *context)
{
    (void)context;
    return wallpaper_view_set_preview_frame(
        descriptor, slot, sequence);
}

static void preview_stop(void)
{
    wallpaper_runtime_preview_stop(&s_runtime);
}

static bool preview_request(uint32_t item_id, void *context)
{
    (void)context;
    const bool accepted = wallpaper_runtime_preview_request(
        &s_runtime, item_id, present_preview_frame, NULL);
    render();
    return accepted;
}

static void preview_close(void *context)
{
    (void)context;
    wallpaper_runtime_preview_stop(&s_runtime);
    render();
}

static const wallpaper_runtime_cache_snapshot_t *snapshot_cache_find(
    const wallpaper_runtime_snapshot_t *snapshot, uint32_t item_id)
{
    if (snapshot == NULL || item_id == 0U) {
        return NULL;
    }
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        if (snapshot->cache[index].item_id == item_id) {
            return &snapshot->cache[index];
        }
    }
    return NULL;
}

static uint32_t effective_selected_item_id(void)
{
    wallpaper_runtime_snapshot_t snapshot = {0};
    if (wallpaper_runtime_snapshot(&s_runtime, &snapshot) &&
        snapshot.display_item_id != 0U) {
        return snapshot.display_item_id;
    }
    return s_state.carousel.selected_item_id;
}

static uint8_t transfer_percent(
    const app_ui_wallpaper_state_t *state)
{
    if (state->transfer_total_bytes == 0U) {
        return 0U;
    }
    if (state->transfer_received_bytes >=
        state->transfer_total_bytes) {
        return 100U;
    }
    return (uint8_t)(
        ((uint64_t)state->transfer_received_bytes * 100U) /
        state->transfer_total_bytes);
}

static const char *error_text(uint16_t error_code)
{
    switch (error_code) {
        case APP_UI_WALLPAPER_ERROR_UNSUPPORTED_VERSION:
            return "Update EEPaki";
        case APP_UI_WALLPAPER_ERROR_NOT_OWNER:
            return "Owned by another phone";
        case APP_UI_WALLPAPER_ERROR_AUTH_REQUIRED:
            return "Pairing required";
        case APP_UI_WALLPAPER_ERROR_BUSY:
            return "Transfer busy";
        case APP_UI_WALLPAPER_ERROR_INVALID_FORMAT:
            return "Invalid image";
        case APP_UI_WALLPAPER_ERROR_INVALID_LENGTH:
            return "Invalid size";
        case APP_UI_WALLPAPER_ERROR_INVALID_OFFSET:
            return "Transfer out of order";
        case APP_UI_WALLPAPER_ERROR_CHUNK_CRC_MISMATCH:
            return "Chunk check failed";
        case APP_UI_WALLPAPER_ERROR_IMAGE_SHA_MISMATCH:
            return "Image check failed";
        case APP_UI_WALLPAPER_ERROR_FLASH_FULL:
            return "Storage full";
        case APP_UI_WALLPAPER_ERROR_FLASH_IO:
            return "Storage unavailable";
        case APP_UI_WALLPAPER_ERROR_TIMEOUT:
            return "Transfer timed out";
        case APP_UI_WALLPAPER_ERROR_TRANSFER_NOT_FOUND:
            return "Transfer not found";
        case APP_UI_WALLPAPER_ERROR_DELETE_FAILED:
            return "Delete failed";
        case APP_UI_WALLPAPER_ERROR_INTERNAL:
            return "Wallpaper unavailable";
        default:
            return "Try again";
    }
}

static bool six_digit_passkey(const char *passkey)
{
    if (passkey == NULL) {
        return false;
    }
    for (size_t index = 0U; index < 6U; ++index) {
        if (passkey[index] < '0' || passkey[index] > '9') {
            return false;
        }
    }
    return passkey[6] == '\0';
}

static bool rebind_active_for(
    const app_ui_wallpaper_state_t *state)
{
    return state != NULL &&
           (state->rebind_state == APP_UI_WALLPAPER_REBIND_ARMED ||
            state->rebind_state == APP_UI_WALLPAPER_REBIND_PAIRING) &&
           state->rebind_seconds_remaining >= 1U &&
           state->rebind_seconds_remaining <= 30U &&
           six_digit_passkey(state->passkey_text);
}

static void format_status(
    wallpaper_view_render_data_t *data,
    const wallpaper_runtime_snapshot_t *runtime_snapshot)
{
    const char *status = "";
    const char *detail = "";
    data->transfer_percent = transfer_percent(&s_state);
    data->transfer_visible = false;
    data->status_visible = false;
    if (runtime_snapshot->cache_warming) {
        status = "Loading wallpapers";
        detail = "Preparing images";
        data->status_visible = true;
    } else if (preview_snapshot().failure ||
               s_state.error_code ==
                   APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE) {
        status = "Error";
        detail = "Animation unavailable";
        data->status_visible = true;
    } else if (
        !data->empty &&
        (runtime_snapshot->local_image_error ||
         (s_state.carousel.total_count > 0U &&
          data->current_image == NULL))) {
        status = "Error";
        detail = "Wallpaper unavailable";
        data->status_visible = true;
    } else if (s_state.ble_lifecycle ==
        APP_UI_WALLPAPER_BLE_STARTING) {
        status = "Starting";
        detail = "Preparing Bluetooth";
        data->status_visible = true;
    } else if (s_state.ble_lifecycle ==
               APP_UI_WALLPAPER_BLE_STOPPING) {
        status = "Stopping";
        detail = "Closing Bluetooth";
        data->status_visible = true;
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING) {
        status = "Transferring";
        data->status_visible = true;
        data->transfer_visible = true;
        (void)snprintf(
            data->detail, sizeof(data->detail),
            "Transfer %u%%", data->transfer_percent);
        detail = data->detail;
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_ERROR) {
        status = "Error";
        detail = error_text(s_state.error_code);
        data->status_visible = true;
    }
    (void)snprintf(
        data->status, sizeof(data->status), "%s", status);
    if (detail != data->detail) {
        (void)snprintf(
            data->detail, sizeof(data->detail), "%s", detail);
    }
}

static bool delete_blocked(void)
{
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    return state->delete_state ==
               APP_UI_WALLPAPER_DELETE_PENDING ||
           state->ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_PAIRING ||
           state->ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING ||
           state->carousel.total_count == 0U ||
           state->carousel.selected_item_id == 0U;
}

static bool state_sequence_after(
    uint32_t sequence, uint32_t baseline)
{
    return (int32_t)(sequence - baseline) > 0;
}

static bool state_sequence_at_or_after(
    uint32_t sequence, uint32_t baseline)
{
    return (int32_t)(sequence - baseline) >= 0;
}

static bool next_modal_settlement_retry_identity(
    uintptr_t *identity)
{
    if (identity == NULL ||
        s_modal_settlement_retry_identity_counter == UINTPTR_MAX) {
        return false;
    }
    ++s_modal_settlement_retry_identity_counter;
    *identity = s_modal_settlement_retry_identity_counter;
    return true;
}

static void cancel_modal_settlement_retry(void)
{
    if (s_modal_settlement_retry_timer != NULL) {
        lv_timer_t *const timer = s_modal_settlement_retry_timer;
        s_modal_settlement_retry_timer = NULL;
        lv_timer_del(timer);
    }
    s_modal_settlement_retry_identity = 0U;
    s_modal_settlement_retry_visit_token = 0U;
}

static void reset_modal_preemption(bool notify_abort)
{
    const bool pending = s_modal_delete_close_pending ||
        s_modal_settlement_retry_timer != NULL;
    cancel_modal_settlement_retry();
    s_modal_settlement_retry_kind =
        WALLPAPER_MODAL_SETTLEMENT_NONE;
    s_modal_settlement_attempts = 0U;
    s_modal_delete_close_pending = false;
    s_modal_delete_close_posted = false;
    s_modal_delete_close_item_id = 0U;
    s_modal_delete_close_started_sequence = 0U;
    s_modal_preemption_aborted = notify_abort && pending;
    if (s_modal_preemption_aborted &&
        s_modal_preemption_abort_callback != NULL) {
        wallpaper_controller_modal_abort_cb_t const callback =
            s_modal_preemption_abort_callback;
        void *const context = s_modal_preemption_abort_context;
        callback(context);
    }
}

static void abort_modal_preemption(void)
{
    reset_modal_preemption(true);
    if (wallpaper_controller_visit_active()) {
        render();
    }
}

static wallpaper_modal_settlement_kind_t
pending_modal_settlement_kind(void)
{
    if (s_modal_delete_close_pending &&
        !s_modal_delete_close_posted) {
        return WALLPAPER_MODAL_SETTLEMENT_DELETE_CLOSE;
    }
    return WALLPAPER_MODAL_SETTLEMENT_NONE;
}

static bool schedule_modal_settlement_retry(
    wallpaper_modal_settlement_kind_t kind)
{
    uintptr_t retry_identity = 0U;
    if (!next_modal_settlement_retry_identity(&retry_identity)) {
        abort_modal_preemption();
        return false;
    }
    s_modal_settlement_retry_identity = retry_identity;
    s_modal_settlement_retry_visit_token = s_visit_token;
    s_modal_settlement_retry_kind = kind;
    s_modal_settlement_retry_timer = lv_timer_create(
        modal_settlement_retry_timer_cb,
        WALLPAPER_MODAL_SETTLEMENT_RETRY_DELAY_MS,
        (void *)retry_identity);
    if (s_modal_settlement_retry_timer == NULL) {
        s_modal_settlement_retry_identity = 0U;
        s_modal_settlement_retry_visit_token = 0U;
        abort_modal_preemption();
        return false;
    }
    return true;
}

static bool post_modal_delete_close(void)
{
    if (!post_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
            s_modal_delete_close_item_id)) {
        return false;
    }
    s_modal_delete_close_posted = true;
    s_modal_delete_close_started_sequence =
        s_runtime.state_sequence;
    return true;
}

static void advance_modal_preemption(void)
{
    if (s_modal_preemption_aborted ||
        s_modal_settlement_retry_timer != NULL ||
        !wallpaper_controller_visit_active()) {
        return;
    }
    const wallpaper_modal_settlement_kind_t kind =
        pending_modal_settlement_kind();
    if (kind == WALLPAPER_MODAL_SETTLEMENT_NONE) {
        s_modal_settlement_retry_kind = kind;
        s_modal_settlement_attempts = 0U;
        return;
    }
    if (s_modal_settlement_retry_kind != kind) {
        s_modal_settlement_retry_kind = kind;
        s_modal_settlement_attempts = 0U;
    }
    ++s_modal_settlement_attempts;
    const bool posted = post_modal_delete_close();
    if (posted) {
        s_modal_settlement_retry_kind =
            WALLPAPER_MODAL_SETTLEMENT_NONE;
        s_modal_settlement_attempts = 0U;
        return;
    }
    if (s_modal_settlement_attempts >=
        WALLPAPER_MODAL_SETTLEMENT_MAX_ATTEMPTS) {
        abort_modal_preemption();
        return;
    }
    (void)schedule_modal_settlement_retry(kind);
}

static void modal_settlement_retry_timer_cb(lv_timer_t *timer)
{
    if (timer == NULL || timer != s_modal_settlement_retry_timer) {
        return;
    }
    const uintptr_t retry_identity =
        (uintptr_t)lv_timer_get_user_data(timer);
    if (retry_identity == 0U ||
        retry_identity != s_modal_settlement_retry_identity ||
        s_modal_settlement_retry_visit_token != s_visit_token ||
        s_modal_settlement_retry_kind ==
            WALLPAPER_MODAL_SETTLEMENT_NONE ||
        !wallpaper_controller_visit_active()) {
        return;
    }
    s_modal_settlement_retry_timer = NULL;
    s_modal_settlement_retry_identity = 0U;
    s_modal_settlement_retry_visit_token = 0U;
    lv_timer_del(timer);
    advance_modal_preemption();
}

static void deactivate_session(void)
{
    bool floor_valid = s_state_seen;
    uint32_t floor = s_state_sequence;
    if (s_deferred_state_valid &&
        (!floor_valid ||
         state_sequence_at_or_after(
             s_deferred_state.sequence, floor))) {
        floor = s_deferred_state.sequence;
        floor_valid = true;
    }
    s_session_active = false;
    s_session_sequence_floor = floor;
    s_session_sequence_floor_valid = floor_valid;
    s_reentry_requires_newer = floor_valid;
    s_deferred_state_valid = false;
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
}

static bool delete_reveal(void *context)
{
    (void)context;
    wallpaper_controller_preempt_navigation(WALLPAPER_NAV_PREEMPT_DELETE);
    const wallpaper_navigation_controller_private_t *n =
        &s_controller.navigation;
    if (
        n->active.phase != WALLPAPER_NAV_HEAD_IDLE || n->fifo_count != 0U ||
        s_state.delete_state != APP_UI_WALLPAPER_DELETE_CLOSED ||
        s_state.hold_active) {
        return false;
    }
    return post_command(
        APP_UI_CMD_WALLPAPER_DELETE_REVEAL,
        effective_selected_item_id());
}

static void delete_tap(void *context)
{
    (void)context;
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    if (delete_blocked()) {
        return;
    }
    if (state->delete_state ==
        APP_UI_WALLPAPER_DELETE_REVEALED) {
        post_command(
            APP_UI_CMD_WALLPAPER_DELETE_ARM,
            effective_selected_item_id());
    } else if (
        state->delete_state ==
        APP_UI_WALLPAPER_DELETE_ARMED) {
        post_command(
            APP_UI_CMD_WALLPAPER_DELETE,
            effective_selected_item_id());
    }
}

static bool delete_close(void *context)
{
    (void)context;
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    const uint32_t item_id = effective_selected_item_id();
    if (state->delete_state !=
            APP_UI_WALLPAPER_DELETE_PENDING &&
        item_id != 0U) {
        return post_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
            item_id);
    }
    return false;
}

static void hold_begin(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_BEGIN, 0U);
}

static void hold_release(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_RELEASE, 0U);
}

static void hold_cancel(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
}

static void interaction_complete(void *context)
{
    (void)context;
    if (!s_deferred_state_valid) {
        return;
    }
    app_ui_msg_t deferred = s_deferred_state;
    s_deferred_state_valid = false;
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
    apply_state_message(&deferred);
}

static const wallpaper_view_callbacks_t s_callbacks = {
    .navigation_preview = navigation_preview,
    .navigation_release = navigation_release,
    .navigation_presentation_terminal = navigation_presentation_terminal,
    .delete_reveal = delete_reveal,
    .delete_tap = delete_tap,
    .delete_close = delete_close,
    .hold_begin = hold_begin,
    .hold_release = hold_release,
    .hold_cancel = hold_cancel,
    .preview_request = preview_request,
    .preview_close = preview_close,
    .interaction_complete = interaction_complete,
    .context = NULL,
};

static void clean_view(void)
{
    wallpaper_surface_t *surface = wallpaper_view_surface();
    if (surface != NULL && s_runtime.surface == surface) {
        wallpaper_runtime_set_obscured(&s_runtime, true);
        wallpaper_runtime_detach(&s_runtime);
    }
    wallpaper_view_stop();
    if (s_face != NULL && lv_obj_is_valid(s_face)) {
        lv_obj_clean(s_face);
    }
}

static void show_wallpaper_unavailable(lv_obj_t *face)
{
    if (face == NULL || !lv_obj_is_valid(face)) {
        return;
    }
    lv_obj_clean(face);
    lv_obj_t *const label = lv_label_create(face);
    if (label != NULL) {
        lv_label_set_text(label, "Wallpaper unavailable");
        lv_obj_center(label);
    }
}

static void show_catalog_unavailable(void)
{
    if (!wallpaper_controller_visit_active()) {
        return;
    }
    s_catalog_unavailable = true;
    render();
}

static void render(void)
{
    if (s_face == NULL) {
        return;
    }
    wallpaper_runtime_snapshot_t runtime_snapshot = {0};
    if (!wallpaper_runtime_snapshot(&s_runtime, &runtime_snapshot)) {
        return;
    }
    const wallpaper_runtime_cache_snapshot_t *current_metadata =
        snapshot_cache_find(
            &runtime_snapshot, runtime_snapshot.display_item_id);
    const lv_image_dsc_t *current =
        runtime_snapshot.display_descriptor;
    const uint16_t focused_index =
        runtime_snapshot.display_visible_index;
    wallpaper_view_render_data_t data = {
        .current_image =
            current,
        .neighbor_image = NULL,
        .current_item_id =
            current != NULL ? runtime_snapshot.display_item_id : 0U,
        .neighbor_item_id = 0U,
        .state_sequence = s_state_sequence,
        .focused_index = focused_index,
        .total_count = s_state.carousel.total_count,
        .neighbor_direction = 0,
        .delete_state = s_state.delete_state,
        .empty =
            s_state.carousel.total_count == 0U ||
            (!runtime_snapshot.cache_warming &&
             runtime_snapshot.all_visible_failed),
        .delete_blocked = delete_blocked(),
        .transition_active = false,
        .neighbor_failed = false,
        .cache_loading = runtime_snapshot.cache_warming,
        .mode = preview_snapshot().active
                    ? WALLPAPER_VIEW_MODE_PREVIEW
                    : WALLPAPER_VIEW_MODE_GALLERY,
    };
    data.input_enabled =
        s_controller.navigation.input_enabled &&
        !runtime_snapshot.cache_warming &&
        (s_state.carousel.total_count == 0U || current != NULL);
    (void)snprintf(
        data.title, sizeof(data.title), "%s",
        current_metadata == NULL ||
                current_metadata->name[0] == '\0'
            ? "Wallpaper"
            : current_metadata->name);
    format_status(&data, &runtime_snapshot);
    if (s_catalog_unavailable) {
        data.empty = true;
        data.input_enabled = false;
        data.status_visible = true;
        (void)snprintf(
            data.status, sizeof(data.status), "Catalog unavailable");
        data.detail[0] = '\0';
    }
    s_rendered = wallpaper_view_render_carousel(
        s_face, &data, &s_callbacks);
    wallpaper_surface_t *surface = wallpaper_view_surface();
    if (s_rendered &&
        (surface == NULL || s_runtime.surface != surface)) {
        s_rendered = false;
    }
    if (!s_rendered) {
        clean_view();
    }
    wallpaper_view_set_hold_progress(
        s_state.hold_active != 0U, s_state.hold_percent);
}

static void runtime_cache_changed(void *context)
{
    (void)context;
    const wallpaper_navigation_controller_private_t *n =
        &s_controller.navigation;
    if (
        management_obscured(&s_state) &&
        navigation_promoted_visual_is_pending()) {
        return;
    }
    if (!wallpaper_view_interaction_active() ||
        (n->active.phase == WALLPAPER_NAV_HEAD_IDLE &&
         n->fifo_count == 0U)) {
        render();
    }
}

static void teardown_owned_visit(
    uint64_t visit_token, bool terminal_commands)
{
    if (!s_visit_owned || visit_token == 0U ||
        visit_token != s_owned_visit_token) {
        return;
    }
    if (s_visit_built) {
        navigation_end_visit((uint64_t)esp_timer_get_time() / 1000U);
    }
    reset_modal_preemption(true);
    s_visit_owned = false;
    s_visit_active = false;
    s_visit_built = false;
    cancel_catalog_retry();
    wallpaper_runtime_set_cache_observer(&s_runtime, NULL, NULL);
    deactivate_session();
    if (terminal_commands) {
        (void)post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
    }
    preview_stop();
    wallpaper_runtime_set_obscured(&s_runtime, true);
    wallpaper_runtime_detach(&s_runtime);
    if (terminal_commands && s_radio_requested) {
        (void)post_command(APP_UI_CMD_WALLPAPER_RADIO_STOP, 0U);
    }
    s_radio_requested = false;
    if (terminal_commands) {
        (void)post_command(APP_UI_CMD_CLOSE_APP, 0U);
    }
    clean_view();
    s_settings_obscured = false;
    wallpaper_runtime_deinit(&s_runtime);
    s_face = NULL;
    s_rendered = false;
    s_catalog_unavailable = false;
    s_owned_visit_token = 0U;
}

void wallpaper_controller_build(lv_obj_t *screen)
{
    if (screen == NULL) {
        return;
    }
    if (s_destroy_callback_due) {
        teardown_owned_visit(s_owned_visit_token, false);
        ++s_stale_destroy_callbacks;
        s_destroy_callback_due = false;
    }
    s_visit_token = s_visit_token + 1U;
    if (s_visit_token == 0U) {
        s_visit_token = 1U;
    }
    s_owned_visit_token = s_visit_token;
    s_visit_owned = true;
    s_destroy_callback_due = true;
    s_visit_built = false;
    s_visit_active = false;
    s_catalog_attempts = 0U;
    s_catalog_posted = false;
    s_catalog_unavailable = false;
    s_radio_requested = false;
    s_rendered = false;
    s_exit_dispatched = false;
    s_session_active = false;
    s_reentry_requires_newer = false;
    s_session_sequence_floor_valid = false;
    s_session_sequence_floor = 0U;
    s_state_sequence = 0U;
    s_state_seen = false;
    reset_modal_preemption(false);
    memset(&s_state, 0, sizeof(s_state));
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
    s_deferred_state_valid = false;

    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    s_face = lv_obj_create(screen);
    if (s_face == NULL) {
        return;
    }
    const int32_t safe_size = ui_metrics_round_safe_size();
    lv_obj_set_size(s_face, safe_size, safe_size);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, 0, 0);
    lv_obj_set_style_clip_corner(s_face, false, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x0A1020), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);

    wallpaper_view_render_data_t initial = {
        .empty = true,
        .input_enabled = false,
        .mode = WALLPAPER_VIEW_MODE_GALLERY,
    };
    (void)snprintf(initial.title, sizeof(initial.title), "Wallpaper");
    if (!wallpaper_view_render_carousel(
            s_face, &initial, &s_callbacks)) {
        show_wallpaper_unavailable(s_face);
        return;
    }
    if (!wallpaper_runtime_init(&s_runtime, NULL) ||
        !wallpaper_runtime_attach(
            &s_runtime, wallpaper_view_surface())) {
        wallpaper_view_stop();
        show_wallpaper_unavailable(s_face);
        return;
    }
    s_rendered = true;
    s_visit_built = true;
    (void)navigation_begin_visit(
        (uint64_t)esp_timer_get_time() / 1000U);
}

void wallpaper_controller_destroy(void)
{
    if (s_stale_destroy_callbacks > 0U) {
        --s_stale_destroy_callbacks;
        return;
    }
    if (!s_destroy_callback_due) {
        return;
    }
    s_destroy_callback_due = false;
    teardown_owned_visit(s_owned_visit_token, false);
}

void wallpaper_controller_enter(void)
{
    reset_modal_preemption(false);
    s_visit_active = s_visit_owned && s_visit_built &&
        s_owned_visit_token == s_visit_token;
    if (!wallpaper_controller_visit_active()) {
        return;
    }
    s_session_active = true;
    s_reentry_requires_newer = false;
    s_session_sequence_floor_valid = false;
    wallpaper_runtime_set_cache_observer(
        &s_runtime, runtime_cache_changed, NULL);
    wallpaper_runtime_set_obscured(
        &s_runtime, management_obscured(&s_state));
    (void)post_catalog_for_visit();
}

void wallpaper_controller_set_settings_obscured(bool obscured)
{
    if (!wallpaper_controller_visit_active()) {
        return;
    }
    s_settings_obscured = obscured;
    wallpaper_runtime_set_obscured(
        &s_runtime, obscured || rebind_active_for(&s_state));
    if (!obscured) {
        wallpaper_navigation_controller_private_t *n =
            &s_controller.navigation;
        n->input_enabled = navigation_input_may_enable();
        if (!navigation_promoted_visual_is_pending()) {
            render();
        }
        consider_fifo(n->last_now_ms);
    }
}

void wallpaper_controller_preempt_navigation(
    wallpaper_navigation_preempt_reason_t reason)
{
    wallpaper_navigation_controller_private_t *n = &s_controller.navigation;
    n->input_enabled = false;
    n->suppress_drain = true;
    reject_fifo_entries();
    const wallpaper_navigation_head_phase_t phase = n->active.phase;
    wallpaper_navigation_presentation_result_t presentation_result =
        WALLPAPER_NAV_PRESENTATION_PREEMPTED;
    if (phase != WALLPAPER_NAV_HEAD_IDLE) {
        if (n->active.presentation_terminal_seen) {
            presentation_result =
                (wallpaper_navigation_presentation_result_t)
                    n->active.presentation_result;
        } else {
            presentation_result =
                wallpaper_view_cancel_navigation_presentation(reason);
        }
    }
    wallpaper_view_cancel_input();
    n->input_enabled = false;
    if (phase == WALLPAPER_NAV_HEAD_POSTING) {
        navigation_counter_add(&n->rejected, 1U);
        clear_active_head();
        navigation_reset_local_anchor();
        render();
        navigation_trace_summary();
        n->suppress_drain = false;
        return;
    }
    if (phase == WALLPAPER_NAV_HEAD_PRESENTATION) {
        if (n->active.phase == WALLPAPER_NAV_HEAD_PRESENTATION) {
            n->active.presentation_terminal_seen = 1U;
            n->active.presentation_result = (uint8_t)presentation_result;
            navigation_transition(
                NAV_EVENT_PRESENTATION_TERMINAL, NULL, n->last_now_ms);
        }
        navigation_reset_local_anchor();
        n->suppress_drain = false;
        return;
    }
    if (
        reason == WALLPAPER_NAV_PREEMPT_LEAVE &&
        n->active.phase != WALLPAPER_NAV_HEAD_IDLE) {
        n->unresolved_active = n->active;
        n->unresolved_payload = n->active_commit_payload;
        n->unresolved_valid = true;
        clear_active_head();
        navigation_reset_local_anchor();
    } else if (n->active_commit_payload_valid) {
        if (
            presentation_result == WALLPAPER_NAV_PRESENTATION_COMPLETED ||
            presentation_result ==
                WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED) {
            n->local_anchor_item_id =
                n->active_commit_payload.target_item_id;
            n->local_anchor_visible_index =
                n->active_commit_payload.target_visible_index;
            n->local_anchor_catalog_revision =
                n->active_commit_payload.source_catalog_revision;
            n->local_anchor_resolved = true;
        } else {
            navigation_reset_local_anchor();
            n->local_anchor_resolved = false;
        }
    }
    n->suppress_drain = false;
}

bool wallpaper_controller_prepare_modal_preemption(void)
{
    if (!wallpaper_controller_visit_active()) {
        return true;
    }

    wallpaper_controller_preempt_navigation(
        WALLPAPER_NAV_PREEMPT_REBIND_MODAL);
    if (
        wallpaper_view_delete_revealed() ||
        wallpaper_view_delete_reveal_pending()) {
        if (!s_modal_delete_close_pending) {
            s_modal_delete_close_pending = true;
            s_modal_delete_close_posted = false;
            s_modal_delete_close_item_id = effective_selected_item_id();
            s_modal_delete_close_started_sequence =
                s_runtime.state_sequence;
        }
        advance_modal_preemption();
    }
    return !s_modal_preemption_aborted &&
           !s_modal_delete_close_pending &&
           s_state.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED &&
           !wallpaper_view_interaction_active() &&
           !wallpaper_view_delete_revealed();
}

void wallpaper_controller_set_modal_preemption_abort_callback(
    wallpaper_controller_modal_abort_cb_t callback, void *context)
{
    s_modal_preemption_abort_callback = callback;
    s_modal_preemption_abort_context = context;
    if (callback != NULL && s_modal_preemption_aborted) {
        callback(context);
    }
}

void wallpaper_controller_leave(void)
{
    const uint64_t visit_token = s_owned_visit_token;
    teardown_owned_visit(visit_token, true);
}

static void apply_state_message(const app_ui_msg_t *message)
{
    if (!wallpaper_app_state_valid(message)) {
        return;
    }
    const app_ui_wallpaper_state_t incoming = message->payload.wallpaper;
    if (!rebind_active_for(&incoming)) {
        if (s_modal_delete_close_pending ||
            s_modal_settlement_retry_timer != NULL) {
            reset_modal_preemption(false);
        } else {
            s_modal_preemption_aborted = false;
        }
    }
    if (
        navigation_promoted_visual_is_pending() &&
        incoming.exit_requested == 0U && incoming.page != 0U) {
        wallpaper_runtime_state_deferred(&s_runtime, message);
        s_state = incoming;
        s_state_sequence = message->sequence;
        s_state_seen = true;
        if (preview_snapshot().active) {
            preview_stop();
        }
        wallpaper_runtime_set_obscured(
            &s_runtime, management_obscured(&incoming));
        return;
    }
    wallpaper_runtime_state(&s_runtime, message);
    wallpaper_runtime_snapshot_t snapshot = {0};
    if (!wallpaper_runtime_snapshot(&s_runtime, &snapshot) ||
        snapshot.state_sequence != message->sequence) {
        return;
    }
    navigation_observe_accepted_state(
        message, (uint64_t)esp_timer_get_time() / 1000U);
    if (s_modal_delete_close_pending &&
        s_modal_delete_close_posted &&
        state_sequence_after(
            message->sequence,
            s_modal_delete_close_started_sequence) &&
        message->payload.wallpaper.delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED) {
        s_modal_delete_close_pending = false;
        s_modal_delete_close_posted = false;
        s_modal_delete_close_item_id = 0U;
        s_modal_delete_close_started_sequence = 0U;
    }
    wallpaper_runtime_set_obscured(
        &s_runtime, management_obscured(&snapshot.state));
    if (incoming.exit_requested != 0U || incoming.page == 0U) {
        const esp_err_t pop_result = s_exit_dispatched
            ? ESP_ERR_INVALID_STATE
            : lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_RIGHT);
        const bool navigated = pop_result == ESP_OK ||
            (pop_result == ESP_ERR_NOT_FOUND &&
             lv_lib_pm_goto_root_ex(
                 "launcher", LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK);
        if (!s_exit_dispatched && navigated) {
            wallpaper_runtime_set_cache_observer(
                &s_runtime, NULL, NULL);
            preview_stop();
            wallpaper_runtime_detach(&s_runtime);
            clean_view();
            s_rendered = false;
            s_exit_dispatched = true;
            deactivate_session();
        }
        return;
    }
    s_state = snapshot.state;
    s_state_sequence = snapshot.state_sequence;
    s_state_seen = true;
    s_exit_dispatched = false;
    if (rebind_active_for(&s_state) && preview_snapshot().active) {
        preview_stop();
    }
    if (!(
            rebind_active_for(&s_state) &&
            navigation_promoted_visual_is_pending())) {
        render();
    }
}

void wallpaper_controller_state(const app_ui_msg_t *message)
{
    if (!wallpaper_controller_visit_active() ||
        s_catalog_unavailable ||
        !wallpaper_app_state_valid(message)) {
        return;
    }
    if (!s_session_active) {
        return;
    }
    if (s_reentry_requires_newer) {
        if (!state_sequence_after(
                message->sequence,
                s_session_sequence_floor)) {
            return;
        }
        s_reentry_requires_newer = false;
    }
    if (s_state_seen &&
        !state_sequence_after(message->sequence, s_state_sequence)) {
        return;
    }
    if (
        rebind_active_for(&message->payload.wallpaper) &&
        !rebind_active_for(&s_state)) {
        wallpaper_controller_preempt_navigation(
            WALLPAPER_NAV_PREEMPT_REBIND_MODAL);
    }
    s_state = message->payload.wallpaper;
    s_state_sequence = message->sequence;
    s_state_seen = true;
    navigation_observe_accepted_state(
        message, (uint64_t)esp_timer_get_time() / 1000U);
    const app_ui_wallpaper_state_t *next =
        &message->payload.wallpaper;
    if (wallpaper_view_interaction_active() &&
        next->exit_requested == 0U && next->page != 0U) {
        s_deferred_state = *message;
        s_deferred_state_valid = true;
        wallpaper_runtime_state_deferred(&s_runtime, message);
        return;
    }
    s_deferred_state_valid = false;
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
    apply_state_message(message);
}

bool wallpaper_controller_render_icon(lv_obj_t *parent)
{
    return wallpaper_view_render_icon(parent);
}
