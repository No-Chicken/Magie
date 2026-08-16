#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "task_wallpaper.h"
#include "eebadge/events/wallpaper_navigation.h"

_Static_assert(APP_UI_MSG_VERSION == 12U,
               "Navigation state ABI must be v12");
_Static_assert(APP_UI_COMMAND_VERSION == 8U,
               "Navigation command ABI must be v8");
_Static_assert(sizeof(((app_ui_wallpaper_item_t *)0)->byte_length) ==
                   sizeof(uint32_t),
               "Wallpaper items carry byte length by value");

static app_ui_wallpaper_item_t item(uint32_t id, uint8_t media_kind)
{
    app_ui_wallpaper_item_t value = {
        .item_id = id,
        .kind = id >= UINT32_C(0x80000000)
                    ? APP_UI_WALLPAPER_ITEM_BUILT_IN
                    : APP_UI_WALLPAPER_ITEM_CUSTOM,
        .available = 1U,
        .media_kind = media_kind,
        .frame_count = 1U,
        .byte_length = id,
    };
    (void)snprintf(value.name, sizeof(value.name), "item-%lu",
                   (unsigned long)id);
    return value;
}

static app_ui_wallpaper_slot_t slot(uint16_t index, uint32_t id)
{
    return (app_ui_wallpaper_slot_t){
        .visible_index = index,
        .valid = 1U,
        .item = item(id, APP_UI_WALLPAPER_MEDIA_STATIC),
    };
}

static app_ui_wallpaper_carousel_state_t one_item_carousel(
    uint32_t revision, uint32_t id)
{
    const app_ui_wallpaper_slot_t only = slot(0U, id);
    return (app_ui_wallpaper_carousel_state_t){
        .catalog_revision = revision,
        .selected_item_id = id,
        .selected_visible_index = 0U,
        .total_count = 1U,
        .previous = only,
        .current = only,
        .next = only,
        .transition_target_item_id = id,
        .transition_target_visible_index = 0U,
    };
}

static app_ui_wallpaper_carousel_state_t three_item_carousel(void)
{
    return (app_ui_wallpaper_carousel_state_t){
        .catalog_revision = 9U,
        .selected_item_id = 32U,
        .selected_visible_index = 1U,
        .total_count = 3U,
        .previous = slot(0U, 31U),
        .current = slot(1U, 32U),
        .next = slot(2U, 33U),
        .transition_target_item_id = 32U,
        .transition_target_visible_index = 1U,
    };
}

static app_ui_msg_t handle_navigation_and_take(
    task_wallpaper_t *task, const app_ui_command_t *command,
    uint64_t now_ms)
{
    assert(task_wallpaper_handle_command(task, command, now_ms));
    app_ui_msg_t message = {0};
    assert(task_wallpaper_take_state(task, now_ms, &message));
    assert(message.type == APP_UI_STATE_WALLPAPER);
    return message;
}

static app_ui_command_t navigation_session_command(
    app_ui_command_type_t type, uint64_t session_epoch)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.payload.wallpaper_navigation_session.session_epoch =
        session_epoch;
    return command;
}

static app_ui_command_t nav_commit(
    uint64_t session, uint32_t sequence,
    uint32_t source, uint16_t source_index,
    uint32_t target, uint16_t target_index,
    int8_t direction, uint32_t revision)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT);
    command.sequence = sequence;
    command.payload.wallpaper_navigation =
        (app_ui_wallpaper_navigation_command_t){
            .session_epoch = session,
            .source_item_id = source,
            .target_item_id = target,
            .source_catalog_revision = revision,
            .source_visible_index = source_index,
            .target_visible_index = target_index,
            .direction = direction,
        };
    return command;
}

static void fill_slot(
    app_ui_wallpaper_slot_t *value,
    uint32_t item_id, uint16_t visible_index)
{
    memset(value, 0, sizeof(*value));
    value->valid = 1U;
    value->visible_index = visible_index;
    value->item.item_id = item_id;
    value->item.available = 1U;
    value->item.kind = APP_UI_WALLPAPER_ITEM_BUILT_IN;
    value->item.media_kind = APP_UI_WALLPAPER_MEDIA_STATIC;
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
        .requested_former_visible_index =
            request->selected_visible_index,
        .selected_visible_index = current_index,
        .replacement_visible_index = UINT16_MAX,
        .total_count = total,
        .custom_capacity = 8U,
        .normalization_reason =
            TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM,
    };
    fill_slot(&result.previous, previous,
              (uint16_t)((current_index + total - 1U) % total));
    fill_slot(&result.current, current, current_index);
    fill_slot(&result.next, next,
              (uint16_t)((current_index + 1U) % total));
    return result;
}

static uint32_t worker_queue_count(const task_wallpaper_t *task)
{
    return atomic_load_explicit(
               &task->worker_command_queue.head, memory_order_acquire) -
           atomic_load_explicit(
               &task->worker_command_queue.tail, memory_order_acquire);
}

static uint32_t worker_result_queue_count(const task_wallpaper_t *task)
{
    return atomic_load_explicit(
               &task->worker_result_queue.head, memory_order_acquire) -
           atomic_load_explicit(
               &task->worker_result_queue.tail, memory_order_acquire);
}

static void prepare_navigation_task(
    task_wallpaper_t *task, uint64_t session_epoch)
{
    task_wallpaper_init(task);
    const app_ui_wallpaper_carousel_state_t carousel =
        three_item_carousel();
    assert(wallpaper_state_set_carousel(&task->state, &carousel));
    atomic_store_explicit(&task->catalog_epoch, 1U, memory_order_release);
    atomic_store_explicit(&task->catalog_open, true, memory_order_release);
    atomic_store_explicit(&task->selected_item_id, 32U,
                          memory_order_release);
    task->state.navigation.projection =
        (app_ui_wallpaper_projection_state_t){
            .generation = 1U,
            .catalog_revision = 9U,
            .current_item_id = 32U,
            .current_visible_index = 1U,
            .status = APP_UI_WALLPAPER_PROJECTION_READY,
            .reason = APP_UI_WALLPAPER_NAV_REASON_NONE,
        };
    const app_ui_command_t begin = navigation_session_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN,
        session_epoch);
    assert(task_wallpaper_handle_command(task, &begin, 0U));
    app_ui_msg_t ignored = {0};
    assert(task_wallpaper_take_state(task, 0U, &ignored));
}

static task_wallpaper_worker_result_t normalized_worker_result(
    uint64_t epoch,
    const task_wallpaper_normalized_projection_result_t *projection)
{
    return (task_wallpaper_worker_result_t){
        .catalog_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_CATALOG,
        .payload.normalized_projection = *projection,
    };
}

static void assert_navigation_acceptance(
    const task_wallpaper_t *task, uint64_t session,
    uint32_t request_sequence, uint32_t digest,
    uint32_t target, uint16_t target_index,
    uint32_t selection_generation, uint32_t projection_generation,
    uint32_t worker_request_sequence)
{
    const app_ui_wallpaper_navigation_state_t *navigation =
        &task->state.navigation;
    assert(navigation->active_session_epoch == session);
    assert(navigation->selection.generation == selection_generation);
    assert(navigation->selection.item_id == target);
    assert(navigation->selection.catalog_revision == 9U);
    assert(navigation->selection.visible_index == target_index);
    assert(navigation->selection.reason ==
           APP_UI_WALLPAPER_SELECTION_NAVIGATION);
    assert(navigation->selection.reserved == 0U);
    assert(navigation->receipt.session_epoch == session);
    assert(navigation->receipt.request_sequence == request_sequence);
    assert(navigation->receipt.payload_digest == digest);
    assert(navigation->receipt.target_item_id == target);
    assert(navigation->receipt.observed_request_sequence == 0U);
    assert(navigation->receipt.observed_payload_digest == 0U);
    assert(navigation->receipt.target_visible_index == target_index);
    assert(navigation->receipt.direction == 1);
    assert(navigation->receipt.projecting == 1U);
    assert(navigation->receipt.result == APP_UI_WALLPAPER_NAV_ACCEPTED);
    assert(navigation->receipt.reason == APP_UI_WALLPAPER_NAV_REASON_NONE);
    assert(navigation->receipt.observed_reason ==
           APP_UI_WALLPAPER_NAV_REASON_NONE);
    assert(navigation->receipt.reserved == 0U);
    assert(navigation->projection.generation == projection_generation);
    assert(navigation->projection.navigation_request_sequence ==
           request_sequence);
    assert(navigation->projection.worker_request_sequence ==
           worker_request_sequence);
    assert(navigation->projection.catalog_revision == 9U);
    assert(navigation->projection.current_item_id == target);
    assert(navigation->projection.current_visible_index == target_index);
    assert(navigation->projection.status ==
           APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT);
    assert(navigation->projection.reason ==
           APP_UI_WALLPAPER_NAV_REASON_NONE);
}

static void assert_navigation_reserved_zero(
    const app_ui_wallpaper_navigation_state_t *navigation)
{
    assert(navigation->selection.reserved == 0U);
    assert(navigation->receipt.reserved == 0U);
    assert(navigation->query.reserved[0] == 0U);
    assert(navigation->query.reserved[1] == 0U);
}

static void test_navigation_session_and_status_scaffold(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);

    app_ui_command_t command = navigation_session_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN, 11U);
    app_ui_msg_t message = handle_navigation_and_take(
        &task, &command, 1U);
    const app_ui_wallpaper_navigation_state_t *navigation =
        &message.payload.wallpaper.navigation;
    assert(navigation->active_session_epoch == 11U);
    assert(navigation->receipt.result == APP_UI_WALLPAPER_NAV_NONE);
    assert(navigation->receipt.reason ==
           APP_UI_WALLPAPER_NAV_REASON_NONE);
    assert(navigation->receipt.observed_reason ==
           APP_UI_WALLPAPER_NAV_REASON_NONE);
    assert(navigation->receipt.target_visible_index == UINT16_MAX);
    assert(navigation->projection.status ==
           APP_UI_WALLPAPER_PROJECTION_NONE);
    assert(navigation->projection.reason ==
           APP_UI_WALLPAPER_NAV_REASON_NONE);
    assert(navigation->projection.current_visible_index == UINT16_MAX);
    assert(navigation->query.result == APP_UI_WALLPAPER_NAV_QUERY_NONE);
    assert(navigation->query.reason ==
           APP_UI_WALLPAPER_NAV_REASON_NONE);
    assert_navigation_reserved_zero(navigation);

    message = handle_navigation_and_take(&task, &command, 2U);
    assert(message.payload.wallpaper.navigation.active_session_epoch == 11U);

    command = navigation_session_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN, 10U);
    assert(!task_wallpaper_handle_command(&task, &command, 3U));
    assert(!task_wallpaper_take_state(&task, 3U, &message));
    command.payload.wallpaper_navigation_session.session_epoch = 0U;
    assert(!task_wallpaper_handle_command(&task, &command, 4U));
    assert(!task_wallpaper_take_state(&task, 4U, &message));

    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER,
        APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS);
    command.payload.wallpaper_navigation_status =
        (app_ui_wallpaper_navigation_status_command_t){
            .session_epoch = 11U,
            .request_sequence = 41U,
            .payload_digest = UINT32_C(0x1234),
            .query_nonce = 7U,
        };
    message = handle_navigation_and_take(&task, &command, 5U);
    navigation = &message.payload.wallpaper.navigation;
    assert(navigation->active_session_epoch == 11U);
    assert(navigation->query.session_epoch == 11U);
    assert(navigation->query.request_sequence == 41U);
    assert(navigation->query.requested_digest == UINT32_C(0x1234));
    assert(navigation->query.canonical_digest == 0U);
    assert(navigation->query.query_nonce == 7U);
    assert(navigation->query.result ==
           APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED);
    assert(navigation->query.reason ==
           APP_UI_WALLPAPER_NAV_REASON_NONE);
    assert(navigation->receipt.result == APP_UI_WALLPAPER_NAV_NONE);
    assert(navigation->projection.status ==
           APP_UI_WALLPAPER_PROJECTION_NONE);
    assert_navigation_reserved_zero(navigation);

    task.state.navigation.receipt =
        (app_ui_wallpaper_navigation_receipt_t){
            .session_epoch = 11U,
            .request_sequence = 41U,
            .payload_digest = UINT32_C(0x1234),
            .target_item_id = 101U,
            .target_visible_index = 1U,
            .direction = 1,
            .projecting = 1U,
            .result = APP_UI_WALLPAPER_NAV_ACCEPTED,
            .reason = APP_UI_WALLPAPER_NAV_REASON_NONE,
            .observed_reason = APP_UI_WALLPAPER_NAV_REASON_NONE,
            .reserved = 0U,
        };
    const app_ui_wallpaper_navigation_receipt_t canonical =
        task.state.navigation.receipt;
    message = handle_navigation_and_take(&task, &command, 6U);
    navigation = &message.payload.wallpaper.navigation;
    assert(navigation->query.result == APP_UI_WALLPAPER_NAV_QUERY_MATCH);
    assert(navigation->query.reason == APP_UI_WALLPAPER_NAV_REASON_NONE);
    assert(memcmp(&navigation->receipt, &canonical, sizeof(canonical)) == 0);

    command.payload.wallpaper_navigation_status.payload_digest =
        UINT32_C(0x5678);
    message = handle_navigation_and_take(&task, &command, 7U);
    navigation = &message.payload.wallpaper.navigation;
    assert(navigation->query.result ==
           APP_UI_WALLPAPER_NAV_QUERY_DIGEST_CONFLICT);
    assert(navigation->query.reason ==
           APP_UI_WALLPAPER_NAV_REASON_SEQUENCE_CONFLICT);
    assert(memcmp(&navigation->receipt, &canonical, sizeof(canonical)) == 0);

    command.payload.wallpaper_navigation_status.payload_digest =
        UINT32_C(0x1234);
    command.payload.wallpaper_navigation_status.session_epoch = 12U;
    message = handle_navigation_and_take(&task, &command, 8U);
    navigation = &message.payload.wallpaper.navigation;
    assert(navigation->query.result ==
           APP_UI_WALLPAPER_NAV_QUERY_SESSION_MISMATCH);
    assert(navigation->query.reason ==
           APP_UI_WALLPAPER_NAV_REASON_SESSION_MISMATCH);
    assert(memcmp(&navigation->receipt, &canonical, sizeof(canonical)) == 0);

    command.payload.wallpaper_navigation_status.session_epoch = 11U;
    command.payload.wallpaper_navigation_status.request_sequence = 42U;
    message = handle_navigation_and_take(&task, &command, 9U);
    navigation = &message.payload.wallpaper.navigation;
    assert(navigation->query.result ==
           APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED);
    assert(navigation->query.canonical_digest == UINT32_C(0x1234));
    assert(memcmp(&navigation->receipt, &canonical, sizeof(canonical)) == 0);

    command.payload.wallpaper_navigation_status.reserved[0] = 1U;
    assert(!task_wallpaper_handle_command(&task, &command, 10U));
    assert(!task_wallpaper_take_state(&task, 10U, &message));

    command = navigation_session_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END, 10U);
    assert(!task_wallpaper_handle_command(&task, &command, 11U));
    assert(!task_wallpaper_take_state(&task, 11U, &message));
    command.payload.wallpaper_navigation_session.session_epoch = 11U;
    message = handle_navigation_and_take(&task, &command, 12U);
    assert(message.payload.wallpaper.navigation.active_session_epoch == 0U);

    command = navigation_session_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN, 10U);
    assert(!task_wallpaper_handle_command(&task, &command, 13U));
    assert(!task_wallpaper_take_state(&task, 13U, &message));

    command = navigation_session_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN, 12U);
    message = handle_navigation_and_take(&task, &command, 14U);
    assert(message.payload.wallpaper.navigation.active_session_epoch == 12U);

    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT);
    command.sequence = 1U;
    command.payload.wallpaper_navigation =
        (app_ui_wallpaper_navigation_command_t){
            .session_epoch = 12U,
            .source_item_id = 1U,
            .target_item_id = 2U,
            .source_catalog_revision = 1U,
            .source_visible_index = 0U,
            .target_visible_index = 1U,
            .direction = 1,
        };
    assert(task_wallpaper_handle_command(&task, &command, 15U));
    assert(task_wallpaper_take_state(&task, 15U, &message));
    assert(message.payload.wallpaper.navigation.receipt.result ==
           APP_UI_WALLPAPER_NAV_REJECTED);
    assert(message.payload.wallpaper.navigation.receipt.reason !=
           APP_UI_WALLPAPER_NAV_REASON_NONE);
}

static task_wallpaper_worker_command_t accept_navigation(
    task_wallpaper_t *task, uint32_t sequence, uint64_t now_ms)
{
    const app_ui_command_t command = nav_commit(
        11U, sequence, 32U, 1U, 33U, 2U, 1, 9U);
    assert(task_wallpaper_handle_command(task, &command, now_ms));
    task_wallpaper_worker_command_t worker = {0};
    assert(task_wallpaper_take_worker_command(task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    return worker;
}

static app_ui_command_t navigation_status_command(
    uint64_t session, uint32_t request, uint32_t digest,
    uint32_t nonce)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER,
        APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS);
    command.payload.wallpaper_navigation_status =
        (app_ui_wallpaper_navigation_status_command_t){
            .session_epoch = session,
            .request_sequence = request,
            .payload_digest = digest,
            .query_nonce = nonce,
        };
    return command;
}

static task_wallpaper_worker_command_t degrade_navigation(
    task_wallpaper_t *task, uint32_t request_sequence)
{
    prepare_navigation_task(task, 11U);
    task_wallpaper_worker_command_t attempt = accept_navigation(
        task, request_sequence, 0U);
    assert(!task_wallpaper_tick(
        task, TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS - 1U));
    assert(task_wallpaper_tick(
        task, TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS));
    task_wallpaper_worker_command_t second = {0};
    assert(task_wallpaper_take_worker_command(task, &second));
    assert(second.request_sequence != attempt.request_sequence);
    assert(second.projection_generation == attempt.projection_generation);
    assert(second.navigation_request_sequence == request_sequence);
    assert(task_wallpaper_tick(
        task, TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS * 2U));
    task_wallpaper_worker_command_t third = {0};
    assert(task_wallpaper_take_worker_command(task, &third));
    assert(third.request_sequence != second.request_sequence);
    assert(third.projection_generation == attempt.projection_generation);
    assert(third.navigation_request_sequence == request_sequence);
    assert(task_wallpaper_tick(
        task, TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS * 3U));
    assert(task->state.navigation.receipt.result ==
           APP_UI_WALLPAPER_NAV_DEGRADED);
    assert(task->state.navigation.receipt.reason ==
           APP_UI_WALLPAPER_NAV_REASON_WORKER_TIMEOUT);
    assert(task->state.navigation.receipt.projecting == 0U);
    assert(task->state.navigation.projection.status ==
           APP_UI_WALLPAPER_PROJECTION_DEGRADED);
    assert(task->state.navigation.projection.reason ==
           APP_UI_WALLPAPER_NAV_REASON_WORKER_TIMEOUT);
    assert(task->navigation_projection_exhausted_worker_sequence ==
           third.request_sequence);
    assert(task->worker_request_sequence != third.request_sequence);
    return third;
}

static void test_navigation_commit_atomic_accept_and_worker_identity(void)
{
    task_wallpaper_t task;
    prepare_navigation_task(&task, 11U);
    const app_ui_wallpaper_committed_selection_t initial_selection =
        task.state.navigation.selection;
    const app_ui_wallpaper_projection_state_t initial_projection =
        task.state.navigation.projection;

    atomic_store_explicit(&task.worker_command_queue.head, 5U,
                          memory_order_release);
    atomic_store_explicit(&task.worker_command_queue.tail, 0U,
                          memory_order_release);
    const app_ui_command_t rejected = nav_commit(
        11U, 40U, 32U, 1U, 33U, 2U, 1, 9U);
    const uint32_t rejected_digest =
        app_wallpaper_navigation_payload_digest(
            &rejected.payload.wallpaper_navigation);
    assert(task_wallpaper_handle_command(&task, &rejected, 10U));
    assert(worker_queue_count(&task) == 5U);
    assert(memcmp(&task.state.navigation.selection, &initial_selection,
                  sizeof(initial_selection)) == 0);
    assert(memcmp(&task.state.navigation.projection, &initial_projection,
                  sizeof(initial_projection)) == 0);
    assert(task.state.navigation.receipt.request_sequence == 40U);
    assert(task.state.navigation.receipt.payload_digest == rejected_digest);
    assert(task.state.navigation.receipt.result ==
           APP_UI_WALLPAPER_NAV_REJECTED);
    assert(task.state.navigation.receipt.reason ==
           APP_UI_WALLPAPER_NAV_REASON_BUSY);
    assert(task.state.navigation.receipt.projecting == 0U);
    assert(task.state.carousel.selected_item_id == 32U);
    assert(task_wallpaper_selected_item_id(&task) == 32U);
    const app_ui_wallpaper_navigation_receipt_t rejected_receipt =
        task.state.navigation.receipt;
    assert(task_wallpaper_handle_command(&task, &rejected, 11U));
    assert(memcmp(&task.state.navigation.receipt, &rejected_receipt,
                  sizeof(rejected_receipt)) == 0);
    assert(worker_queue_count(&task) == 5U);
    const app_ui_command_t rejected_status = navigation_status_command(
        11U, 40U, rejected_digest, 1U);
    assert(task_wallpaper_handle_command(
        &task, &rejected_status, 12U));
    assert(task.state.navigation.query.result ==
           APP_UI_WALLPAPER_NAV_QUERY_MATCH);
    assert(task.state.navigation.query.reason ==
           APP_UI_WALLPAPER_NAV_REASON_BUSY);
    assert(memcmp(&task.state.navigation.receipt, &rejected_receipt,
                  sizeof(rejected_receipt)) == 0);

    atomic_store_explicit(&task.worker_command_queue.tail, 5U,
                          memory_order_release);
    const uint32_t before_count = worker_queue_count(&task);
    const app_ui_command_t accepted = nav_commit(
        11U, 41U, 32U, 1U, 33U, 2U, 1, 9U);
    const uint32_t digest = app_wallpaper_navigation_payload_digest(
        &accepted.payload.wallpaper_navigation);
    assert(task_wallpaper_handle_command(&task, &accepted, 20U));
    assert(worker_queue_count(&task) == before_count + 1U);
    assert(task.state.carousel.selected_item_id == 32U);
    assert(task_wallpaper_selected_item_id(&task) == 33U);
    assert_navigation_acceptance(
        &task, 11U, 41U, digest, 33U, 2U,
        initial_selection.generation + 1U,
        initial_projection.generation + 1U,
        task.state.navigation.projection.worker_request_sequence);

    task_wallpaper_worker_command_t worker = {0};
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.catalog_epoch == 1U);
    assert(worker.radio_epoch == 0U);
    assert(worker.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(worker.item_id == 33U);
    assert(worker.selected_visible_index == 2U);
    assert(worker.request_sequence ==
           task.state.navigation.projection.worker_request_sequence);
    assert(worker.projection_generation ==
           task.state.navigation.projection.generation);
    assert(worker.navigation_request_sequence == 41U);
    assert(!task_wallpaper_take_worker_command(&task, &worker));
}

static void test_navigation_duplicate_republish_and_digest_conflict(void)
{
    task_wallpaper_t task;
    prepare_navigation_task(&task, 11U);
    const app_ui_command_t accepted = nav_commit(
        11U, 41U, 32U, 1U, 33U, 2U, 1, 9U);
    const uint32_t digest = app_wallpaper_navigation_payload_digest(
        &accepted.payload.wallpaper_navigation);
    assert(task_wallpaper_handle_command(&task, &accepted, 10U));
    task_wallpaper_worker_command_t worker = {0};
    assert(task_wallpaper_take_worker_command(&task, &worker));
    const app_ui_wallpaper_committed_selection_t selection =
        task.state.navigation.selection;
    const app_ui_wallpaper_projection_state_t projection =
        task.state.navigation.projection;
    const app_ui_wallpaper_navigation_receipt_t canonical =
        task.state.navigation.receipt;
    app_ui_msg_t ignored = {0};
    assert(task_wallpaper_take_state(&task, 10U, &ignored));

    assert(task_wallpaper_handle_command(&task, &accepted, 11U));
    assert(task_wallpaper_take_state(&task, 11U, &ignored));
    assert(worker_queue_count(&task) == 0U);
    assert(memcmp(&task.state.navigation.selection, &selection,
                  sizeof(selection)) == 0);
    assert(memcmp(&task.state.navigation.projection, &projection,
                  sizeof(projection)) == 0);
    assert(memcmp(&task.state.navigation.receipt, &canonical,
                  sizeof(canonical)) == 0);

    const app_ui_command_t conflict = nav_commit(
        11U, 41U, 32U, 1U, 31U, 0U, -1, 9U);
    const uint32_t conflict_digest =
        app_wallpaper_navigation_payload_digest(
            &conflict.payload.wallpaper_navigation);
    assert(conflict_digest != digest);
    assert(task_wallpaper_handle_command(&task, &conflict, 12U));
    assert(worker_queue_count(&task) == 0U);
    assert(memcmp(&task.state.navigation.selection, &selection,
                  sizeof(selection)) == 0);
    assert(memcmp(&task.state.navigation.projection, &projection,
                  sizeof(projection)) == 0);
    const app_ui_wallpaper_navigation_receipt_t *receipt =
        &task.state.navigation.receipt;
    assert(receipt->session_epoch == canonical.session_epoch);
    assert(receipt->request_sequence == canonical.request_sequence);
    assert(receipt->payload_digest == canonical.payload_digest);
    assert(receipt->target_item_id == canonical.target_item_id);
    assert(receipt->target_visible_index == canonical.target_visible_index);
    assert(receipt->direction == canonical.direction);
    assert(receipt->projecting == canonical.projecting);
    assert(receipt->result == canonical.result);
    assert(receipt->reason == canonical.reason);
    assert(receipt->observed_request_sequence == 41U);
    assert(receipt->observed_payload_digest == conflict_digest);
    assert(receipt->observed_reason ==
           APP_UI_WALLPAPER_NAV_REASON_SEQUENCE_CONFLICT);
}

static void assert_receipt_core_equal(
    const app_ui_wallpaper_navigation_receipt_t *actual,
    const app_ui_wallpaper_navigation_receipt_t *expected)
{
    assert(actual->session_epoch == expected->session_epoch);
    assert(actual->request_sequence == expected->request_sequence);
    assert(actual->payload_digest == expected->payload_digest);
    assert(actual->target_item_id == expected->target_item_id);
    assert(actual->target_visible_index == expected->target_visible_index);
    assert(actual->direction == expected->direction);
    assert(actual->projecting == expected->projecting);
    assert(actual->result == expected->result);
    assert(actual->reason == expected->reason);
    assert(actual->reserved == expected->reserved);
}

static void test_invalid_duplicate_cannot_replay_canonical_receipt(void)
{
    for (uint8_t variant = 0U; variant < 3U; ++variant) {
        task_wallpaper_t task;
        prepare_navigation_task(&task, 11U);
        app_ui_command_t accepted = nav_commit(
            11U, 41U, 32U, 1U, 33U, 2U, 1, 9U);
        const uint32_t digest = app_wallpaper_navigation_payload_digest(
            &accepted.payload.wallpaper_navigation);
        assert(task_wallpaper_handle_command(&task, &accepted, 10U));
        task_wallpaper_worker_command_t worker = {0};
        assert(task_wallpaper_take_worker_command(&task, &worker));
        const app_ui_wallpaper_navigation_receipt_t canonical =
            task.state.navigation.receipt;

        app_ui_command_t malformed = accepted;
        if (variant == 0U) {
            malformed.payload.wallpaper_navigation.reserved[0] = 1U;
        } else if (variant == 1U) {
            malformed.version = APP_UI_COMMAND_VERSION - 1U;
        } else {
            malformed.size = (uint16_t)(sizeof(malformed) - 1U);
        }
        assert(task_wallpaper_handle_command(&task, &malformed, 11U));
        assert_receipt_core_equal(
            &task.state.navigation.receipt, &canonical);
        assert(task.state.navigation.receipt.observed_request_sequence ==
               accepted.sequence);
        assert(task.state.navigation.receipt.observed_payload_digest ==
               digest);
        assert(task.state.navigation.receipt.observed_reason ==
               APP_UI_WALLPAPER_NAV_REASON_INVALID_COMMAND);
        assert(worker_queue_count(&task) == 0U);
    }
}

static void test_busy_commit_observes_without_overwriting_accepted(void)
{
    task_wallpaper_t task;
    prepare_navigation_task(&task, 11U);
    const app_ui_command_t first = nav_commit(
        11U, 41U, 32U, 1U, 33U, 2U, 1, 9U);
    const uint32_t first_digest = app_wallpaper_navigation_payload_digest(
        &first.payload.wallpaper_navigation);
    assert(task_wallpaper_handle_command(&task, &first, 10U));
    task_wallpaper_worker_command_t first_load = {0};
    assert(task_wallpaper_take_worker_command(&task, &first_load));
    const app_ui_wallpaper_navigation_receipt_t accepted =
        task.state.navigation.receipt;
    const app_ui_wallpaper_committed_selection_t committed =
        task.state.navigation.selection;
    const app_ui_wallpaper_projection_state_t projection =
        task.state.navigation.projection;

    const app_ui_command_t busy = nav_commit(
        11U, 42U, 32U, 1U, 31U, 0U, -1, 9U);
    const uint32_t busy_digest = app_wallpaper_navigation_payload_digest(
        &busy.payload.wallpaper_navigation);
    assert(task_wallpaper_handle_command(&task, &busy, 11U));
    assert_receipt_core_equal(
        &task.state.navigation.receipt, &accepted);
    assert(task.state.navigation.receipt.observed_request_sequence == 42U);
    assert(task.state.navigation.receipt.observed_payload_digest ==
           busy_digest);
    assert(task.state.navigation.receipt.observed_reason ==
           APP_UI_WALLPAPER_NAV_REASON_BUSY);
    assert(memcmp(&task.state.navigation.selection, &committed,
                  sizeof(committed)) == 0);
    assert(memcmp(&task.state.navigation.projection, &projection,
                  sizeof(projection)) == 0);
    assert(worker_queue_count(&task) == 0U);

    const app_ui_command_t status = navigation_status_command(
        11U, 41U, first_digest, 2U);
    assert(task_wallpaper_handle_command(&task, &status, 12U));
    assert(task.state.navigation.query.result ==
           APP_UI_WALLPAPER_NAV_QUERY_MATCH);
    assert_receipt_core_equal(
        &task.state.navigation.receipt, &accepted);

    const task_wallpaper_normalized_projection_result_t normalized =
        normalized_ring(
            &first_load, 10U, 32U, 33U, 31U, 2U, 3U);
    const task_wallpaper_worker_result_t final =
        normalized_worker_result(first_load.catalog_epoch, &normalized);
    assert(task_wallpaper_enqueue_worker_result(&task, &final));
    assert(task_wallpaper_tick(&task, 13U));
    assert(task.state.navigation.receipt.request_sequence == 41U);
    assert(task.state.navigation.receipt.payload_digest == first_digest);
    assert(task.state.navigation.receipt.result ==
           APP_UI_WALLPAPER_NAV_APPLIED);
    assert(task.state.navigation.receipt.observed_request_sequence == 42U);
    assert(task.state.navigation.receipt.observed_reason ==
           APP_UI_WALLPAPER_NAV_REASON_BUSY);
}

static void test_new_commit_rejects_active_legacy_transition(void)
{
    task_wallpaper_t task;
    prepare_navigation_task(&task, 11U);
    const app_ui_command_t legacy = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_NEXT_PAGE);
    assert(task_wallpaper_handle_command(&task, &legacy, 10U));
    assert(task.state.carousel.transition_active == 1U);
    const app_ui_wallpaper_committed_selection_t committed =
        task.state.navigation.selection;
    const app_ui_wallpaper_projection_state_t projection =
        task.state.navigation.projection;
    const app_ui_wallpaper_carousel_state_t carousel = task.state.carousel;
    const uint32_t selected = task_wallpaper_selected_item_id(&task);
    const uint32_t queue_count = worker_queue_count(&task);

    const app_ui_command_t commit = nav_commit(
        11U, 51U, 32U, 1U, 33U, 2U, 1, 9U);
    assert(task_wallpaper_handle_command(&task, &commit, 11U));
    assert(task.state.navigation.receipt.result ==
           APP_UI_WALLPAPER_NAV_REJECTED);
    assert(task.state.navigation.receipt.reason ==
           APP_UI_WALLPAPER_NAV_REASON_BUSY);
    assert(memcmp(&task.state.navigation.selection, &committed,
                  sizeof(committed)) == 0);
    assert(memcmp(&task.state.navigation.projection, &projection,
                  sizeof(projection)) == 0);
    assert(memcmp(&task.state.carousel, &carousel, sizeof(carousel)) == 0);
    assert(task_wallpaper_selected_item_id(&task) == selected);
    assert(worker_queue_count(&task) == queue_count);
}

static void test_navigation_rejection_matrix_without_selection_mutation(void)
{
    enum rejection_case {
        ZERO_SESSION,
        OLD_SESSION,
        ZERO_SEQUENCE,
        BAD_RESERVED,
        DIRECTION_ZERO,
        DIRECTION_TWO,
        STALE_SOURCE_ID,
        STALE_SOURCE_INDEX,
        STALE_REVISION,
        NON_MODULO_TARGET,
        DELETE_BUSY,
        IO_BUSY,
        PROJECTION_BUSY,
        WORKER_QUEUE_FULL,
        REJECTION_CASE_COUNT,
    };
    for (int value = ZERO_SESSION; value < REJECTION_CASE_COUNT; ++value) {
        task_wallpaper_t task;
        prepare_navigation_task(&task, 11U);
        app_ui_command_t command = nav_commit(
            11U, 100U + (uint32_t)value,
            32U, 1U, 33U, 2U, 1, 9U);
        app_ui_wallpaper_navigation_reason_t expected =
            APP_UI_WALLPAPER_NAV_REASON_INVALID_COMMAND;
        if (value == ZERO_SESSION) {
            command.payload.wallpaper_navigation.session_epoch = 0U;
            expected = APP_UI_WALLPAPER_NAV_REASON_SESSION_MISMATCH;
        } else if (value == OLD_SESSION) {
            command.payload.wallpaper_navigation.session_epoch = 10U;
            expected = APP_UI_WALLPAPER_NAV_REASON_SESSION_MISMATCH;
        } else if (value == ZERO_SEQUENCE) {
            command.sequence = 0U;
        } else if (value == BAD_RESERVED) {
            command.payload.wallpaper_navigation.reserved[3] = 1U;
        } else if (value == DIRECTION_ZERO) {
            command.payload.wallpaper_navigation.direction = 0;
        } else if (value == DIRECTION_TWO) {
            command.payload.wallpaper_navigation.direction = 2;
        } else if (value == STALE_SOURCE_ID) {
            command.payload.wallpaper_navigation.source_item_id = 31U;
            expected = APP_UI_WALLPAPER_NAV_REASON_STALE_SOURCE;
        } else if (value == STALE_SOURCE_INDEX) {
            command.payload.wallpaper_navigation.source_visible_index = 0U;
            expected = APP_UI_WALLPAPER_NAV_REASON_STALE_SOURCE;
        } else if (value == STALE_REVISION) {
            command.payload.wallpaper_navigation.source_catalog_revision =
                8U;
            expected = APP_UI_WALLPAPER_NAV_REASON_STALE_SOURCE;
        } else if (value == NON_MODULO_TARGET) {
            command.payload.wallpaper_navigation.target_item_id = 31U;
            command.payload.wallpaper_navigation.target_visible_index = 0U;
            expected = APP_UI_WALLPAPER_NAV_REASON_STALE_SOURCE;
        } else if (value == DELETE_BUSY) {
            task.delete_state = APP_UI_WALLPAPER_DELETE_REVEALED;
            expected = APP_UI_WALLPAPER_NAV_REASON_DELETE_BUSY;
        } else if (value == IO_BUSY) {
            atomic_store_explicit(
                &task.io_owner, TASK_WALLPAPER_IO_OWNER_TRANSFER,
                memory_order_release);
            expected = APP_UI_WALLPAPER_NAV_REASON_BUSY;
        } else if (value == PROJECTION_BUSY) {
            task.state.navigation.projection.status =
                APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT;
            expected = APP_UI_WALLPAPER_NAV_REASON_BUSY;
        } else if (value == WORKER_QUEUE_FULL) {
            atomic_store_explicit(&task.worker_command_queue.head, 5U,
                                  memory_order_release);
            expected = APP_UI_WALLPAPER_NAV_REASON_BUSY;
        }
        const app_ui_wallpaper_committed_selection_t selection =
            task.state.navigation.selection;
        const app_ui_wallpaper_projection_state_t projection =
            task.state.navigation.projection;
        const app_ui_wallpaper_carousel_state_t carousel =
            task.state.carousel;
        const uint32_t selected = task_wallpaper_selected_item_id(&task);
        const uint32_t queue_count = worker_queue_count(&task);
        const uint32_t digest = app_wallpaper_navigation_payload_digest(
            &command.payload.wallpaper_navigation);
        assert(task_wallpaper_handle_command(&task, &command, 20U));
        assert(memcmp(&task.state.navigation.selection, &selection,
                      sizeof(selection)) == 0);
        assert(memcmp(&task.state.navigation.projection, &projection,
                      sizeof(projection)) == 0);
        assert(memcmp(&task.state.carousel, &carousel,
                      sizeof(carousel)) == 0);
        assert(task_wallpaper_selected_item_id(&task) == selected);
        assert(worker_queue_count(&task) == queue_count);
        assert(task.state.navigation.receipt.session_epoch ==
               command.payload.wallpaper_navigation.session_epoch);
        assert(task.state.navigation.receipt.request_sequence ==
               command.sequence);
        assert(task.state.navigation.receipt.payload_digest == digest);
        assert(task.state.navigation.receipt.result ==
               APP_UI_WALLPAPER_NAV_REJECTED);
        assert(task.state.navigation.receipt.reason == expected);
        assert(task.state.navigation.receipt.projecting == 0U);
    }
}

static void test_navigation_projection_deadline_1499_1500_and_three_attempts(void)
{
    task_wallpaper_t at_deadline;
    prepare_navigation_task(&at_deadline, 11U);
    const task_wallpaper_worker_command_t first =
        accept_navigation(&at_deadline, 51U, 0U);
    assert(!task_wallpaper_tick(
        &at_deadline, TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS - 1U));
    task_wallpaper_normalized_projection_result_t projection =
        normalized_ring(&first, 10U, 32U, 33U, 31U, 2U, 3U);
    task_wallpaper_worker_result_t result = normalized_worker_result(
        first.catalog_epoch, &projection);
    assert(task_wallpaper_enqueue_worker_result(&at_deadline, &result));
    assert(task_wallpaper_tick(
        &at_deadline, TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS));
    assert(at_deadline.state.navigation.receipt.result ==
           APP_UI_WALLPAPER_NAV_APPLIED);
    assert(at_deadline.state.navigation.receipt.projecting == 0U);
    assert(at_deadline.state.navigation.projection.status ==
           APP_UI_WALLPAPER_PROJECTION_READY);
    assert(at_deadline.state.carousel.current.item.item_id == 33U);
    assert(worker_queue_count(&at_deadline) == 0U);

    task_wallpaper_t exhausted;
    const task_wallpaper_worker_command_t third =
        degrade_navigation(&exhausted, 52U);
    assert(exhausted.navigation_projection_attempts ==
           TASK_WALLPAPER_NAV_PROJECTION_MAX_ATTEMPTS);
    assert(exhausted.state.navigation.selection.item_id == 33U);
    assert(task_wallpaper_selected_item_id(&exhausted) == 33U);
    projection = normalized_ring(
        &third, 10U, 32U, 33U, 31U, 2U, 3U);
    result = normalized_worker_result(third.catalog_epoch, &projection);
    assert(task_wallpaper_enqueue_worker_result(&exhausted, &result));
    assert(!task_wallpaper_tick(
        &exhausted,
        TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS * 3U + 1U));
    assert(exhausted.state.navigation.receipt.result ==
           APP_UI_WALLPAPER_NAV_DEGRADED);
    assert(exhausted.state.navigation.projection.status ==
           APP_UI_WALLPAPER_PROJECTION_DEGRADED);
}

static void test_navigation_degraded_receipt_is_immutable_during_repair(void)
{
    task_wallpaper_t task;
    (void)degrade_navigation(&task, 61U);
    const app_ui_wallpaper_navigation_receipt_t receipt =
        task.state.navigation.receipt;
    const uint32_t selection_generation =
        task.state.navigation.selection.generation;
    const uint32_t degraded_projection_generation =
        task.state.navigation.projection.generation;
    app_ui_command_t request = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    assert(task_wallpaper_handle_command(&task, &request, 5000U));
    task_wallpaper_worker_command_t repair = {0};
    assert(task_wallpaper_take_worker_command(&task, &repair));
    assert(repair.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(repair.item_id == 33U);
    assert(repair.selected_visible_index == 2U);
    assert(repair.navigation_request_sequence == 0U);
    assert(repair.projection_generation != degraded_projection_generation);
    assert(task.state.navigation.projection.status ==
           APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT);
    assert(memcmp(&task.state.navigation.receipt, &receipt,
                  sizeof(receipt)) == 0);

    const task_wallpaper_normalized_projection_result_t projection =
        normalized_ring(&repair, 10U, 32U, 33U, 31U, 2U, 3U);
    const task_wallpaper_worker_result_t result =
        normalized_worker_result(repair.catalog_epoch, &projection);
    assert(task_wallpaper_enqueue_worker_result(&task, &result));
    assert(task_wallpaper_tick(&task, 5001U));
    assert(task.state.navigation.projection.status ==
           APP_UI_WALLPAPER_PROJECTION_READY);
    assert(task.state.navigation.projection.generation ==
           repair.projection_generation);
    assert(task.state.navigation.selection.generation ==
           selection_generation);
    assert(memcmp(&task.state.navigation.receipt, &receipt,
                  sizeof(receipt)) == 0);
}

static void test_navigation_status_before_and_after_terminal_repair(void)
{
    task_wallpaper_t task;
    (void)degrade_navigation(&task, 71U);
    const app_ui_wallpaper_navigation_receipt_t receipt =
        task.state.navigation.receipt;
    app_ui_command_t status = navigation_status_command(
        11U, receipt.request_sequence, receipt.payload_digest, 1U);
    assert(task_wallpaper_handle_command(&task, &status, 5000U));
    const app_ui_wallpaper_navigation_query_state_t before =
        task.state.navigation.query;
    assert(before.result == APP_UI_WALLPAPER_NAV_QUERY_MATCH);
    assert(before.reason == APP_UI_WALLPAPER_NAV_REASON_WORKER_TIMEOUT);
    assert(before.canonical_digest == receipt.payload_digest);
    assert(memcmp(&task.state.navigation.receipt, &receipt,
                  sizeof(receipt)) == 0);

    app_ui_command_t request = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    assert(task_wallpaper_handle_command(&task, &request, 5001U));
    task_wallpaper_worker_command_t repair = {0};
    assert(task_wallpaper_take_worker_command(&task, &repair));
    const task_wallpaper_normalized_projection_result_t projection =
        normalized_ring(&repair, 10U, 32U, 33U, 31U, 2U, 3U);
    const task_wallpaper_worker_result_t result =
        normalized_worker_result(repair.catalog_epoch, &projection);
    assert(task_wallpaper_enqueue_worker_result(&task, &result));
    assert(task_wallpaper_tick(&task, 5002U));

    status.payload.wallpaper_navigation_status.query_nonce = 2U;
    assert(task_wallpaper_handle_command(&task, &status, 5003U));
    const app_ui_wallpaper_navigation_query_state_t after =
        task.state.navigation.query;
    assert(after.session_epoch == before.session_epoch);
    assert(after.request_sequence == before.request_sequence);
    assert(after.requested_digest == before.requested_digest);
    assert(after.canonical_digest == before.canonical_digest);
    assert(after.result == before.result);
    assert(after.reason == before.reason);
    assert(after.query_nonce == 2U);
    assert(memcmp(&task.state.navigation.receipt, &receipt,
                  sizeof(receipt)) == 0);
}

static task_wallpaper_normalized_projection_result_t replacement_ring(
    const task_wallpaper_worker_command_t *request, uint32_t revision,
    uint32_t previous, uint32_t current, uint32_t next,
    uint16_t current_index, uint16_t total,
    task_wallpaper_normalization_reason_t reason)
{
    task_wallpaper_normalized_projection_result_t result =
        normalized_ring(request, revision, previous, current, next,
                        current_index, total);
    assert(reason ==
               TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX ||
           reason == TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX);
    result.normalization_reason = (uint8_t)reason;
    result.replacement_item_id = current;
    result.replacement_visible_index = current_index;
    return result;
}

static task_wallpaper_normalized_projection_result_t empty_projection(
    const task_wallpaper_worker_command_t *request, uint32_t revision)
{
    return (task_wallpaper_normalized_projection_result_t){
        .worker_request_sequence = request->request_sequence,
        .projection_generation = request->projection_generation,
        .validated_catalog_revision = revision,
        .requested_item_id = request->item_id,
        .requested_former_visible_index =
            request->selected_visible_index,
        .selected_visible_index = UINT16_MAX,
        .replacement_visible_index = UINT16_MAX,
        .normalization_reason = TASK_WALLPAPER_NORMALIZATION_EMPTY,
    };
}

static task_wallpaper_worker_command_t start_phase_projection(
    task_wallpaper_t *task, uint8_t phase)
{
    if (phase == 0U) {
        prepare_navigation_task(task, 11U);
        return (task_wallpaper_worker_command_t){0};
    }
    if (phase == 1U) {
        prepare_navigation_task(task, 11U);
        return accept_navigation(task, 81U, 0U);
    }
    return degrade_navigation(task, 82U);
}

static task_wallpaper_worker_command_t invalidate_and_take_projection(
    task_wallpaper_t *task,
    task_wallpaper_catalog_invalidation_reason_t reason,
    uint32_t revision, uint64_t now_ms)
{
    const task_wallpaper_worker_result_t invalidated = {
        .catalog_epoch = task_wallpaper_catalog_epoch(task),
        .type = TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED,
        .payload.catalog_invalidation = {
            .reason = reason,
            .catalog_revision = revision,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(task, &invalidated));
    assert(task_wallpaper_tick(task, now_ms));
    task_wallpaper_worker_command_t request = {0};
    assert(task_wallpaper_take_worker_command(task, &request));
    assert(request.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    return request;
}

static void test_invalidation_identity_survives_none_accepted_degraded(void)
{
    for (uint8_t phase = 0U; phase < 3U; ++phase) {
        task_wallpaper_t task;
        (void)start_phase_projection(&task, phase);
        const uint32_t selected =
            task.state.navigation.selection.item_id;
        const uint32_t generation =
            task.state.navigation.selection.generation;
        const app_ui_wallpaper_navigation_receipt_t receipt =
            task.state.navigation.receipt;
        const uint32_t projection_generation =
            task.state.navigation.projection.generation;
        const uint64_t now_ms = phase == 1U ? 100U : 5000U;
        const task_wallpaper_worker_command_t refresh =
            invalidate_and_take_projection(
                &task,
                TASK_WALLPAPER_CATALOG_INVALIDATED_COMMIT,
                10U, now_ms);
        assert(refresh.item_id == selected);
        assert(refresh.navigation_request_sequence ==
               (phase == 1U ? 81U : 0U));
        if (phase == 1U) {
            assert(refresh.projection_generation == projection_generation);
        } else {
            assert(refresh.projection_generation != projection_generation);
        }
        const task_wallpaper_normalized_projection_result_t normalized =
            selected == 32U
                ? normalized_ring(
                      &refresh, 10U, 33U, 32U, 31U, 0U, 3U)
                : normalized_ring(
                      &refresh, 10U, 32U, 33U, 31U, 1U, 3U);
        const task_wallpaper_worker_result_t result =
            normalized_worker_result(refresh.catalog_epoch, &normalized);
        assert(task_wallpaper_enqueue_worker_result(&task, &result));
        assert(task_wallpaper_tick(&task, now_ms + 1U));
        assert(task.state.navigation.selection.item_id == selected);
        assert(task.state.navigation.selection.generation == generation);
        assert(task.state.navigation.selection.catalog_revision == 10U);
        assert(task.state.navigation.selection.visible_index ==
               (selected == 32U ? 0U : 1U));
        assert(task.state.navigation.selection.reason ==
               APP_UI_WALLPAPER_SELECTION_REORDER);
        assert(task.state.navigation.projection.status ==
               APP_UI_WALLPAPER_PROJECTION_READY);
        assert(task.state.navigation.projection.current_item_id == selected);
        if (phase == 0U) {
            assert(task.state.navigation.receipt.result ==
                   APP_UI_WALLPAPER_NAV_NONE);
        } else if (phase == 1U) {
            assert(task.state.navigation.receipt.result ==
                   APP_UI_WALLPAPER_NAV_APPLIED);
            assert(task.state.navigation.receipt.projecting == 0U);
        } else {
            assert(memcmp(&task.state.navigation.receipt, &receipt,
                          sizeof(receipt)) == 0);
        }
    }
}

static void test_invalidation_replacement_none_accepted_degraded(void)
{
    for (uint8_t phase = 0U; phase < 3U; ++phase) {
        task_wallpaper_t task;
        (void)start_phase_projection(&task, phase);
        const uint32_t generation =
            task.state.navigation.selection.generation;
        const app_ui_wallpaper_navigation_receipt_t receipt =
            task.state.navigation.receipt;
        const uint64_t now_ms = phase == 1U ? 100U : 5000U;
        task_wallpaper_worker_command_t refresh =
            invalidate_and_take_projection(
                &task,
                TASK_WALLPAPER_CATALOG_INVALIDATED_RESERVE_EVICTION,
                11U, now_ms);
        task_wallpaper_normalized_projection_result_t normalized =
            replacement_ring(
                &refresh, 11U, 32U, 31U, 30U,
                refresh.selected_visible_index < 3U
                    ? refresh.selected_visible_index : 2U,
                3U,
                refresh.selected_visible_index < 3U
                    ? TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX
                    : TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX);
        const task_wallpaper_worker_result_t result =
            normalized_worker_result(refresh.catalog_epoch, &normalized);
        assert(task_wallpaper_enqueue_worker_result(&task, &result));
        assert(task_wallpaper_tick(&task, now_ms + 1U));
        assert(task.state.navigation.selection.item_id == 31U);
        assert(task.state.navigation.selection.generation == generation + 1U);
        assert(task.state.navigation.selection.reason ==
               APP_UI_WALLPAPER_SELECTION_RESERVE_EVICTION);
        assert(task_wallpaper_selected_item_id(&task) == 31U);
        if (phase == 0U) {
            assert(task.state.navigation.receipt.result ==
                   APP_UI_WALLPAPER_NAV_NONE);
            assert(task.state.navigation.projection.status ==
                   APP_UI_WALLPAPER_PROJECTION_READY);
        } else if (phase == 1U) {
            assert(task.state.navigation.receipt.result ==
                   APP_UI_WALLPAPER_NAV_DEGRADED);
            assert(task.state.navigation.receipt.reason ==
                   APP_UI_WALLPAPER_NAV_REASON_TARGET_REPLACED);
            assert(task.state.navigation.receipt.projecting == 0U);
            task_wallpaper_worker_command_t replacement = {0};
            assert(task_wallpaper_take_worker_command(&task, &replacement));
            assert(replacement.item_id == 31U);
            assert(replacement.navigation_request_sequence == 0U);
            normalized = normalized_ring(
                &replacement, 11U, 32U, 31U, 30U,
                replacement.selected_visible_index, 3U);
            const task_wallpaper_worker_result_t repaired =
                normalized_worker_result(
                    replacement.catalog_epoch, &normalized);
            assert(task_wallpaper_enqueue_worker_result(&task, &repaired));
            assert(task_wallpaper_tick(&task, now_ms + 2U));
            assert(task.state.navigation.projection.status ==
                   APP_UI_WALLPAPER_PROJECTION_READY);
            assert(task.state.navigation.receipt.result ==
                   APP_UI_WALLPAPER_NAV_DEGRADED);
            assert(task.state.navigation.receipt.reason ==
                   APP_UI_WALLPAPER_NAV_REASON_TARGET_REPLACED);
        } else {
            assert(memcmp(&task.state.navigation.receipt, &receipt,
                          sizeof(receipt)) == 0);
            assert(task.state.navigation.projection.status ==
                   APP_UI_WALLPAPER_PROJECTION_READY);
        }
    }
}

static void test_invalidation_delete_factory_reset_and_malformed_results(void)
{
    task_wallpaper_t deleted;
    prepare_navigation_task(&deleted, 11U);
    const uint32_t delete_generation =
        deleted.state.navigation.selection.generation;
    deleted.delete_state = APP_UI_WALLPAPER_DELETE_PENDING;
    deleted.pending_delete_item_id = 32U;
    deleted.state.delete_visible_index = 1U;
    atomic_store_explicit(
        &deleted.io_owner, TASK_WALLPAPER_IO_OWNER_DELETE,
        memory_order_release);
    const task_wallpaper_worker_result_t delete_ok = {
        .catalog_epoch = task_wallpaper_catalog_epoch(&deleted),
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = 32U,
            .result = TASK_WALLPAPER_DELETE_RESULT_OK,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&deleted, &delete_ok));
    assert(task_wallpaper_tick(&deleted, 100U));
    task_wallpaper_worker_command_t delete_refresh = {0};
    assert(task_wallpaper_take_worker_command(&deleted, &delete_refresh));
    task_wallpaper_normalized_projection_result_t normalized =
        replacement_ring(
            &delete_refresh, 12U, 33U, 31U, 30U, 1U, 3U,
            TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX);
    task_wallpaper_worker_result_t result = normalized_worker_result(
        delete_refresh.catalog_epoch, &normalized);
    assert(task_wallpaper_enqueue_worker_result(&deleted, &result));
    assert(task_wallpaper_tick(&deleted, 101U));
    assert(deleted.state.navigation.selection.item_id == 31U);
    assert(deleted.state.navigation.selection.generation ==
           delete_generation + 1U);
    assert(deleted.state.navigation.selection.reason ==
           APP_UI_WALLPAPER_SELECTION_DELETE_REPLACEMENT);
    assert(deleted.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(task_wallpaper_io_owner(&deleted) ==
           TASK_WALLPAPER_IO_OWNER_IDLE);

    for (uint8_t phase = 0U; phase < 3U; ++phase) {
        task_wallpaper_t reset;
        (void)start_phase_projection(&reset, phase);
        const uint32_t generation =
            reset.state.navigation.selection.generation;
        const app_ui_wallpaper_navigation_receipt_t receipt =
            reset.state.navigation.receipt;
        const uint64_t now_ms = phase == 1U ? 100U : 5000U;
        task_wallpaper_worker_command_t reset_refresh =
            invalidate_and_take_projection(
                &reset,
                TASK_WALLPAPER_CATALOG_INVALIDATED_FACTORY_RESET,
                13U, now_ms);
        assert(reset_refresh.item_id == 0U);
        assert(reset_refresh.selected_visible_index == UINT16_MAX);
        normalized = replacement_ring(
            &reset_refresh, 13U,
            UINT32_C(0x80000002), UINT32_C(0x80000001),
            UINT32_C(0x80000002), 1U, 2U,
            TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX);
        result = normalized_worker_result(
            reset_refresh.catalog_epoch, &normalized);
        assert(task_wallpaper_enqueue_worker_result(&reset, &result));
        assert(task_wallpaper_tick(&reset, now_ms + 1U));
        assert(reset.state.navigation.selection.item_id ==
               UINT32_C(0x80000001));
        assert(reset.state.navigation.selection.generation == generation + 1U);
        assert(reset.state.navigation.selection.reason ==
               APP_UI_WALLPAPER_SELECTION_FACTORY_RESET);
        if (phase == 1U) {
            assert(reset.state.navigation.receipt.result ==
                   APP_UI_WALLPAPER_NAV_DEGRADED);
            assert(reset.state.navigation.receipt.reason ==
                   APP_UI_WALLPAPER_NAV_REASON_FACTORY_RESET);
        } else if (phase == 2U) {
            assert(memcmp(&reset.state.navigation.receipt, &receipt,
                          sizeof(receipt)) == 0);
        } else {
            assert(reset.state.navigation.receipt.result ==
                   APP_UI_WALLPAPER_NAV_NONE);
        }
    }

    task_wallpaper_t malformed;
    prepare_navigation_task(&malformed, 11U);
    task_wallpaper_worker_command_t attempt =
        accept_navigation(&malformed, 91U, 0U);
    const uint32_t generation =
        malformed.state.navigation.selection.generation;
    for (uint8_t failure = 0U;
         failure < TASK_WALLPAPER_NAV_PROJECTION_MAX_ATTEMPTS;
         ++failure) {
        normalized = normalized_ring(
            &attempt, 14U, 32U, 33U, 31U, 2U, 3U);
        if (failure == 0U) {
            normalized.current.item.item_id = UINT32_C(9999);
        } else if (failure == 1U) {
            normalized.projection_generation += 1U;
        } else {
            normalized.reserved = 1U;
        }
        result = normalized_worker_result(attempt.catalog_epoch, &normalized);
        assert(task_wallpaper_enqueue_worker_result(&malformed, &result));
        assert(task_wallpaper_tick(&malformed, 200U + failure));
        assert(malformed.state.navigation.selection.item_id == 33U);
        assert(malformed.state.navigation.selection.generation == generation);
        assert(malformed.state.carousel.current.item.item_id == 32U);
        if (failure + 1U <
            TASK_WALLPAPER_NAV_PROJECTION_MAX_ATTEMPTS) {
            task_wallpaper_worker_command_t next = {0};
            assert(task_wallpaper_take_worker_command(&malformed, &next));
            assert(next.request_sequence != attempt.request_sequence);
            assert(next.projection_generation ==
                   attempt.projection_generation);
            attempt = next;
        }
    }
    assert(malformed.state.navigation.receipt.result ==
           APP_UI_WALLPAPER_NAV_DEGRADED);
    assert(malformed.state.navigation.receipt.reason ==
           APP_UI_WALLPAPER_NAV_REASON_WORKER_TIMEOUT);
    assert(malformed.state.navigation.projection.status ==
           APP_UI_WALLPAPER_PROJECTION_DEGRADED);

    task_wallpaper_t empty;
    prepare_navigation_task(&empty, 11U);
    task_wallpaper_worker_command_t reset_refresh =
        invalidate_and_take_projection(
            &empty,
            TASK_WALLPAPER_CATALOG_INVALIDATED_FACTORY_RESET,
            15U, 5000U);
    normalized = empty_projection(&reset_refresh, 15U);
    result = normalized_worker_result(reset_refresh.catalog_epoch, &normalized);
    assert(task_wallpaper_enqueue_worker_result(&empty, &result));
    assert(task_wallpaper_tick(&empty, 5001U));
    assert(empty.state.navigation.selection.item_id == 0U);
    assert(empty.state.navigation.selection.visible_index == UINT16_MAX);
    assert(empty.state.carousel.total_count == 0U);
    assert(empty.state.carousel.current.valid == 0U);
}

static void test_normalization_reason_index_contract(void)
{
    for (uint8_t variant = 0U; variant < 2U; ++variant) {
        task_wallpaper_t task;
        prepare_navigation_task(&task, 11U);
        const task_wallpaper_worker_command_t request =
            accept_navigation(&task, 61U + variant, 100U);
        const app_ui_wallpaper_committed_selection_t committed =
            task.state.navigation.selection;
        const app_ui_wallpaper_carousel_state_t projected =
            task.state.carousel;
        task_wallpaper_normalized_projection_result_t forged =
            variant == 0U
                ? replacement_ring(
                      &request, 10U, 30U, 31U, 32U, 0U, 3U,
                      TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX)
                : replacement_ring(
                      &request, 10U, 32U, 30U, 31U, 2U, 3U,
                      TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX);
        const task_wallpaper_worker_result_t result =
            normalized_worker_result(request.catalog_epoch, &forged);
        assert(task_wallpaper_enqueue_worker_result(&task, &result));
        assert(task_wallpaper_tick(&task, 101U));
        assert(memcmp(&task.state.navigation.selection, &committed,
                      sizeof(committed)) == 0);
        assert(memcmp(&task.state.carousel, &projected,
                      sizeof(projected)) == 0);
        assert(task.state.navigation.receipt.result ==
               APP_UI_WALLPAPER_NAV_ACCEPTED);
        task_wallpaper_worker_command_t retry = {0};
        assert(task_wallpaper_take_worker_command(&task, &retry));
        assert(retry.request_sequence != request.request_sequence);
        assert(retry.projection_generation ==
               request.projection_generation);
        assert(retry.item_id == request.item_id);
        assert(retry.selected_visible_index ==
               request.selected_visible_index);
    }
}

static void test_projection_deadline_drains_current_final_behind_backlog(void)
{
    task_wallpaper_t task;
    prepare_navigation_task(&task, 11U);
    assert(task_wallpaper_configure_result_drain_limit(&task, 2U));
    const task_wallpaper_worker_command_t request =
        accept_navigation(&task, 71U, 0U);
    assert(!task_wallpaper_tick(
        &task, TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS - 1U));
    assert(task.state.navigation.receipt.result ==
           APP_UI_WALLPAPER_NAV_ACCEPTED);

    for (uint32_t sequence = 1U; sequence <= 2U; ++sequence) {
        const task_wallpaper_worker_result_t unrelated = {
            .catalog_epoch = request.catalog_epoch,
            .type = TASK_WALLPAPER_RESULT_PLAYBACK_GATE,
            .payload.playback_gate = {
                .item_id = 900U + sequence,
                .request_sequence = sequence,
                .allowed = false,
            },
        };
        assert(task_wallpaper_enqueue_worker_result(&task, &unrelated));
    }
    const task_wallpaper_normalized_projection_result_t normalized =
        normalized_ring(
            &request, 10U, 32U, 33U, 31U, 2U, 3U);
    const task_wallpaper_worker_result_t current =
        normalized_worker_result(request.catalog_epoch, &normalized);
    assert(task_wallpaper_enqueue_worker_result(&task, &current));

    assert(task_wallpaper_tick(
        &task, TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS));
    assert(task.state.navigation.receipt.result ==
           APP_UI_WALLPAPER_NAV_APPLIED);
    assert(task.state.navigation.receipt.projecting == 0U);
    assert(task.state.navigation.projection.status ==
           APP_UI_WALLPAPER_PROJECTION_READY);
    assert(task.state.navigation.projection.worker_request_sequence ==
           request.request_sequence);
    assert(worker_result_queue_count(&task) == 0U);
    task_wallpaper_worker_command_t retry = {0};
    assert(!task_wallpaper_take_worker_command(&task, &retry));
}

static void test_invalidation_backpressure_fences_old_projection(void)
{
    for (uint8_t variant = 0U; variant < 3U; ++variant) {
        task_wallpaper_t task;
        prepare_navigation_task(&task, 11U);
        const task_wallpaper_worker_command_t old =
            accept_navigation(&task, 81U + variant, 0U);
        const uint32_t old_generation =
            task.state.navigation.projection.generation;
        const app_ui_wallpaper_committed_selection_t committed =
            task.state.navigation.selection;
        const app_ui_wallpaper_carousel_state_t carousel =
            task.state.carousel;
        const uint32_t tail = atomic_load_explicit(
            &task.worker_command_queue.tail, memory_order_acquire);
        atomic_store_explicit(
            &task.worker_command_queue.head, tail + 5U,
            memory_order_release);

        task_wallpaper_worker_result_t invalidation = {
            .catalog_epoch = old.catalog_epoch,
            .type = variant == 0U
                ? TASK_WALLPAPER_RESULT_COMMIT_COMPLETE
                : TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED,
        };
        if (variant != 0U) {
            invalidation.payload.catalog_invalidation.reason =
                variant == 1U
                    ? TASK_WALLPAPER_CATALOG_INVALIDATED_RESERVE_EVICTION
                    : TASK_WALLPAPER_CATALOG_INVALIDATED_FACTORY_RESET;
            invalidation.payload.catalog_invalidation.catalog_revision =
                10U + variant;
        }
        assert(task_wallpaper_enqueue_worker_result(
            &task, &invalidation));
        assert(task_wallpaper_tick(&task, 1U));
        assert(task.catalog_refresh_pending);
        assert(task.state.navigation.projection.generation !=
               old_generation);
        assert(task.state.navigation.projection.worker_request_sequence !=
               old.request_sequence);
        assert(task.state.navigation.projection.status ==
               APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT);
        assert(memcmp(&task.state.navigation.selection, &committed,
                      sizeof(committed)) == 0);
        assert(memcmp(&task.state.carousel, &carousel,
                      sizeof(carousel)) == 0);
        if (variant == 2U) {
            assert(task.state.navigation.receipt.result ==
                   APP_UI_WALLPAPER_NAV_DEGRADED);
            assert(task.state.navigation.receipt.reason ==
                   APP_UI_WALLPAPER_NAV_REASON_FACTORY_RESET);
        } else {
            assert(task.state.navigation.receipt.result ==
                   APP_UI_WALLPAPER_NAV_ACCEPTED);
        }
        const app_ui_wallpaper_navigation_receipt_t receipt =
            task.state.navigation.receipt;
        const app_ui_wallpaper_projection_state_t fenced =
            task.state.navigation.projection;

        const task_wallpaper_normalized_projection_result_t normalized =
            normalized_ring(&old, 20U, 32U, 33U, 31U, 2U, 3U);
        const task_wallpaper_worker_result_t late =
            normalized_worker_result(old.catalog_epoch, &normalized);
        assert(task_wallpaper_enqueue_worker_result(&task, &late));
        assert(!task_wallpaper_tick(&task, 2U));
        assert(memcmp(&task.state.navigation.selection, &committed,
                      sizeof(committed)) == 0);
        assert(memcmp(&task.state.carousel, &carousel,
                      sizeof(carousel)) == 0);
        assert(memcmp(&task.state.navigation.receipt, &receipt,
                      sizeof(receipt)) == 0);
        assert(memcmp(&task.state.navigation.projection, &fenced,
                      sizeof(fenced)) == 0);
    }
}

static void test_exhausted_fence_uses_generation_and_worker_sequence(void)
{
    task_wallpaper_t task;
    const task_wallpaper_worker_command_t exhausted =
        degrade_navigation(&task, 91U);
    assert(task.navigation_projection_exhausted_generation ==
           exhausted.projection_generation);
    assert(task.navigation_projection_exhausted_worker_sequence ==
           exhausted.request_sequence);
    const app_ui_wallpaper_navigation_receipt_t receipt =
        task.state.navigation.receipt;

    task.worker_request_sequence = exhausted.request_sequence - 1U;
    const app_ui_command_t request = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    assert(task_wallpaper_handle_command(&task, &request, 5000U));
    task_wallpaper_worker_command_t repair = {0};
    assert(task_wallpaper_take_worker_command(&task, &repair));
    assert(repair.request_sequence == exhausted.request_sequence);
    assert(repair.projection_generation !=
           exhausted.projection_generation);

    const task_wallpaper_normalized_projection_result_t normalized =
        normalized_ring(&repair, 20U, 32U, 33U, 31U, 2U, 3U);
    const task_wallpaper_worker_result_t final =
        normalized_worker_result(repair.catalog_epoch, &normalized);
    assert(task_wallpaper_enqueue_worker_result(&task, &final));
    assert(task_wallpaper_tick(&task, 5001U));
    assert(task.state.navigation.projection.status ==
           APP_UI_WALLPAPER_PROJECTION_READY);
    assert(task.state.navigation.projection.generation ==
           repair.projection_generation);
    assert(memcmp(&task.state.navigation.receipt, &receipt,
                  sizeof(receipt)) == 0);
}

static void test_worker_dequeue_uses_immutable_command_only(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    const app_ui_command_t request = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    assert(task_wallpaper_handle_command(&task, &request, 1U));
    const task_wallpaper_worker_command_t queued =
        task.worker_command_queue.entries[0];
    assert(queued.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);

    task.state.navigation.projection.status =
        APP_UI_WALLPAPER_PROJECTION_READY;
    task.state.navigation.projection.generation =
        queued.projection_generation + 1U;
    task.state.navigation.projection.worker_request_sequence =
        queued.request_sequence + 1U;
    task_wallpaper_worker_command_t dequeued = {0};
    assert(task_wallpaper_take_worker_command(&task, &dequeued));
    assert(memcmp(&dequeued, &queued, sizeof(queued)) == 0);
    assert(!task_wallpaper_take_worker_command(&task, &dequeued));
}

static void test_carousel_degeneracy_and_transition_contract(void)
{
    wallpaper_state_t state;
    wallpaper_state_init(&state);
    assert(state.carousel.total_count == 0U);
    assert(state.carousel.previous.valid == 0U);
    assert(state.carousel.current.valid == 0U);
    assert(state.carousel.next.valid == 0U);

    app_ui_wallpaper_carousel_state_t one = one_item_carousel(7U, 11U);
    assert(wallpaper_state_set_carousel(&state, &one));
    assert(state.carousel.catalog_revision == 7U);
    assert(state.carousel.previous.item.item_id == 11U);
    assert(state.carousel.current.item.item_id == 11U);
    assert(state.carousel.next.item.item_id == 11U);

    app_ui_wallpaper_carousel_state_t invalid_one = one;
    invalid_one.next.item.item_id = 12U;
    const wallpaper_state_t before_invalid = state;
    assert(!wallpaper_state_set_carousel(&state, &invalid_one));
    assert(memcmp(&state, &before_invalid, sizeof(state)) == 0);

    app_ui_wallpaper_carousel_state_t two = {
        .catalog_revision = 8U,
        .selected_item_id = 21U,
        .selected_visible_index = 0U,
        .total_count = 2U,
        .previous = slot(1U, 22U),
        .current = slot(0U, 21U),
        .next = slot(1U, 22U),
        .transition_target_item_id = 21U,
        .transition_target_visible_index = 0U,
    };
    assert(wallpaper_state_set_carousel(&state, &two));
    assert(wallpaper_state_focus_next(&state));
    assert(state.carousel.transition_active == 1U);
    assert(state.carousel.transition_direction == 1);
    assert(state.carousel.transition_target_item_id == 22U);
    assert(state.carousel.catalog_revision == 8U);
    assert(!wallpaper_state_finish_transition(&state, 21U));
    assert(wallpaper_state_finish_transition(&state, 22U));
    assert(state.carousel.catalog_revision == 8U);

    app_ui_wallpaper_carousel_state_t three = {
        .catalog_revision = 9U,
        .selected_item_id = 32U,
        .selected_visible_index = 1U,
        .total_count = 3U,
        .previous = slot(0U, 31U),
        .current = slot(1U, 32U),
        .next = slot(2U, 33U),
        .transition_target_item_id = 32U,
        .transition_target_visible_index = 1U,
    };
    assert(wallpaper_state_set_carousel(&state, &three));
    assert(wallpaper_state_focus_previous(&state));
    assert(state.carousel.transition_target_item_id == 31U);
    assert(state.carousel.transition_target_visible_index == 0U);
}

static task_wallpaper_worker_result_t catalog_result(
    const task_wallpaper_worker_command_t *request,
    uint32_t revision, uint32_t id)
{
    task_wallpaper_normalized_projection_result_t normalized =
        normalized_ring(request, revision, id, id, id, 0U, 1U);
    if (request->item_id != id) {
        normalized.normalization_reason =
            request->selected_visible_index == 0U
                ? TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX
                : TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX;
        normalized.replacement_item_id = id;
        normalized.replacement_visible_index = 0U;
    }
    return normalized_worker_result(request->catalog_epoch, &normalized);
}

static void test_catalog_and_radio_lifecycles_are_independent(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    task_wallpaper_worker_command_t worker;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);

    command.sequence = 10U;
    assert(task_wallpaper_handle_command(&task, &command, 1U));
    const uint64_t catalog_epoch = task_wallpaper_catalog_epoch(&task);
    assert(catalog_epoch != 0U);
    assert(task_wallpaper_radio_epoch(&task) == 0U);
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(worker.catalog_epoch == catalog_epoch);
    assert(worker.radio_epoch == 0U);
    assert(worker.request_sequence != 0U);
    const uint32_t first_request = worker.request_sequence;
    const task_wallpaper_worker_command_t first_worker = worker;
    assert(!task_wallpaper_take_worker_command(&task, &worker));

    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&task, &command, 2U));
    assert(!task_wallpaper_take_worker_command(&task, &worker));

    command.type = APP_UI_CMD_WALLPAPER_RADIO_START;
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    const uint64_t radio_epoch = task_wallpaper_radio_epoch(&task);
    assert(radio_epoch != 0U);
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_RADIO_START);
    assert(worker.radio_epoch == radio_epoch);
    assert(worker.catalog_epoch == 0U);

    task_wallpaper_worker_result_t catalog = catalog_result(
        &first_worker, 4U, 77U);
    assert(task_wallpaper_enqueue_worker_result(&task, &catalog));
    assert(task_wallpaper_tick(&task, 4U));
    assert(task.state.carousel.current.item.item_id == 77U);

    task.playback_item_id = 77U;
    task.playback_request_sequence = 41U;
    task.playback_permission = APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    const app_ui_wallpaper_carousel_state_t before_stop =
        task.state.carousel;
    assert(task_wallpaper_try_acquire_transfer(&task));

    command.type = APP_UI_CMD_WALLPAPER_RADIO_STOP;
    assert(task_wallpaper_handle_command(&task, &command, 5U));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_TRANSFER);
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_CANCEL_TRANSFER);
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_RADIO_STOP);
    assert(!task_wallpaper_take_worker_command(&task, &worker));
    assert(memcmp(&task.state.carousel, &before_stop,
                  sizeof(before_stop)) == 0);
    assert(task.playback_item_id == 77U);
    assert(task.playback_request_sequence == 41U);
    assert(task.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_ALLOWED);
    assert(task_wallpaper_release_transfer(&task));

    task_wallpaper_worker_result_t stale_radio = {
        .radio_epoch = radio_epoch,
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE,
            .status = APP_UI_WALLPAPER_BLE_STATUS_ERROR,
            .error_code = APP_UI_WALLPAPER_ERROR_TIMEOUT,
        },
    };
    assert(!task_wallpaper_enqueue_worker_result(&task, &stale_radio));

    command.type = APP_UI_CMD_WALLPAPER_CATALOG_REQUEST;
    command.sequence = 11U;
    assert(task_wallpaper_handle_command(&task, &command, 6U));
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    const uint32_t second_request = worker.request_sequence;
    const task_wallpaper_worker_command_t second_worker = worker;
    assert(second_request != first_request);

    task_wallpaper_worker_result_t stale_catalog = catalog_result(
        &first_worker, 5U, 88U);
    assert(task_wallpaper_enqueue_worker_result(&task, &stale_catalog));
    assert(!task_wallpaper_tick(&task, 7U));
    assert(task.state.carousel.current.item.item_id == 77U);

    task_wallpaper_worker_result_t current_catalog = catalog_result(
        &second_worker, 5U, 77U);
    assert(task_wallpaper_enqueue_worker_result(&task, &current_catalog));
    assert(task_wallpaper_tick(&task, 8U));
    assert(task.state.carousel.catalog_revision == 5U);

    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_wallpaper_handle_command(&task, &command, 9U));
    assert(!task_wallpaper_take_worker_command(&task, &worker));
}

static uint64_t open_catalog_with_selected(
    task_wallpaper_t *task, uint32_t selected_id)
{
    app_ui_command_t request = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    assert(task_wallpaper_handle_command(task, &request, 1U));
    task_wallpaper_worker_command_t worker;
    assert(task_wallpaper_take_worker_command(task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    task_wallpaper_worker_result_t catalog = catalog_result(
        &worker, 9U, selected_id);
    assert(task_wallpaper_enqueue_worker_result(task, &catalog));
    assert(task_wallpaper_tick(task, 2U));
    return worker.catalog_epoch;
}

static void test_commit_refresh_retains_selected_item(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    const uint64_t epoch = open_catalog_with_selected(&task, 77U);
    const task_wallpaper_worker_result_t committed = {
        .catalog_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_COMMIT_COMPLETE,
        .payload.commit = {.item_id = 99U},
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &committed));
    assert(task_wallpaper_tick(&task, 3U));

    task_wallpaper_worker_command_t refresh;
    assert(task_wallpaper_take_worker_command(&task, &refresh));
    assert(refresh.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(refresh.item_id == 77U);
    assert(refresh.selected_visible_index == 0U);
}

static void test_radio_updates_preserve_ui_local_errors(void)
{
    wallpaper_state_t state;
    wallpaper_state_init(&state);
    state.error_code = APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE;
    assert(wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_READY, "", 0U, 0U,
        APP_UI_WALLPAPER_REBIND_IDLE, 0U));
    assert(state.error_code ==
           APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE);
    assert(wallpaper_state_set_transfer_status(&state, 0U, 0U, 0U));
    assert(state.error_code ==
           APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE);
    wallpaper_state_clear_radio(&state);
    assert(state.error_code ==
           APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE);

    state.error_code = APP_UI_WALLPAPER_ERROR_DELETE_FAILED;
    wallpaper_state_clear_radio(&state);
    assert(state.error_code == APP_UI_WALLPAPER_ERROR_DELETE_FAILED);
}

static void test_immutable_delete_preserves_result_slot_backpressure(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    task.worker_command_queue.entries[0] =
        (task_wallpaper_worker_command_t){
            .catalog_epoch = 123U,
            .type = TASK_WALLPAPER_WORKER_DELETE_ITEM,
            .item_id = 77U,
        };
    task.worker_command_queue.entries[1] =
        (task_wallpaper_worker_command_t){
            .type = TASK_WALLPAPER_WORKER_RADIO_STOP,
        };
    atomic_store_explicit(
        &task.worker_command_queue.head, 2U, memory_order_release);
    atomic_store_explicit(
        &task.worker_result_queue.head,
        TASK_WALLPAPER_WORKER_RESULT_CAPACITY - 1U,
        memory_order_release);

    task_wallpaper_worker_command_t command;
    assert(!task_wallpaper_take_worker_command(&task, &command));
    assert(atomic_load_explicit(
               &task.worker_command_queue.tail,
               memory_order_acquire) == 0U);
    atomic_store_explicit(
        &task.worker_result_queue.tail, 1U, memory_order_release);
    assert(task_wallpaper_take_worker_command(&task, &command));
    assert(command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(task_wallpaper_take_worker_command(&task, &command));
    assert(command.type == TASK_WALLPAPER_WORKER_RADIO_STOP);
    assert(atomic_load_explicit(
               &task.worker_command_queue.tail,
               memory_order_acquire) == 2U);
}

static void test_lifecycle_owner_rejects_unknown_state(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    atomic_store_explicit(
        &task.io_owner, (task_wallpaper_io_owner_t)99,
        memory_order_release);
    task_wallpaper_io_owner_t previous = TASK_WALLPAPER_IO_OWNER_IDLE;
    assert(!task_wallpaper_try_acquire_lifecycle(&task, &previous));
    assert(task_wallpaper_io_owner(&task) ==
           (task_wallpaper_io_owner_t)99);
}

static void test_select_enqueue_failure_preserves_authoritative_transition(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    const app_ui_wallpaper_carousel_state_t carousel =
        three_item_carousel();
    assert(wallpaper_state_set_carousel(&task.state, &carousel));
    atomic_store_explicit(&task.catalog_epoch, 1U, memory_order_release);
    atomic_store_explicit(&task.catalog_open, true, memory_order_release);

    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_NEXT_PAGE);
    assert(task_wallpaper_handle_command(&task, &command, 1U));
    const app_ui_wallpaper_carousel_state_t before_select =
        task.state.carousel;
    atomic_store_explicit(
        &task.worker_command_queue.head, 6U, memory_order_release);
    atomic_store_explicit(
        &task.worker_command_queue.tail, 0U, memory_order_release);
    command.type = APP_UI_CMD_WALLPAPER_SELECT;
    command.payload.wallpaper_select.item_id = 33U;
    assert(!task_wallpaper_handle_command(&task, &command, 2U));
    assert(memcmp(&task.state.carousel, &before_select,
                  sizeof(before_select)) == 0);

    /* A later authoritative cancel must be accepted even while catalog
     * refresh traffic is saturated; it does not need a worker command. */
    command.payload.wallpaper_select.item_id =
        task.state.carousel.selected_item_id;
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    assert(task.state.carousel.transition_active == 0U);
}

static void test_catalog_invalidation_preserves_selection_and_reloads(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    const uint64_t epoch = open_catalog_with_selected(&task, 77U);
    const uint32_t request_before = task.latest_catalog_request_sequence;
    const task_wallpaper_worker_result_t invalidated = {
        .catalog_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED,
        .payload.catalog_invalidation = {
            .reason = TASK_WALLPAPER_CATALOG_INVALIDATED_RESERVE_EVICTION,
            .catalog_revision = 10U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &invalidated));
    assert(task_wallpaper_tick(&task, 3U));

    task_wallpaper_worker_command_t refresh;
    assert(task_wallpaper_take_worker_command(&task, &refresh));
    assert(refresh.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(refresh.item_id == 77U);
    assert(refresh.selected_visible_index == 0U);
    assert(refresh.request_sequence != request_before);
    assert(task.state.carousel.selected_item_id == 77U);
}

static void test_commit_invalidation_preserves_selection_and_reloads(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    const uint64_t epoch = open_catalog_with_selected(&task, 77U);
    const task_wallpaper_worker_result_t invalidated = {
        .catalog_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED,
        .payload.catalog_invalidation = {
            .reason = TASK_WALLPAPER_CATALOG_INVALIDATED_COMMIT,
            .catalog_revision = 10U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &invalidated));
    assert(task_wallpaper_tick(&task, 3U));

    task_wallpaper_worker_command_t refresh;
    assert(task_wallpaper_take_worker_command(&task, &refresh));
    assert(refresh.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(refresh.item_id == 77U);
    assert(refresh.selected_visible_index == 0U);
    assert(task.state.carousel.selected_item_id == 77U);
}

static void test_factory_reset_invalidation_clears_catalog_and_playback(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    const uint64_t epoch = open_catalog_with_selected(&task, 77U);
    task.playback_item_id = 77U;
    task.playback_request_sequence = 41U;
    task.playback_permission = APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    task.pending_playback_item_id = 77U;
    task.pending_playback_request_sequence = 42U;
    task.playback_start_pending = true;
    task.state.error_code =
        APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE;
    const task_wallpaper_worker_result_t invalidated = {
        .catalog_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED,
        .payload.catalog_invalidation = {
            .reason = TASK_WALLPAPER_CATALOG_INVALIDATED_FACTORY_RESET,
            .catalog_revision = 11U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &invalidated));
    assert(task_wallpaper_tick(&task, 3U));
    assert(task.playback_item_id == 0U);
    assert(task.playback_request_sequence == 0U);
    assert(task.playback_permission == APP_UI_WALLPAPER_PLAYBACK_NONE);
    assert(!task.playback_start_pending);
    assert(task.pending_playback_item_id == 0U);
    assert(task.pending_playback_request_sequence == 0U);
    assert(task.state.error_code == APP_UI_WALLPAPER_ERROR_NONE);
    assert(task.state.carousel.total_count == 1U);
    assert(task.state.carousel.selected_item_id == 77U);

    task_wallpaper_worker_command_t refresh;
    assert(task_wallpaper_take_worker_command(&task, &refresh));
    assert(refresh.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(refresh.item_id == 0U);
    assert(refresh.selected_visible_index == UINT16_MAX);
    assert(!task_wallpaper_take_worker_command(&task, &refresh));
    const task_wallpaper_normalized_projection_result_t normalized =
        empty_projection(&refresh, 11U);
    const task_wallpaper_worker_result_t empty =
        normalized_worker_result(refresh.catalog_epoch, &normalized);
    assert(task_wallpaper_enqueue_worker_result(&task, &empty));
    assert(task_wallpaper_tick(&task, 4U));
    assert(task.state.carousel.total_count == 0U);
    assert(task.state.carousel.selected_item_id == 0U);
}

static void test_factory_invalidation_fences_old_catalog_under_backpressure(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    const uint64_t epoch = open_catalog_with_selected(&task, 77U);
    const uint32_t old_request = task.latest_catalog_request_sequence;
    const task_wallpaper_worker_command_t old_worker = {
        .catalog_epoch = epoch,
        .type = TASK_WALLPAPER_WORKER_LOAD_CAROUSEL,
        .selected_visible_index = 0U,
        .item_id = 77U,
        .request_sequence = old_request,
        .projection_generation =
            task.state.navigation.projection.generation,
    };

    atomic_store_explicit(
        &task.worker_command_queue.head, 6U, memory_order_release);
    atomic_store_explicit(
        &task.worker_command_queue.tail, 0U, memory_order_release);
    const task_wallpaper_worker_result_t invalidated = {
        .catalog_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED,
        .payload.catalog_invalidation = {
            .reason = TASK_WALLPAPER_CATALOG_INVALIDATED_FACTORY_RESET,
            .catalog_revision = 12U,
        },
    };
    task_wallpaper_worker_result_t stale = catalog_result(
        &old_worker, 9U, 77U);
    assert(task_wallpaper_enqueue_worker_result(&task, &invalidated));
    assert(task_wallpaper_enqueue_worker_result(&task, &stale));
    assert(task_wallpaper_tick(&task, 4U));
    assert(task.catalog_refresh_pending);
    assert(task.state.carousel.total_count == 1U);
    assert(task.state.carousel.catalog_revision == 9U);

    atomic_store_explicit(
        &task.worker_command_queue.tail, 6U, memory_order_release);
    assert(task_wallpaper_tick(&task, 5U));
    task_wallpaper_worker_command_t refresh;
    assert(task_wallpaper_take_worker_command(&task, &refresh));
    assert(refresh.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(refresh.item_id == 0U);
    const task_wallpaper_normalized_projection_result_t normalized =
        empty_projection(&refresh, 12U);
    const task_wallpaper_worker_result_t empty =
        normalized_worker_result(refresh.catalog_epoch, &normalized);
    assert(task_wallpaper_enqueue_worker_result(&task, &empty));
    assert(task_wallpaper_tick(&task, 6U));
    assert(task.state.carousel.total_count == 0U);
    assert(task.state.carousel.catalog_revision == 12U);
}

static void test_leave_reserves_playback_and_radio_teardown_commands(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    atomic_store_explicit(
        &task.catalog_open, true, memory_order_release);
    atomic_store_explicit(
        &task.radio_open, true, memory_order_release);
    task.playback_item_id = 77U;
    task.playback_request_sequence = 41U;
    task.playback_permission = APP_UI_WALLPAPER_PLAYBACK_ALLOWED;

    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    while (task_wallpaper_handle_command(&task, &command, 1U)) {
    }

    command.type = APP_UI_CMD_WALLPAPER_PLAYBACK_STOP;
    assert(task_wallpaper_handle_command(&task, &command, 2U));
    command.type = APP_UI_CMD_WALLPAPER_RADIO_STOP;
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    assert(!atomic_load_explicit(&task.radio_open, memory_order_acquire));

    task_wallpaper_worker_command_t queued[
        TASK_WALLPAPER_WORKER_COMMAND_CAPACITY] = {0};
    size_t count = 0U;
    while (count < TASK_WALLPAPER_WORKER_COMMAND_CAPACITY &&
           task_wallpaper_take_worker_command(&task, &queued[count])) {
        ++count;
    }
    assert(count >= 3U);
    assert(queued[count - 3U].type ==
           TASK_WALLPAPER_WORKER_PLAYBACK_STOP);
    assert(queued[count - 2U].type ==
           TASK_WALLPAPER_WORKER_CANCEL_TRANSFER);
    assert(queued[count - 1U].type ==
           TASK_WALLPAPER_WORKER_RADIO_STOP);
}

static void test_radio_start_retries_after_critical_teardown_backpressure(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    atomic_store_explicit(
        &task.catalog_open, true, memory_order_release);
    atomic_store_explicit(
        &task.radio_open, true, memory_order_release);
    task.playback_item_id = 77U;
    task.playback_request_sequence = 41U;
    task.playback_permission = APP_UI_WALLPAPER_PLAYBACK_ALLOWED;

    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    for (size_t index = 0U; index < 5U; ++index) {
        assert(task_wallpaper_handle_command(&task, &command, 1U));
    }
    command.type = APP_UI_CMD_WALLPAPER_PLAYBACK_STOP;
    assert(task_wallpaper_handle_command(&task, &command, 2U));
    command.type = APP_UI_CMD_WALLPAPER_RADIO_STOP;
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&task, &command, 4U));
    command.type = APP_UI_CMD_WALLPAPER_RADIO_START;
    assert(task_wallpaper_handle_command(&task, &command, 5U));
    assert(task.radio_start_pending);
    assert(!atomic_load_explicit(&task.radio_open, memory_order_acquire));

    task_wallpaper_worker_command_t worker;
    for (size_t index = 0U; index < 4U; ++index) {
        assert(task_wallpaper_take_worker_command(&task, &worker));
    }
    assert(task_wallpaper_tick(&task, 6U));
    assert(!task.radio_start_pending);
    assert(atomic_load_explicit(&task.radio_open, memory_order_acquire));

    bool saw_start = false;
    while (task_wallpaper_take_worker_command(&task, &worker)) {
        if (worker.type == TASK_WALLPAPER_WORKER_RADIO_START) {
            saw_start = true;
        }
    }
    assert(saw_start);
}

static void test_playback_request_retries_after_stop_backpressure(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    const app_ui_wallpaper_carousel_state_t carousel =
        one_item_carousel(1U, 77U);
    assert(wallpaper_state_set_carousel(&task.state, &carousel));
    atomic_store_explicit(
        &task.catalog_epoch, 1U, memory_order_release);
    atomic_store_explicit(
        &task.catalog_open, true, memory_order_release);
    task.playback_item_id = 77U;
    task.playback_request_sequence = 41U;
    task.playback_permission = APP_UI_WALLPAPER_PLAYBACK_ALLOWED;

    app_ui_command_t fill = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    for (size_t index = 0U; index < 5U; ++index) {
        assert(task_wallpaper_handle_command(&task, &fill, 1U));
    }
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_PLAYBACK_STOP);
    command.sequence = 41U;
    assert(task_wallpaper_handle_command(&task, &command, 2U));
    command.type = APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST;
    command.sequence = 42U;
    command.payload.wallpaper_item.item_id = 77U;
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    assert(task.playback_start_pending);

    task_wallpaper_worker_command_t worker;
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(task_wallpaper_tick(&task, 4U));
    assert(!task.playback_start_pending);

    bool saw_start = false;
    while (task_wallpaper_take_worker_command(&task, &worker)) {
        if (worker.type == TASK_WALLPAPER_WORKER_PLAYBACK_START) {
            assert(worker.item_id == 77U);
            assert(worker.request_sequence == 42U);
            saw_start = true;
        }
    }
    assert(saw_start);

    command.type = APP_UI_CMD_WALLPAPER_PLAYBACK_STOP;
    command.sequence = 43U;
    task.playback_start_pending = true;
    assert(task_wallpaper_handle_command(&task, &command, 5U));
    assert(!task.playback_start_pending);
}

int main(void)
{
    test_navigation_session_and_status_scaffold();
    test_navigation_commit_atomic_accept_and_worker_identity();
    test_navigation_duplicate_republish_and_digest_conflict();
    test_invalid_duplicate_cannot_replay_canonical_receipt();
    test_busy_commit_observes_without_overwriting_accepted();
    test_new_commit_rejects_active_legacy_transition();
    test_navigation_rejection_matrix_without_selection_mutation();
    test_navigation_projection_deadline_1499_1500_and_three_attempts();
    test_navigation_degraded_receipt_is_immutable_during_repair();
    test_navigation_status_before_and_after_terminal_repair();
    test_invalidation_identity_survives_none_accepted_degraded();
    test_invalidation_replacement_none_accepted_degraded();
    test_invalidation_delete_factory_reset_and_malformed_results();
    test_normalization_reason_index_contract();
    test_projection_deadline_drains_current_final_behind_backlog();
    test_invalidation_backpressure_fences_old_projection();
    test_exhausted_fence_uses_generation_and_worker_sequence();
    test_worker_dequeue_uses_immutable_command_only();
    test_carousel_degeneracy_and_transition_contract();
    test_catalog_and_radio_lifecycles_are_independent();
    test_commit_refresh_retains_selected_item();
    test_radio_updates_preserve_ui_local_errors();
    test_immutable_delete_preserves_result_slot_backpressure();
    test_lifecycle_owner_rejects_unknown_state();
    test_select_enqueue_failure_preserves_authoritative_transition();
    test_catalog_invalidation_preserves_selection_and_reloads();
    test_commit_invalidation_preserves_selection_and_reloads();
    test_factory_reset_invalidation_clears_catalog_and_playback();
    test_factory_invalidation_fences_old_catalog_under_backpressure();
    test_leave_reserves_playback_and_radio_teardown_commands();
    test_radio_start_retries_after_critical_teardown_backpressure();
    test_playback_request_retries_after_stop_backpressure();
    puts("EEBADGE_WALLPAPER_CATALOG_TASK_OK slots=3 epochs=2 stale=closed");
    return 0;
}
