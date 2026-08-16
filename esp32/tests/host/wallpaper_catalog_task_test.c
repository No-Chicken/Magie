#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "task_wallpaper.h"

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
    assert(!task_wallpaper_handle_command(&task, &command, 15U));
    assert(!task_wallpaper_take_state(&task, 15U, &message));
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
    uint64_t epoch, uint32_t request_sequence,
    uint32_t revision, uint32_t id)
{
    return (task_wallpaper_worker_result_t){
        .catalog_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_CATALOG,
        .payload.catalog = {
            .request_sequence = request_sequence,
            .custom_capacity = 8U,
            .carousel = one_item_carousel(revision, id),
        },
    };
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
        catalog_epoch, first_request, 4U, 77U);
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
    assert(second_request != first_request);

    task_wallpaper_worker_result_t stale_catalog = catalog_result(
        catalog_epoch, first_request, 5U, 88U);
    assert(task_wallpaper_enqueue_worker_result(&task, &stale_catalog));
    assert(!task_wallpaper_tick(&task, 7U));
    assert(task.state.carousel.current.item.item_id == 77U);

    task_wallpaper_worker_result_t current_catalog = catalog_result(
        catalog_epoch, second_request, 5U, 77U);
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
        worker.catalog_epoch, worker.request_sequence, 9U,
        selected_id);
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

static void test_stale_delete_skips_result_slot_backpressure(void)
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
    assert(task.state.carousel.total_count == 0U);
    assert(task.state.carousel.selected_item_id == 0U);

    task_wallpaper_worker_command_t refresh;
    assert(task_wallpaper_take_worker_command(&task, &refresh));
    assert(refresh.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(refresh.item_id == 0U);
    assert(refresh.selected_visible_index == UINT16_MAX);
    assert(!task_wallpaper_take_worker_command(&task, &refresh));
}

static void test_factory_invalidation_fences_old_catalog_under_backpressure(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    const uint64_t epoch = open_catalog_with_selected(&task, 77U);
    const uint32_t old_request = task.latest_catalog_request_sequence;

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
        epoch, old_request, 9U, 77U);
    assert(task_wallpaper_enqueue_worker_result(&task, &invalidated));
    assert(task_wallpaper_enqueue_worker_result(&task, &stale));
    assert(task_wallpaper_tick(&task, 4U));
    assert(task.catalog_refresh_pending);
    assert(task.state.carousel.total_count == 0U);
    assert(task.state.carousel.catalog_revision == 12U);

    atomic_store_explicit(
        &task.worker_command_queue.tail, 6U, memory_order_release);
    assert(task_wallpaper_tick(&task, 5U));
    task_wallpaper_worker_command_t refresh;
    assert(task_wallpaper_take_worker_command(&task, &refresh));
    assert(refresh.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(refresh.item_id == 0U);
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
    assert(task_wallpaper_take_worker_command(&task, &worker));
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
    test_carousel_degeneracy_and_transition_contract();
    test_catalog_and_radio_lifecycles_are_independent();
    test_commit_refresh_retains_selected_item();
    test_radio_updates_preserve_ui_local_errors();
    test_stale_delete_skips_result_slot_backpressure();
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
