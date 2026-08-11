#include "task_wallpaper.h"

#include <stddef.h>
#include <string.h>

#define TASK_WALLPAPER_CRITICAL_COMMAND_RESERVE 2U
#define TASK_WALLPAPER_DELETE_RESULT_SLOTS 2U

static size_t focus_after_delete(
    size_t deleted_index, size_t refreshed_total)
{
    if (refreshed_total == 0U) {
        return 0U;
    }
    return deleted_index < refreshed_total
               ? deleted_index
               : refreshed_total - 1U;
}

static uint16_t canonical_page_offset(uint16_t visible_index)
{
    return (uint16_t)(
        visible_index -
        visible_index % APP_UI_WALLPAPER_PAGE_ITEMS);
}

static uint16_t committed_page_offset(
    const wallpaper_state_t *state)
{
    if (state == NULL ||
        state->focused_item_id == WALLPAPER_NO_ITEM_ID ||
        state->focused_visible_index ==
            WALLPAPER_NO_VISIBLE_INDEX) {
        return state == NULL ? 0U : state->page_offset;
    }
    return canonical_page_offset(
        state->focused_visible_index);
}

static bool try_acquire_io_owner(
    task_wallpaper_t *task, task_wallpaper_io_owner_t owner)
{
    if (task == NULL || owner == TASK_WALLPAPER_IO_OWNER_IDLE) {
        return false;
    }
    task_wallpaper_io_owner_t expected =
        TASK_WALLPAPER_IO_OWNER_IDLE;
    return atomic_compare_exchange_strong_explicit(
        &task->io_owner, &expected, owner,
        memory_order_acq_rel, memory_order_acquire);
}

static bool release_io_owner(
    task_wallpaper_t *task, task_wallpaper_io_owner_t owner)
{
    if (task == NULL || owner == TASK_WALLPAPER_IO_OWNER_IDLE) {
        return false;
    }
    task_wallpaper_io_owner_t expected = owner;
    return atomic_compare_exchange_strong_explicit(
        &task->io_owner, &expected,
        TASK_WALLPAPER_IO_OWNER_IDLE,
        memory_order_release, memory_order_relaxed);
}

static uint32_t command_queue_used(const task_wallpaper_t *task)
{
    const uint32_t head = atomic_load_explicit(
        &task->worker_command_queue.head, memory_order_relaxed);
    const uint32_t tail = atomic_load_explicit(
        &task->worker_command_queue.tail, memory_order_acquire);
    return head - tail;
}

static bool command_queue_has_capacity(
    const task_wallpaper_t *task, uint32_t count, bool critical)
{
    const uint32_t limit =
        critical
            ? TASK_WALLPAPER_WORKER_COMMAND_CAPACITY
            : TASK_WALLPAPER_WORKER_COMMAND_CAPACITY -
                  TASK_WALLPAPER_CRITICAL_COMMAND_RESERVE;
    const uint32_t used = command_queue_used(task);
    return used <= limit && count <= limit - used;
}

static void enqueue_worker_command_unchecked(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_type_t type,
    uint16_t page_offset,
    uint32_t item_id,
    uint64_t session_epoch)
{
    const uint32_t head = atomic_load_explicit(
        &task->worker_command_queue.head, memory_order_relaxed);
    task->worker_command_queue
        .entries[head % TASK_WALLPAPER_WORKER_COMMAND_CAPACITY] =
        (task_wallpaper_worker_command_t){
            .session_epoch = session_epoch,
            .type = type,
            .page_offset = page_offset,
            .item_id = item_id,
        };
    atomic_store_explicit(
        &task->worker_command_queue.head, head + 1U,
        memory_order_release);
}

static bool enqueue_worker_command(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_type_t type,
    uint16_t page_offset)
{
    if (!command_queue_has_capacity(task, 1U, false)) {
        return false;
    }
    enqueue_worker_command_unchecked(
        task, type, page_offset, 0U,
        atomic_load_explicit(
            &task->session_epoch, memory_order_acquire));
    return true;
}

static bool enqueue_playback_command(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_type_t type,
    uint32_t item_id, uint32_t request_sequence, bool critical)
{
    if (!command_queue_has_capacity(task, 1U, critical)) {
        return false;
    }
    const uint32_t head = atomic_load_explicit(
        &task->worker_command_queue.head, memory_order_relaxed);
    task->worker_command_queue
        .entries[head % TASK_WALLPAPER_WORKER_COMMAND_CAPACITY] =
        (task_wallpaper_worker_command_t){
            .session_epoch = atomic_load_explicit(
                &task->session_epoch, memory_order_acquire),
            .type = type,
            .item_id = item_id,
            .request_sequence = request_sequence,
        };
    atomic_store_explicit(
        &task->worker_command_queue.head, head + 1U,
        memory_order_release);
    return true;
}

static void clear_playback_permission(task_wallpaper_t *task)
{
    task->playback_item_id = WALLPAPER_NO_ITEM_ID;
    task->playback_request_sequence = 0U;
    task->playback_permission = APP_UI_WALLPAPER_PLAYBACK_NONE;
}

void task_wallpaper_init(task_wallpaper_t *task)
{
    if (task == NULL) {
        return;
    }
    memset(task, 0, sizeof(*task));
    wallpaper_state_init(&task->state);
    atomic_init(&task->worker_result_queue.head, 0U);
    atomic_init(&task->worker_result_queue.tail, 0U);
    atomic_init(&task->worker_command_queue.head, 0U);
    atomic_init(&task->worker_command_queue.tail, 0U);
    atomic_init(&task->session_epoch, 0U);
    atomic_init(&task->session_open, false);
    atomic_init(
        &task->io_owner, TASK_WALLPAPER_IO_OWNER_IDLE);
    atomic_init(
        &task->selected_item_id, task->state.focused_item_id);
    task->worker_results_per_tick =
        TASK_WALLPAPER_DEFAULT_RESULTS_PER_TICK;
}

uint32_t task_wallpaper_selected_item_id(
    const task_wallpaper_t *task)
{
    return task == NULL
               ? 0U
               : atomic_load_explicit(
                     &task->selected_item_id, memory_order_acquire);
}

uint64_t task_wallpaper_session_epoch(
    const task_wallpaper_t *task)
{
    return task == NULL
               ? 0U
               : atomic_load_explicit(
                     &task->session_epoch, memory_order_acquire);
}

task_wallpaper_io_owner_t task_wallpaper_io_owner(
    const task_wallpaper_t *task)
{
    return task == NULL
               ? TASK_WALLPAPER_IO_OWNER_IDLE
               : atomic_load_explicit(
                     &task->io_owner, memory_order_acquire);
}

bool task_wallpaper_try_acquire_transfer(task_wallpaper_t *task)
{
    return try_acquire_io_owner(
        task, TASK_WALLPAPER_IO_OWNER_TRANSFER);
}

bool task_wallpaper_release_transfer(task_wallpaper_t *task)
{
    return release_io_owner(
        task, TASK_WALLPAPER_IO_OWNER_TRANSFER);
}

bool task_wallpaper_try_acquire_lifecycle(
    task_wallpaper_t *task,
    task_wallpaper_io_owner_t *previous_owner)
{
    if (task == NULL || previous_owner == NULL) {
        return false;
    }
    *previous_owner = TASK_WALLPAPER_IO_OWNER_IDLE;

    for (;;) {
        const task_wallpaper_io_owner_t owner =
            task_wallpaper_io_owner(task);
        if (owner == TASK_WALLPAPER_IO_OWNER_DELETE ||
            owner == TASK_WALLPAPER_IO_OWNER_LIFECYCLE) {
            return false;
        }
        if (owner != TASK_WALLPAPER_IO_OWNER_IDLE &&
            owner != TASK_WALLPAPER_IO_OWNER_TRANSFER) {
            return false;
        }
        task_wallpaper_io_owner_t expected = owner;
        if (atomic_compare_exchange_strong_explicit(
                &task->io_owner, &expected,
                TASK_WALLPAPER_IO_OWNER_LIFECYCLE,
                memory_order_acq_rel, memory_order_acquire)) {
            *previous_owner = owner;
            return true;
        }
    }
}

bool task_wallpaper_rollback_lifecycle(
    task_wallpaper_t *task,
    task_wallpaper_io_owner_t previous_owner)
{
    if (task == NULL ||
        (previous_owner != TASK_WALLPAPER_IO_OWNER_IDLE &&
         previous_owner != TASK_WALLPAPER_IO_OWNER_TRANSFER)) {
        return false;
    }
    task_wallpaper_io_owner_t expected =
        TASK_WALLPAPER_IO_OWNER_LIFECYCLE;
    return atomic_compare_exchange_strong_explicit(
        &task->io_owner, &expected, previous_owner,
        memory_order_release, memory_order_relaxed);
}

bool task_wallpaper_try_acquire_closed_lifecycle(
    task_wallpaper_t *task,
    task_wallpaper_io_owner_t *previous_owner)
{
    if (!task_wallpaper_try_acquire_lifecycle(
            task, previous_owner)) {
        return false;
    }
    if (atomic_load_explicit(
            &task->session_open, memory_order_acquire)) {
        (void)task_wallpaper_rollback_lifecycle(
            task, *previous_owner);
        return false;
    }
    return true;
}

bool task_wallpaper_release_lifecycle(task_wallpaper_t *task)
{
    return release_io_owner(
        task, TASK_WALLPAPER_IO_OWNER_LIFECYCLE);
}

bool task_wallpaper_configure_result_drain_limit(
    task_wallpaper_t *task, uint8_t results_per_tick)
{
    if (task == NULL || results_per_tick == 0U ||
        results_per_tick > TASK_WALLPAPER_WORKER_RESULT_CAPACITY) {
        return false;
    }
    task->worker_results_per_tick = results_per_tick;
    return true;
}

bool task_wallpaper_enqueue_worker_result(
    task_wallpaper_t *task,
    const task_wallpaper_worker_result_t *result)
{
    if (task == NULL || result == NULL ||
        result->type > TASK_WALLPAPER_RESULT_PLAYBACK_GATE) {
        return false;
    }

    if (!atomic_load_explicit(
            &task->session_open, memory_order_acquire)) {
        return false;
    }
    const uint64_t epoch = atomic_load_explicit(
        &task->session_epoch, memory_order_acquire);
    if (epoch == 0U || result->session_epoch != epoch) {
        return false;
    }

    const uint32_t head = atomic_load_explicit(
        &task->worker_result_queue.head, memory_order_relaxed);
    const uint32_t tail = atomic_load_explicit(
        &task->worker_result_queue.tail, memory_order_acquire);
    if (head - tail >= TASK_WALLPAPER_WORKER_RESULT_CAPACITY) {
        return false;
    }

    task->worker_result_queue
        .entries[head % TASK_WALLPAPER_WORKER_RESULT_CAPACITY] =
        *result;
    if (!atomic_load_explicit(
            &task->session_open, memory_order_acquire) ||
        atomic_load_explicit(
            &task->session_epoch, memory_order_acquire) != epoch) {
        return false;
    }
    atomic_store_explicit(
        &task->worker_result_queue.head, head + 1U,
        memory_order_release);
    return true;
}

static bool worker_command_is_teardown(
    task_wallpaper_worker_command_type_t type)
{
    return type == TASK_WALLPAPER_WORKER_CANCEL_TRANSFER ||
           type == TASK_WALLPAPER_WORKER_RADIO_STOP ||
           type == TASK_WALLPAPER_WORKER_PLAYBACK_STOP;
}

static bool delete_result_slots_available(
    const task_wallpaper_t *task)
{
    const uint32_t head = atomic_load_explicit(
        &task->worker_result_queue.head, memory_order_relaxed);
    const uint32_t tail = atomic_load_explicit(
        &task->worker_result_queue.tail, memory_order_acquire);
    const uint32_t used = head - tail;
    return used <= TASK_WALLPAPER_WORKER_RESULT_CAPACITY &&
           TASK_WALLPAPER_DELETE_RESULT_SLOTS <=
               TASK_WALLPAPER_WORKER_RESULT_CAPACITY - used;
}

bool task_wallpaper_worker_command_is_current(
    const task_wallpaper_t *task,
    const task_wallpaper_worker_command_t *command)
{
    if (task == NULL || command == NULL ||
        command->type > TASK_WALLPAPER_WORKER_PLAYBACK_STOP) {
        return false;
    }
    if (worker_command_is_teardown(command->type)) {
        return true;
    }
    if (command->session_epoch == 0U ||
        !atomic_load_explicit(
            &task->session_open, memory_order_acquire) ||
        command->session_epoch != atomic_load_explicit(
            &task->session_epoch, memory_order_acquire)) {
        return false;
    }
    return atomic_load_explicit(
        &task->session_open, memory_order_acquire);
}

bool task_wallpaper_take_worker_command(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_t *command)
{
    if (task == NULL || command == NULL) {
        return false;
    }

    for (;;) {
        const uint32_t tail = atomic_load_explicit(
            &task->worker_command_queue.tail,
            memory_order_relaxed);
        const uint32_t head = atomic_load_explicit(
            &task->worker_command_queue.head,
            memory_order_acquire);
        if (tail == head) {
            return false;
        }

        const task_wallpaper_worker_command_t candidate =
            task->worker_command_queue.entries[
                tail % TASK_WALLPAPER_WORKER_COMMAND_CAPACITY];
        const bool current =
            worker_command_is_teardown(candidate.type) ||
            task_wallpaper_worker_command_is_current(
                task, &candidate);
        if (candidate.type == TASK_WALLPAPER_WORKER_DELETE_ITEM &&
            current && !delete_result_slots_available(task)) {
            return false;
        }
        atomic_store_explicit(
            &task->worker_command_queue.tail, tail + 1U,
            memory_order_release);
        if (current) {
            *command = candidate;
            return true;
        }
    }
}

static bool apply_worker_result(
    task_wallpaper_t *task,
    const task_wallpaper_worker_result_t *result)
{
    if (result->type == TASK_WALLPAPER_RESULT_PLAYBACK_GATE) {
        const task_wallpaper_playback_gate_result_t *gate =
            &result->payload.playback_gate;
        if (gate->item_id != task->playback_item_id ||
            gate->request_sequence != task->playback_request_sequence ||
            task->playback_permission !=
                APP_UI_WALLPAPER_PLAYBACK_PENDING) {
            return false;
        }
        task->playback_permission = gate->allowed
                                        ? APP_UI_WALLPAPER_PLAYBACK_ALLOWED
                                        : APP_UI_WALLPAPER_PLAYBACK_DENIED;
        if (!gate->allowed) {
            task->state.error_code =
                APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE;
        }
        return true;
    }
    if (result->type == TASK_WALLPAPER_RESULT_REPOSITORY_PAGE) {
        const task_wallpaper_repository_page_t *repository =
            &result->payload.repository;
        if (!task->state.delete_refresh_pending) {
            const uint16_t committed_offset =
                committed_page_offset(&task->state);
            const uint16_t transition_offset =
                canonical_page_offset(
                    task->state
                        .transition_target_visible_index);
            const bool has_committed_focus =
                task->state.total_count != 0U &&
                task->state.focused_item_id !=
                    WALLPAPER_NO_ITEM_ID &&
                task->state.focused_visible_index !=
                    WALLPAPER_NO_VISIBLE_INDEX;
            if (has_committed_focus &&
                repository->page_offset != committed_offset &&
                (!task->state.transition_active ||
                 repository->page_offset !=
                     transition_offset)) {
                if (task->state.transition_active) {
                    task->repository_refresh_offset =
                        transition_offset;
                    if (enqueue_worker_command(
                            task,
                            TASK_WALLPAPER_WORKER_LOAD_PAGE,
                            transition_offset)) {
                        task->repository_refresh_pending = false;
                        return true;
                    }
                    task->repository_refresh_pending = true;
                }
                return false;
            }
            const bool applied =
                wallpaper_state_set_repository_page(
                    &task->state, repository->total_count,
                    repository->custom_capacity,
                    repository->page_offset,
                    repository->items, repository->item_count);
            if (!applied) {
                const uint16_t retry_offset =
                    task->state.transition_active
                        ? (uint16_t)(
                              task->state
                                  .transition_target_visible_index -
                              task->state
                                      .transition_target_visible_index %
                                  APP_UI_WALLPAPER_PAGE_ITEMS)
                        : task->state.page_offset;
                task->repository_refresh_offset = retry_offset;
                task->repository_refresh_pending = true;
            }
            return applied;
        }
        const uint16_t target_index = (uint16_t)focus_after_delete(
            task->state.delete_visible_index,
            repository->total_count);
        const uint16_t target_offset =
            repository->total_count == 0U
                ? 0U
                : (uint16_t)(
                      target_index -
                      target_index %
                          APP_UI_WALLPAPER_PAGE_ITEMS);
        if (repository->page_offset != target_offset) {
            task->repository_refresh_offset = target_offset;
            if (enqueue_worker_command(
                    task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
                    target_offset)) {
                task->repository_refresh_pending = false;
            } else {
                task->repository_refresh_pending = true;
            }
            return false;
        }
        if (!wallpaper_state_set_repository_page_after_delete(
                &task->state, task->state.delete_visible_index,
                repository->total_count,
                repository->custom_capacity,
                repository->page_offset,
                repository->items, repository->item_count)) {
            task->repository_refresh_offset = target_offset;
            task->repository_refresh_pending = true;
            return false;
        }
        task->state.delete_refresh_pending = false;
        task->state.delete_visible_index =
            WALLPAPER_NO_VISIBLE_INDEX;
        task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
        task->pending_delete_item_id = WALLPAPER_NO_ITEM_ID;
        task->repository_refresh_pending = false;
        clear_playback_permission(task);
        (void)release_io_owner(
            task, TASK_WALLPAPER_IO_OWNER_DELETE);
        return true;
    }
    if (result->type == TASK_WALLPAPER_RESULT_BLE_STATUS) {
        const task_wallpaper_ble_result_t *ble = &result->payload.ble;
        if (task->delete_state ==
                APP_UI_WALLPAPER_DELETE_PENDING &&
            (ble->status == APP_UI_WALLPAPER_BLE_STATUS_PAIRING ||
             ble->status ==
                 APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING)) {
            return false;
        }
        return wallpaper_state_set_ble_status(
            &task->state, ble->lifecycle, ble->status,
            ble->passkey_text, ble->error_code,
            ble->rebind_error_code, ble->rebind_state,
            ble->rebind_seconds_remaining);
    }
    if (result->type == TASK_WALLPAPER_RESULT_TRANSFER_STATUS) {
        const task_wallpaper_transfer_result_t *transfer =
            &result->payload.transfer;
        if (task->delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING) {
            return false;
        }
        if (transfer->total_bytes != 0U &&
            task->delete_state != APP_UI_WALLPAPER_DELETE_PENDING) {
            task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
        }
        return wallpaper_state_set_transfer_status(
            &task->state, transfer->received_bytes,
            transfer->total_bytes, transfer->error_code);
    }
    if (result->type == TASK_WALLPAPER_RESULT_COMMIT_COMPLETE) {
        if (task_wallpaper_io_owner(task) ==
            TASK_WALLPAPER_IO_OWNER_DELETE) {
            return false;
        }
        if (result->payload.commit.item_id == WALLPAPER_NO_ITEM_ID) {
            return false;
        }
        task->repository_refresh_offset = task->state.page_offset;
        if (enqueue_worker_command(
                task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
                task->repository_refresh_offset)) {
            task->repository_refresh_pending = false;
        } else {
            task->repository_refresh_pending = true;
        }
        return true;
    }
    if (result->type == TASK_WALLPAPER_RESULT_DELETE_ITEM) {
        const task_wallpaper_delete_result_t *deleted =
            &result->payload.delete_item;
        if (task->delete_state != APP_UI_WALLPAPER_DELETE_PENDING ||
            deleted->item_id != task->pending_delete_item_id) {
            return false;
        }
        if (deleted->result == TASK_WALLPAPER_DELETE_RESULT_OK) {
            task->state.error_code = APP_UI_WALLPAPER_ERROR_NONE;
            task->state.delete_refresh_pending = true;
            return false;
        }
        task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
        task->pending_delete_item_id = WALLPAPER_NO_ITEM_ID;
        task->state.delete_refresh_pending = false;
        task->state.delete_visible_index =
            WALLPAPER_NO_VISIBLE_INDEX;
        (void)release_io_owner(
            task, TASK_WALLPAPER_IO_OWNER_DELETE);
        task->state.error_code =
            APP_UI_WALLPAPER_ERROR_DELETE_FAILED;
        task->repository_refresh_offset = task->state.page_offset;
        if (enqueue_worker_command(
                task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
                task->repository_refresh_offset)) {
            task->repository_refresh_pending = false;
        } else {
            task->repository_refresh_pending = true;
        }
        return true;
    }
    return false;
}

static bool drain_worker_results(task_wallpaper_t *task)
{
    bool changed = false;
    uint8_t drained = 0U;
    while (drained < task->worker_results_per_tick) {
        const uint32_t tail = atomic_load_explicit(
            &task->worker_result_queue.tail, memory_order_relaxed);
        const uint32_t head = atomic_load_explicit(
            &task->worker_result_queue.head, memory_order_acquire);
        if (tail == head) {
            break;
        }

        const task_wallpaper_worker_result_t result =
            task->worker_result_queue.entries[
                tail % TASK_WALLPAPER_WORKER_RESULT_CAPACITY];
        atomic_store_explicit(
            &task->worker_result_queue.tail, tail + 1U,
            memory_order_release);
        ++drained;
        if (atomic_load_explicit(
                &task->session_open, memory_order_acquire) &&
            result.session_epoch ==
                atomic_load_explicit(
                    &task->session_epoch, memory_order_acquire)) {
            changed = apply_worker_result(task, &result) || changed;
        }
    }
    return changed;
}

static bool retry_repository_refresh(task_wallpaper_t *task)
{
    if (!atomic_load_explicit(
            &task->session_open, memory_order_acquire) ||
        !task->repository_refresh_pending ||
        !enqueue_worker_command(
            task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
            task->repository_refresh_offset)) {
        return false;
    }
    task->repository_refresh_pending = false;
    return true;
}

bool task_wallpaper_tick(task_wallpaper_t *task, uint64_t now_ms)
{
    if (task == NULL) {
        return false;
    }
    bool changed = drain_worker_results(task);
    atomic_store_explicit(
        &task->selected_item_id, task->state.focused_item_id,
        memory_order_release);
    changed = retry_repository_refresh(task) || changed;
    if (!task->state.hold_active) {
        task->dirty = task->dirty || changed;
        return changed;
    }
    const uint8_t before = wallpaper_state_hold_percent(&task->state);
    const uint64_t elapsed =
        now_ms >= task->hold_started_ms ? now_ms - task->hold_started_ms : 0U;
    (void)wallpaper_state_update_hold(
        &task->state, elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed);
    if (wallpaper_state_hold_percent(&task->state) != before) {
        changed = true;
    }
    task->dirty = task->dirty || changed;
    return changed;
}

static uint64_t advance_session_epoch(task_wallpaper_t *task)
{
    const uint64_t current = atomic_load_explicit(
        &task->session_epoch, memory_order_relaxed);
    const uint64_t next =
        current == UINT64_MAX ? 1U : current + 1U;
    atomic_store_explicit(
        &task->session_epoch, next, memory_order_release);
    return next;
}

static bool open_session(task_wallpaper_t *task)
{
    if (!try_acquire_io_owner(
            task, TASK_WALLPAPER_IO_OWNER_LIFECYCLE)) {
        return false;
    }

    bool opened = false;
    if (!atomic_load_explicit(
            &task->session_open, memory_order_acquire) &&
        task->state.page == WALLPAPER_PAGE_HOME &&
        command_queue_has_capacity(task, 2U, false) &&
        wallpaper_state_open_app(&task->state)) {
        (void)wallpaper_state_set_ble_status(
            &task->state, APP_UI_WALLPAPER_BLE_STARTING,
            APP_UI_WALLPAPER_BLE_STATUS_IDLE, "", 0U, 0U,
            APP_UI_WALLPAPER_REBIND_IDLE, 0U);
        const uint64_t epoch = advance_session_epoch(task);
        atomic_store_explicit(
            &task->session_open, true, memory_order_release);
        enqueue_worker_command_unchecked(
            task, TASK_WALLPAPER_WORKER_RADIO_START,
            0U, 0U, epoch);
        enqueue_worker_command_unchecked(
            task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
            task->state.page_offset, 0U, epoch);
        task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
        task->pending_delete_item_id = WALLPAPER_NO_ITEM_ID;
        task->repository_refresh_pending = false;
        opened = true;
    }
    (void)release_io_owner(
        task, TASK_WALLPAPER_IO_OWNER_LIFECYCLE);
    return opened;
}

static bool close_session(
    task_wallpaper_t *task, bool request_exit)
{
    if (task_wallpaper_io_owner(task) ==
            TASK_WALLPAPER_IO_OWNER_DELETE ||
        !atomic_load_explicit(
            &task->session_open, memory_order_acquire) ||
        !command_queue_has_capacity(task, 2U, true)) {
        return false;
    }

    atomic_store_explicit(
        &task->session_open, false, memory_order_release);
    const uint64_t closed_epoch = advance_session_epoch(task);
    task->state.page = WALLPAPER_PAGE_HOME;
    wallpaper_state_clear_transient(&task->state);
    task->hold_started_ms = 0U;
    task->repository_refresh_pending = false;
    task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
    task->pending_delete_item_id = WALLPAPER_NO_ITEM_ID;
    clear_playback_permission(task);
    task->exit_requested = request_exit;
    enqueue_worker_command_unchecked(
        task, TASK_WALLPAPER_WORKER_CANCEL_TRANSFER, 0U, 0U,
        closed_epoch);
    enqueue_worker_command_unchecked(
        task, TASK_WALLPAPER_WORKER_RADIO_STOP, 0U, 0U,
        closed_epoch);
    return true;
}

static bool navigate(
    task_wallpaper_t *task, bool forward)
{
    if (task->delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING ||
        wallpaper_state_is_empty(&task->state)) {
        return false;
    }
    const int8_t direction = forward ? 1 : -1;
    if (task->state.transition_active &&
        task->state.transition_direction == direction) {
        return false;
    }
    const uint16_t target =
        forward
            ? (uint16_t)(
                  (task->state.focused_visible_index + 1U) %
                  task->state.total_count)
            : (uint16_t)(
                  (task->state.focused_visible_index +
                   task->state.total_count - 1U) %
                  task->state.total_count);
    const bool target_loaded =
        target >= task->state.page_offset &&
        target < (uint16_t)(
            task->state.page_offset + task->state.item_count);
    if (!target_loaded &&
        !command_queue_has_capacity(task, 1U, false)) {
        return false;
    }
    if (task->state.transition_active) {
        wallpaper_state_cancel_transition(&task->state);
    }
    const bool changed =
        forward ? wallpaper_state_focus_next(&task->state)
                : wallpaper_state_focus_previous(&task->state);
    if (!changed) {
        return false;
    }
    task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
    if (!target_loaded) {
        const uint16_t target_offset = (uint16_t)(
            target -
            target % APP_UI_WALLPAPER_PAGE_ITEMS);
        enqueue_worker_command_unchecked(
            task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
            target_offset, 0U,
            atomic_load_explicit(
                &task->session_epoch, memory_order_acquire));
    }
    return true;
}

static bool wallpaper_delete_allowed(const task_wallpaper_t *task)
{
    return task != NULL &&
           atomic_load_explicit(
               &task->session_open, memory_order_acquire) &&
           task_wallpaper_io_owner(task) ==
               TASK_WALLPAPER_IO_OWNER_IDLE &&
           task->state.total_count > 0U &&
           task->state.ble_status !=
               APP_UI_WALLPAPER_BLE_STATUS_PAIRING &&
           task->state.ble_status !=
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING;
}

static bool wallpaper_item_is_visible(
    const task_wallpaper_t *task, uint32_t item_id)
{
    if (item_id == WALLPAPER_NO_ITEM_ID) {
        return false;
    }
    for (uint8_t index = 0U; index < task->state.item_count; ++index) {
        if (task->state.items[index].item_id == item_id &&
            task->state.items[index].available != 0U) {
            return true;
        }
    }
    return false;
}

static void publish_delete_failure(
    task_wallpaper_t *task, bool refresh_repository)
{
    task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
    task->pending_delete_item_id = WALLPAPER_NO_ITEM_ID;
    task->state.delete_refresh_pending = false;
    task->state.delete_visible_index =
        WALLPAPER_NO_VISIBLE_INDEX;
    task->state.error_code = APP_UI_WALLPAPER_ERROR_DELETE_FAILED;
    if (!refresh_repository) {
        return;
    }
    task->repository_refresh_offset = task->state.page_offset;
    if (enqueue_worker_command(
            task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
            task->repository_refresh_offset)) {
        task->repository_refresh_pending = false;
    } else {
        task->repository_refresh_pending = true;
    }
}

static bool enqueue_delete(
    task_wallpaper_t *task, uint32_t item_id)
{
    if (!wallpaper_delete_allowed(task)) {
        return false;
    }
    if (item_id != task->state.focused_item_id ||
        !wallpaper_item_is_visible(task, item_id)) {
        publish_delete_failure(task, true);
        return true;
    }
    if (!command_queue_has_capacity(task, 1U, false)) {
        publish_delete_failure(task, false);
        return true;
    }
    if (!try_acquire_io_owner(
            task, TASK_WALLPAPER_IO_OWNER_DELETE)) {
        return false;
    }
    task->pending_delete_item_id = item_id;
    task->state.delete_visible_index =
        task->state.focused_visible_index;
    task->state.error_code = APP_UI_WALLPAPER_ERROR_NONE;
    enqueue_worker_command_unchecked(
        task, TASK_WALLPAPER_WORKER_DELETE_ITEM, 0U, item_id,
        atomic_load_explicit(
            &task->session_epoch, memory_order_acquire));
    task->delete_state = APP_UI_WALLPAPER_DELETE_PENDING;
    return true;
}

bool task_wallpaper_handle_command(task_wallpaper_t *task,
                                   const app_ui_command_t *command,
                                   uint64_t now_ms)
{
    if (task == NULL || command == NULL ||
        command->app_id != APP_ID_WALLPAPER) {
        return false;
    }
    bool changed = false;
    if (command->type == APP_UI_CMD_REQUEST_STATE) {
        task->exit_requested = false;
        task->dirty = true;
        return true;
    } else if (command->type == APP_UI_CMD_OPEN_APP) {
        task->exit_requested = false;
        changed = open_session(task);
    } else if (command->type == APP_UI_CMD_HOLD_BEGIN) {
        task->exit_requested = false;
        changed =
            task_wallpaper_io_owner(task) !=
                TASK_WALLPAPER_IO_OWNER_DELETE &&
            wallpaper_state_begin_hold(&task->state);
        if (changed) {
            task->hold_started_ms = now_ms;
        }
    } else if (command->type == APP_UI_CMD_HOLD_RELEASE) {
        if (task->state.hold_active) {
            const uint64_t elapsed =
                now_ms >= task->hold_started_ms
                    ? now_ms - task->hold_started_ms : 0U;
            (void)wallpaper_state_update_hold(
                &task->state,
                elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed);
            const bool ready = task->state.hold_ready;
            const wallpaper_page_t page = task->state.page;
            if (ready && page == WALLPAPER_PAGE_CAROUSEL) {
                changed = close_session(task, true);
            } else {
                changed = wallpaper_state_release_hold(&task->state);
                task->hold_started_ms = 0U;
            }
        }
    } else if (command->type == APP_UI_CMD_HOLD_CANCEL) {
        changed = task->state.hold_active || task->exit_requested;
        wallpaper_state_cancel_hold(&task->state);
        task->hold_started_ms = 0U;
        task->exit_requested = false;
    } else if (command->type == APP_UI_CMD_WALLPAPER_SELECT) {
        if (task->delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING) {
            changed = false;
        } else {
            const bool cancels_transition =
                task->state.transition_active &&
                command->payload.wallpaper_select.item_id ==
                    task->state.focused_item_id;
            const uint16_t restore_offset =
                committed_page_offset(&task->state);
            changed = wallpaper_state_select_item(
                &task->state,
                command->payload.wallpaper_select.item_id);
            if (changed && cancels_transition &&
                task->state.page_offset != restore_offset) {
                task->repository_refresh_offset =
                    restore_offset;
                if (enqueue_worker_command(
                        task,
                        TASK_WALLPAPER_WORKER_LOAD_PAGE,
                        restore_offset)) {
                    task->repository_refresh_pending = false;
                } else {
                    task->repository_refresh_pending = true;
                }
            }
            if (task->delete_state !=
                APP_UI_WALLPAPER_DELETE_CLOSED) {
                task->delete_state =
                    APP_UI_WALLPAPER_DELETE_CLOSED;
                changed = true;
            }
        }
    } else if (command->type ==
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) {
        const uint32_t item_id = command->payload.wallpaper_item.item_id;
        if (atomic_load_explicit(
                &task->session_open, memory_order_acquire) &&
            !(task->playback_item_id == item_id &&
              task->playback_request_sequence == command->sequence) &&
            enqueue_playback_command(
                task, TASK_WALLPAPER_WORKER_PLAYBACK_START,
                item_id, command->sequence, false)) {
            task->playback_item_id = item_id;
            task->playback_request_sequence = command->sequence;
            task->playback_permission =
                APP_UI_WALLPAPER_PLAYBACK_PENDING;
            task->state.error_code = APP_UI_WALLPAPER_ERROR_NONE;
            changed = true;
        }
    } else if (command->type == APP_UI_CMD_WALLPAPER_PLAYBACK_STOP) {
        if (task->playback_permission != APP_UI_WALLPAPER_PLAYBACK_NONE &&
            enqueue_playback_command(
                task, TASK_WALLPAPER_WORKER_PLAYBACK_STOP,
                task->playback_item_id,
                task->playback_request_sequence, true)) {
            clear_playback_permission(task);
            changed = true;
        }
    } else if (command->type == APP_UI_CMD_WALLPAPER_NEXT_PAGE) {
        changed = navigate(task, true);
    } else if (command->type ==
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE) {
        changed = navigate(task, false);
    } else if (
        command->type >= APP_UI_CMD_WALLPAPER_DELETE_REVEAL &&
        command->type <= APP_UI_CMD_WALLPAPER_DELETE) {
        if (task->delete_state == APP_UI_WALLPAPER_DELETE_PENDING) {
            changed = false;
        } else if (
            command->type == APP_UI_CMD_WALLPAPER_DELETE_REVEAL) {
            if (wallpaper_delete_allowed(task) &&
                task->delete_state ==
                    APP_UI_WALLPAPER_DELETE_CLOSED) {
                task->delete_state =
                    APP_UI_WALLPAPER_DELETE_REVEALED;
                changed = true;
            }
        } else if (
            command->type == APP_UI_CMD_WALLPAPER_DELETE_ARM) {
            if (wallpaper_delete_allowed(task) &&
                task->delete_state ==
                    APP_UI_WALLPAPER_DELETE_REVEALED) {
                task->delete_state = APP_UI_WALLPAPER_DELETE_ARMED;
                changed = true;
            }
        } else if (
            command->type == APP_UI_CMD_WALLPAPER_DELETE_CLOSE) {
            changed = true;
            task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
        } else {
            if (task->delete_state !=
                APP_UI_WALLPAPER_DELETE_ARMED) {
                changed = false;
            } else {
                changed = enqueue_delete(
                    task,
                    command->payload.wallpaper_item.item_id);
            }
        }
    } else if (command->type == APP_UI_CMD_CLOSE_APP) {
        task->exit_requested = false;
        changed = close_session(task, false);
    }
    atomic_store_explicit(
        &task->selected_item_id, task->state.focused_item_id,
        memory_order_release);
    task->dirty = task->dirty || changed;
    return changed;
}

bool task_wallpaper_take_state(task_wallpaper_t *task, uint64_t now_ms,
                               app_ui_msg_t *message)
{
    if (task == NULL || message == NULL || !task->dirty) {
        return false;
    }
    *message = (app_ui_msg_t)APP_UI_MSG_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    message->sequence = task->sequence++;
    message->timestamp_ms = now_ms;
    message->payload.wallpaper.selected_item_id =
        task->state.focused_item_id;
    message->payload.wallpaper.playback_item_id =
        task->playback_item_id;
    message->payload.wallpaper.playback_request_sequence =
        task->playback_request_sequence;
    message->payload.wallpaper.playback_permission =
        task->playback_permission;
    message->payload.wallpaper.transfer_received_bytes =
        task->state.transfer_received_bytes;
    message->payload.wallpaper.transfer_total_bytes =
        task->state.transfer_total_bytes;
    message->payload.wallpaper.total_count =
        task->state.total_count;
    message->payload.wallpaper.custom_capacity =
        task->state.custom_capacity;
    message->payload.wallpaper.page_offset =
        task->state.page_offset;
    message->payload.wallpaper.error_code =
        task->state.error_code;
    message->payload.wallpaper.item_count =
        task->state.item_count;
    message->payload.wallpaper.page = (uint8_t)task->state.page;
    message->payload.wallpaper.hold_active =
        task->state.hold_active ? 1U : 0U;
    message->payload.wallpaper.hold_percent =
        wallpaper_state_hold_percent(&task->state);
    message->payload.wallpaper.exit_requested =
        task->exit_requested ? 1U : 0U;
    message->payload.wallpaper.ble_lifecycle =
        task->state.ble_lifecycle;
    message->payload.wallpaper.ble_status =
        task->state.ble_status;
    message->payload.wallpaper.delete_state =
        task->delete_state;
    message->payload.wallpaper.focused_visible_index =
        task->state.focused_visible_index;
    message->payload.wallpaper.transition_target_visible_index =
        task->state.transition_target_visible_index;
    message->payload.wallpaper.transition_direction =
        task->state.transition_direction;
    message->payload.wallpaper.transition_active =
        task->state.transition_active ? 1U : 0U;
    message->payload.wallpaper.rebind_error_code =
        task->state.rebind_error_code;
    message->payload.wallpaper.rebind_state =
        task->state.rebind_state;
    message->payload.wallpaper.rebind_seconds_remaining =
        task->state.rebind_seconds_remaining;
    memcpy(message->payload.wallpaper.passkey_text,
           task->state.passkey_text,
           sizeof(message->payload.wallpaper.passkey_text));
    memcpy(message->payload.wallpaper.items, task->state.items,
           sizeof(message->payload.wallpaper.items));
    task->dirty = false;
    return true;
}
