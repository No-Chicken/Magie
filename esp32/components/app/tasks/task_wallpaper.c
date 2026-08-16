#include "task_wallpaper.h"

#include <stddef.h>
#include <string.h>

#include "eebadge/events/wallpaper_navigation.h"

#define TASK_WALLPAPER_CRITICAL_COMMAND_RESERVE 3U
#define TASK_WALLPAPER_DELETE_RESULT_SLOTS 2U
#define TASK_WALLPAPER_MAX_CUSTOM_CAPACITY 8U
#define TASK_WALLPAPER_BUILTIN_COUNT 4U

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
        &task->io_owner, &expected, TASK_WALLPAPER_IO_OWNER_IDLE,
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
    const uint32_t limit = critical
        ? TASK_WALLPAPER_WORKER_COMMAND_CAPACITY
        : TASK_WALLPAPER_WORKER_COMMAND_CAPACITY -
              TASK_WALLPAPER_CRITICAL_COMMAND_RESERVE;
    const uint32_t used = command_queue_used(task);
    return used <= limit && count <= limit - used;
}

static void enqueue_worker_command_unchecked(
    task_wallpaper_t *task,
    const task_wallpaper_worker_command_t *command)
{
    const uint32_t head = atomic_load_explicit(
        &task->worker_command_queue.head, memory_order_relaxed);
    task->worker_command_queue
        .entries[head % TASK_WALLPAPER_WORKER_COMMAND_CAPACITY] =
        *command;
    atomic_store_explicit(
        &task->worker_command_queue.head, head + 1U,
        memory_order_release);
}

static bool reserve_worker_slot(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_t **command)
{
    if (task == NULL || command == NULL ||
        !command_queue_has_capacity(task, 1U, false)) {
        return false;
    }
    const uint32_t head = atomic_load_explicit(
        &task->worker_command_queue.head, memory_order_relaxed);
    *command = &task->worker_command_queue.entries[
        head % TASK_WALLPAPER_WORKER_COMMAND_CAPACITY];
    return true;
}

static void commit_reserved_worker_slot(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_t *command)
{
    (void)command;
    const uint32_t head = atomic_load_explicit(
        &task->worker_command_queue.head, memory_order_relaxed);
    atomic_store_explicit(
        &task->worker_command_queue.head, head + 1U,
        memory_order_release);
}

static void cancel_reserved_worker_slot(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_t *command)
{
    (void)task;
    (void)command;
}

static uint64_t advance_epoch(_Atomic uint64_t *epoch)
{
    const uint64_t current = atomic_load_explicit(
        epoch, memory_order_relaxed);
    const uint64_t next = current == UINT64_MAX ? 1U : current + 1U;
    atomic_store_explicit(epoch, next, memory_order_release);
    return next;
}

static uint32_t next_nonzero_u32(uint32_t *value)
{
    ++*value;
    if (*value == 0U) {
        ++*value;
    }
    return *value;
}

static task_wallpaper_worker_command_t make_projection_load(
    const task_wallpaper_t *task, uint32_t item_id,
    uint16_t selected_visible_index,
    uint32_t navigation_request_sequence,
    uint32_t projection_generation,
    uint32_t worker_request_sequence)
{
    return (task_wallpaper_worker_command_t){
        .catalog_epoch = atomic_load_explicit(
            &task->catalog_epoch, memory_order_acquire),
        .type = TASK_WALLPAPER_WORKER_LOAD_CAROUSEL,
        .item_id = item_id,
        .request_sequence = worker_request_sequence,
        .projection_generation = projection_generation,
        .navigation_request_sequence = navigation_request_sequence,
        .selected_visible_index = selected_visible_index,
    };
}

static void begin_projection(
    task_wallpaper_t *task, uint32_t projection_generation,
    uint32_t worker_request_sequence,
    uint32_t navigation_request_sequence,
    uint32_t requested_item_id, uint16_t requested_former_index,
    uint8_t selection_reason, uint64_t now_ms)
{
    task->navigation_projection_started_ms = now_ms;
    task->navigation_projection_requested_item_id = requested_item_id;
    task->navigation_projection_requested_former_index =
        requested_former_index;
    task->navigation_projection_attempts = 1U;
    task->navigation_projection_selection_reason = selection_reason;
    task->latest_catalog_request_sequence = worker_request_sequence;
    task->state.navigation.projection =
        (app_ui_wallpaper_projection_state_t){
            .generation = projection_generation,
            .navigation_request_sequence = navigation_request_sequence,
            .worker_request_sequence = worker_request_sequence,
            .catalog_revision =
                task->state.navigation.selection.catalog_revision,
            .current_item_id = requested_item_id,
            .current_visible_index = requested_former_index,
            .status = APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT,
            .reason = APP_UI_WALLPAPER_NAV_REASON_NONE,
        };
    task->catalog_refresh_pending = false;
}

static bool enqueue_catalog_request(
    task_wallpaper_t *task, uint32_t selected_item_id,
    uint16_t selected_visible_index,
    uint32_t navigation_request_sequence,
    uint8_t selection_reason, bool reuse_projection_generation,
    uint64_t now_ms)
{
    if (task == NULL ||
        !atomic_load_explicit(&task->catalog_open,
                              memory_order_acquire)) {
        return false;
    }
    task_wallpaper_worker_command_t *slot = NULL;
    if (!reserve_worker_slot(task, &slot)) {
        return false;
    }
    const uint32_t projection_generation =
        reuse_projection_generation
            ? task->state.navigation.projection.generation
            : next_nonzero_u32(
                  &task->state.navigation.projection.generation);
    if (projection_generation == 0U) {
        cancel_reserved_worker_slot(task, slot);
        return false;
    }
    const uint32_t worker_request_sequence =
        next_nonzero_u32(&task->worker_request_sequence);
    *slot = make_projection_load(
        task, selected_item_id, selected_visible_index,
        navigation_request_sequence, projection_generation,
        worker_request_sequence);
    begin_projection(
        task, projection_generation, worker_request_sequence,
        navigation_request_sequence, selected_item_id,
        selected_visible_index, selection_reason, now_ms);
    commit_reserved_worker_slot(task, slot);
    return true;
}

static bool enqueue_catalog_item_command(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_type_t type,
    uint32_t item_id, uint32_t request_sequence, bool critical)
{
    if (task == NULL ||
        !atomic_load_explicit(&task->catalog_open,
                              memory_order_acquire) ||
        !command_queue_has_capacity(task, 1U, critical)) {
        return false;
    }
    enqueue_worker_command_unchecked(
        task,
        &(task_wallpaper_worker_command_t){
            .catalog_epoch = atomic_load_explicit(
                &task->catalog_epoch, memory_order_acquire),
            .type = type,
            .item_id = item_id,
            .request_sequence = request_sequence,
        });
    return true;
}

static void clear_playback_permission(task_wallpaper_t *task)
{
    task->playback_item_id = WALLPAPER_NO_ITEM_ID;
    task->playback_request_sequence = 0U;
    task->playback_permission = APP_UI_WALLPAPER_PLAYBACK_NONE;
}

static void cancel_pending_playback_start(task_wallpaper_t *task)
{
    task->playback_start_pending = false;
    task->pending_playback_item_id = WALLPAPER_NO_ITEM_ID;
    task->pending_playback_request_sequence = 0U;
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
    atomic_init(&task->catalog_epoch, 0U);
    atomic_init(&task->radio_epoch, 0U);
    atomic_init(&task->catalog_open, false);
    atomic_init(&task->radio_open, false);
    atomic_init(&task->io_owner, TASK_WALLPAPER_IO_OWNER_IDLE);
    atomic_init(&task->selected_item_id, WALLPAPER_NO_ITEM_ID);
    task->navigation_projection_requested_former_index =
        WALLPAPER_NO_VISIBLE_INDEX;
    task->refresh_visible_index = WALLPAPER_NO_VISIBLE_INDEX;
    task->worker_results_per_tick =
        TASK_WALLPAPER_DEFAULT_RESULTS_PER_TICK;
}

uint64_t task_wallpaper_catalog_epoch(const task_wallpaper_t *task)
{
    return task == NULL ? 0U : atomic_load_explicit(
        &task->catalog_epoch, memory_order_acquire);
}

uint64_t task_wallpaper_radio_epoch(const task_wallpaper_t *task)
{
    return task == NULL ? 0U : atomic_load_explicit(
        &task->radio_epoch, memory_order_acquire);
}

bool task_wallpaper_catalog_epoch_is_current(
    const task_wallpaper_t *task, uint64_t catalog_epoch)
{
    return task != NULL && catalog_epoch != 0U &&
           atomic_load_explicit(
               &task->catalog_open, memory_order_acquire) &&
           catalog_epoch == atomic_load_explicit(
               &task->catalog_epoch, memory_order_acquire);
}

bool task_wallpaper_radio_epoch_is_current(
    const task_wallpaper_t *task, uint64_t radio_epoch)
{
    return task != NULL && radio_epoch != 0U &&
           atomic_load_explicit(
               &task->radio_open, memory_order_acquire) &&
           radio_epoch == atomic_load_explicit(
               &task->radio_epoch, memory_order_acquire);
}

uint32_t task_wallpaper_selected_item_id(
    const task_wallpaper_t *task)
{
    return task == NULL ? 0U : atomic_load_explicit(
        &task->selected_item_id, memory_order_acquire);
}

task_wallpaper_io_owner_t task_wallpaper_io_owner(
    const task_wallpaper_t *task)
{
    return task == NULL ? TASK_WALLPAPER_IO_OWNER_IDLE
                        : atomic_load_explicit(
                              &task->io_owner, memory_order_acquire);
}

bool task_wallpaper_try_acquire_transfer(task_wallpaper_t *task)
{
    return task != NULL &&
           atomic_load_explicit(&task->radio_open,
                                memory_order_acquire) &&
           try_acquire_io_owner(task, TASK_WALLPAPER_IO_OWNER_TRANSFER);
}

bool task_wallpaper_release_transfer(task_wallpaper_t *task)
{
    return release_io_owner(task, TASK_WALLPAPER_IO_OWNER_TRANSFER);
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
    if (!task_wallpaper_try_acquire_lifecycle(task, previous_owner)) {
        return false;
    }
    if (atomic_load_explicit(&task->radio_open,
                             memory_order_acquire)) {
        (void)task_wallpaper_rollback_lifecycle(task, *previous_owner);
        return false;
    }
    return true;
}

bool task_wallpaper_release_lifecycle(task_wallpaper_t *task)
{
    return release_io_owner(task, TASK_WALLPAPER_IO_OWNER_LIFECYCLE);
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

static bool result_is_catalog_domain(
    task_wallpaper_worker_result_type_t type)
{
    return type == TASK_WALLPAPER_RESULT_CATALOG ||
           type == TASK_WALLPAPER_RESULT_COMMIT_COMPLETE ||
           type == TASK_WALLPAPER_RESULT_DELETE_ITEM ||
           type == TASK_WALLPAPER_RESULT_PLAYBACK_GATE ||
           type == TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED;
}

static bool result_is_current(
    const task_wallpaper_t *task,
    const task_wallpaper_worker_result_t *result)
{
    if (result_is_catalog_domain(result->type)) {
        return atomic_load_explicit(&task->catalog_open,
                                    memory_order_acquire) &&
               result->catalog_epoch != 0U &&
               result->catalog_epoch == atomic_load_explicit(
                   &task->catalog_epoch, memory_order_acquire);
    }
    return atomic_load_explicit(&task->radio_open,
                                memory_order_acquire) &&
           result->radio_epoch != 0U &&
           result->radio_epoch == atomic_load_explicit(
               &task->radio_epoch, memory_order_acquire);
}

bool task_wallpaper_enqueue_worker_result(
    task_wallpaper_t *task,
    const task_wallpaper_worker_result_t *result)
{
    if (task == NULL || result == NULL ||
        result->type > TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED ||
        !result_is_current(task, result)) {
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
    if (!result_is_current(task, result)) {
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
    if (command->type == TASK_WALLPAPER_WORKER_RADIO_START) {
        return atomic_load_explicit(&task->radio_open,
                                    memory_order_acquire) &&
               command->radio_epoch != 0U &&
               command->radio_epoch == atomic_load_explicit(
                   &task->radio_epoch, memory_order_acquire);
    }
    const bool catalog_current =
        atomic_load_explicit(&task->catalog_open,
                             memory_order_acquire) &&
        command->catalog_epoch != 0U &&
        command->catalog_epoch == atomic_load_explicit(
            &task->catalog_epoch, memory_order_acquire);
    if (!catalog_current ||
        command->type != TASK_WALLPAPER_WORKER_LOAD_CAROUSEL) {
        return catalog_current;
    }
    return task->state.navigation.projection.status ==
               APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT &&
           command->request_sequence ==
               task->state.navigation.projection.worker_request_sequence &&
           command->projection_generation ==
               task->state.navigation.projection.generation &&
           command->navigation_request_sequence ==
               task->state.navigation.projection
                   .navigation_request_sequence;
}

static bool delete_result_slots_available(
    const task_wallpaper_t *task)
{
    const uint32_t head = atomic_load_explicit(
        &task->worker_result_queue.head, memory_order_relaxed);
    const uint32_t tail = atomic_load_explicit(
        &task->worker_result_queue.tail, memory_order_acquire);
    return head - tail <= TASK_WALLPAPER_WORKER_RESULT_CAPACITY -
                              TASK_WALLPAPER_DELETE_RESULT_SLOTS;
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
            &task->worker_command_queue.tail, memory_order_relaxed);
        const uint32_t head = atomic_load_explicit(
            &task->worker_command_queue.head, memory_order_acquire);
        if (tail == head) {
            return false;
        }
        const task_wallpaper_worker_command_t candidate =
            task->worker_command_queue.entries[
                tail % TASK_WALLPAPER_WORKER_COMMAND_CAPACITY];
        if (candidate.type == TASK_WALLPAPER_WORKER_DELETE_ITEM &&
            !delete_result_slots_available(task)) {
            return false;
        }
        atomic_store_explicit(
            &task->worker_command_queue.tail, tail + 1U,
            memory_order_release);
        *command = candidate;
        return true;
    }
}

static void schedule_catalog_refresh(
    task_wallpaper_t *task, uint32_t item_id,
    uint16_t visible_index, uint32_t navigation_request_sequence,
    uint8_t selection_reason, bool reuse_projection_generation,
    uint64_t now_ms)
{
    task->refresh_item_id = item_id;
    task->refresh_visible_index = visible_index;
    task->refresh_navigation_request_sequence =
        navigation_request_sequence;
    task->refresh_selection_reason = selection_reason;
    task->refresh_reuse_projection_generation =
        reuse_projection_generation;
    if (!enqueue_catalog_request(
            task, item_id, visible_index,
            navigation_request_sequence, selection_reason,
            reuse_projection_generation, now_ms)) {
        const uint32_t projection_generation = next_nonzero_u32(
            &task->state.navigation.projection.generation);
        const uint32_t worker_request_sequence = next_nonzero_u32(
            &task->worker_request_sequence);
        begin_projection(
            task, projection_generation, worker_request_sequence,
            navigation_request_sequence, item_id, visible_index,
            selection_reason, now_ms);
        task->navigation_projection_attempts = 0U;
        task->refresh_reuse_projection_generation = true;
        task->catalog_refresh_pending = true;
    }
}

static bool slots_are_zero(
    const task_wallpaper_normalized_projection_result_t *projection)
{
    const app_ui_wallpaper_slot_t zero = {0};
    return memcmp(&projection->previous, &zero, sizeof(zero)) == 0 &&
           memcmp(&projection->current, &zero, sizeof(zero)) == 0 &&
           memcmp(&projection->next, &zero, sizeof(zero)) == 0;
}

static bool normalized_projection_is_valid(
    const task_wallpaper_t *task,
    const task_wallpaper_normalized_projection_result_t *projection,
    app_ui_wallpaper_carousel_state_t *carousel)
{
    if (task == NULL || projection == NULL || carousel == NULL ||
        projection->worker_request_sequence == 0U ||
        projection->projection_generation == 0U ||
        projection->validated_catalog_revision == 0U ||
        projection->worker_request_sequence !=
            task->state.navigation.projection.worker_request_sequence ||
        projection->projection_generation !=
            task->state.navigation.projection.generation ||
        projection->requested_item_id !=
            task->navigation_projection_requested_item_id ||
        projection->requested_former_visible_index !=
            task->navigation_projection_requested_former_index ||
        projection->custom_capacity >
            TASK_WALLPAPER_MAX_CUSTOM_CAPACITY ||
        projection->total_count >
            projection->custom_capacity +
                TASK_WALLPAPER_BUILTIN_COUNT ||
        projection->normalization_reason >
            TASK_WALLPAPER_NORMALIZATION_EMPTY ||
        projection->reserved != 0U) {
        return false;
    }

    memset(carousel, 0, sizeof(*carousel));
    carousel->catalog_revision =
        projection->validated_catalog_revision;
    carousel->selected_item_id = projection->selected_item_id;
    carousel->selected_visible_index =
        projection->selected_visible_index;
    carousel->total_count = projection->total_count;
    carousel->previous = projection->previous;
    carousel->current = projection->current;
    carousel->next = projection->next;
    carousel->transition_target_item_id = projection->selected_item_id;
    carousel->transition_target_visible_index =
        projection->selected_visible_index;

    if (projection->normalization_reason ==
        TASK_WALLPAPER_NORMALIZATION_EMPTY) {
        carousel->selected_visible_index = WALLPAPER_NO_VISIBLE_INDEX;
        carousel->transition_target_visible_index =
            WALLPAPER_NO_VISIBLE_INDEX;
        return projection->total_count == 0U &&
               projection->selected_item_id == 0U &&
               projection->replacement_item_id == 0U &&
               projection->selected_visible_index == UINT16_MAX &&
               projection->replacement_visible_index == UINT16_MAX &&
               slots_are_zero(projection);
    }
    if (projection->total_count == 0U ||
        projection->selected_visible_index >=
            projection->total_count ||
        projection->selected_item_id == 0U ||
        projection->current.valid != 1U ||
        projection->current.visible_index !=
            projection->selected_visible_index ||
        projection->current.item.item_id !=
            projection->selected_item_id) {
        return false;
    }
    if (projection->normalization_reason ==
        TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM) {
        if (projection->selected_item_id !=
                projection->requested_item_id ||
            projection->replacement_item_id != 0U ||
            projection->replacement_visible_index != UINT16_MAX) {
            return false;
        }
    } else {
        const bool former = projection->normalization_reason ==
            TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX;
        const bool former_in_range =
            projection->requested_former_visible_index <
            projection->total_count;
        const uint16_t expected_index = former_in_range
            ? projection->requested_former_visible_index
            : (uint16_t)(projection->total_count - 1U);
        if (projection->requested_item_id ==
                projection->selected_item_id ||
            projection->replacement_item_id !=
                projection->selected_item_id ||
            projection->replacement_visible_index !=
                projection->selected_visible_index ||
            projection->selected_visible_index != expected_index ||
            former != former_in_range) {
            return false;
        }
    }
    wallpaper_state_t candidate = task->state;
    return wallpaper_state_set_projected_carousel(
        &candidate, carousel);
}

static void install_selection(
    task_wallpaper_t *task, uint32_t item_id,
    uint16_t visible_index, uint32_t catalog_revision,
    uint8_t selection_reason)
{
    app_ui_wallpaper_committed_selection_t *selection =
        &task->state.navigation.selection;
    const bool identity_changed = selection->item_id != item_id;
    const bool index_changed =
        !identity_changed && selection->visible_index != visible_index;
    if (identity_changed) {
        (void)next_nonzero_u32(&selection->generation);
    }
    selection->item_id = item_id;
    selection->catalog_revision = catalog_revision;
    selection->visible_index = visible_index;
    if (identity_changed) {
        selection->reason = selection_reason;
    } else if (index_changed) {
        selection->reason = APP_UI_WALLPAPER_SELECTION_REORDER;
    }
    selection->reserved = 0U;
    atomic_store_explicit(
        &task->selected_item_id, item_id, memory_order_release);
}

static bool canonical_projection_is_active(
    const task_wallpaper_t *task)
{
    return task->state.navigation.receipt.result ==
               APP_UI_WALLPAPER_NAV_ACCEPTED &&
           task->state.navigation.receipt.projecting == 1U &&
           task->state.navigation.projection.navigation_request_sequence ==
               task->state.navigation.receipt.request_sequence;
}

static void terminalize_accepted_navigation(
    task_wallpaper_t *task,
    app_ui_wallpaper_navigation_result_t result,
    app_ui_wallpaper_navigation_reason_t reason)
{
    if (!canonical_projection_is_active(task)) {
        return;
    }
    task->state.navigation.receipt.result = (uint8_t)result;
    task->state.navigation.receipt.reason = (uint8_t)reason;
    task->state.navigation.receipt.projecting = 0U;
}

static void degrade_current_projection(task_wallpaper_t *task)
{
    task->navigation_projection_exhausted_generation =
        task->state.navigation.projection.generation;
    const uint32_t exhausted =
        task->state.navigation.projection.worker_request_sequence;
    task->navigation_projection_exhausted_worker_sequence = exhausted;
    task->latest_catalog_request_sequence =
        next_nonzero_u32(&task->worker_request_sequence);
    task->state.navigation.projection.status =
        APP_UI_WALLPAPER_PROJECTION_DEGRADED;
    task->state.navigation.projection.reason =
        APP_UI_WALLPAPER_NAV_REASON_WORKER_TIMEOUT;
    terminalize_accepted_navigation(
        task, APP_UI_WALLPAPER_NAV_DEGRADED,
        APP_UI_WALLPAPER_NAV_REASON_WORKER_TIMEOUT);
}

static bool retry_current_projection(
    task_wallpaper_t *task, uint64_t now_ms)
{
    if (task->navigation_projection_attempts >=
        TASK_WALLPAPER_NAV_PROJECTION_MAX_ATTEMPTS) {
        degrade_current_projection(task);
        return true;
    }
    const uint8_t next_attempt =
        (uint8_t)(task->navigation_projection_attempts + 1U);
    const uint32_t projection_generation =
        task->state.navigation.projection.generation;
    const uint32_t navigation_request_sequence =
        task->state.navigation.projection.navigation_request_sequence;
    const uint8_t selection_reason =
        task->navigation_projection_selection_reason;
    if (!enqueue_catalog_request(
            task, task->navigation_projection_requested_item_id,
            task->navigation_projection_requested_former_index,
            navigation_request_sequence, selection_reason, true,
            now_ms)) {
        return false;
    }
    task->state.navigation.projection.generation =
        projection_generation;
    task->navigation_projection_attempts = next_attempt;
    return true;
}

static bool apply_normalized_projection(
    task_wallpaper_t *task,
    const task_wallpaper_normalized_projection_result_t *projection,
    uint64_t now_ms)
{
    if (task->state.navigation.projection.status !=
            APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT ||
        (projection->projection_generation ==
             task->navigation_projection_exhausted_generation &&
         projection->worker_request_sequence ==
             task->navigation_projection_exhausted_worker_sequence) ||
        projection->worker_request_sequence !=
            task->state.navigation.projection.worker_request_sequence) {
        return false;
    }
    app_ui_wallpaper_carousel_state_t carousel = {0};
    if (!normalized_projection_is_valid(task, projection, &carousel)) {
        return retry_current_projection(task, now_ms);
    }

    const bool replacement =
        projection->normalization_reason !=
            TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM &&
        projection->normalization_reason !=
            TASK_WALLPAPER_NORMALIZATION_EMPTY;
    const bool empty = projection->normalization_reason ==
        TASK_WALLPAPER_NORMALIZATION_EMPTY;
    wallpaper_state_t next = task->state;
    if (!wallpaper_state_set_projected_carousel(&next, &carousel)) {
        return retry_current_projection(task, now_ms);
    }
    next.custom_capacity = projection->custom_capacity;
    task->state = next;
    install_selection(
        task, projection->selected_item_id,
        projection->selected_visible_index,
        projection->validated_catalog_revision,
        task->navigation_projection_selection_reason);
    task->state.navigation.projection.catalog_revision =
        projection->validated_catalog_revision;
    task->state.navigation.projection.current_item_id =
        projection->selected_item_id;
    task->state.navigation.projection.current_visible_index =
        projection->selected_visible_index;
    task->state.navigation.projection.status =
        APP_UI_WALLPAPER_PROJECTION_READY;
    task->state.navigation.projection.reason =
        APP_UI_WALLPAPER_NAV_REASON_NONE;
    task->latest_catalog_request_sequence =
        projection->worker_request_sequence;

    const bool accepted = canonical_projection_is_active(task);
    if (accepted && !replacement && !empty) {
        terminalize_accepted_navigation(
            task, APP_UI_WALLPAPER_NAV_APPLIED,
            APP_UI_WALLPAPER_NAV_REASON_NONE);
    } else if (accepted) {
        terminalize_accepted_navigation(
            task, APP_UI_WALLPAPER_NAV_DEGRADED,
            APP_UI_WALLPAPER_NAV_REASON_TARGET_REPLACED);
    }

    if (task->delete_state == APP_UI_WALLPAPER_DELETE_PENDING &&
        task->state.delete_refresh_pending) {
        task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
        task->pending_delete_item_id = WALLPAPER_NO_ITEM_ID;
        task->state.delete_refresh_pending = false;
        task->state.delete_visible_index = WALLPAPER_NO_VISIBLE_INDEX;
        (void)release_io_owner(task, TASK_WALLPAPER_IO_OWNER_DELETE);
    }
    if (accepted && replacement) {
        schedule_catalog_refresh(
            task, projection->selected_item_id,
            projection->selected_visible_index, 0U,
            task->navigation_projection_selection_reason, false,
            now_ms);
    }
    return true;
}

static bool apply_worker_result(
    task_wallpaper_t *task,
    const task_wallpaper_worker_result_t *result,
    uint64_t now_ms)
{
    if (result->type == TASK_WALLPAPER_RESULT_CATALOG) {
        return apply_normalized_projection(
            task, &result->payload.normalized_projection, now_ms);
    }
    if (result->type == TASK_WALLPAPER_RESULT_BLE_STATUS) {
        return wallpaper_state_set_ble_status(
            &task->state, result->payload.ble.lifecycle,
            result->payload.ble.status,
            result->payload.ble.passkey_text,
            result->payload.ble.error_code,
            result->payload.ble.rebind_error_code,
            result->payload.ble.rebind_state,
            result->payload.ble.rebind_seconds_remaining);
    }
    if (result->type == TASK_WALLPAPER_RESULT_TRANSFER_STATUS) {
        return wallpaper_state_set_transfer_status(
            &task->state, result->payload.transfer.received_bytes,
            result->payload.transfer.total_bytes,
            result->payload.transfer.error_code);
    }
    if (result->type == TASK_WALLPAPER_RESULT_PLAYBACK_GATE) {
        const task_wallpaper_playback_gate_result_t *gate =
            &result->payload.playback_gate;
        if (task->playback_permission !=
                APP_UI_WALLPAPER_PLAYBACK_PENDING ||
            gate->item_id != task->playback_item_id ||
            gate->request_sequence !=
                task->playback_request_sequence) {
            return false;
        }
        task->playback_permission = gate->allowed
            ? APP_UI_WALLPAPER_PLAYBACK_ALLOWED
            : APP_UI_WALLPAPER_PLAYBACK_DENIED;
        task->state.error_code = gate->allowed
            ? APP_UI_WALLPAPER_ERROR_NONE
            : APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE;
        return true;
    }
    if (result->type == TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED) {
        const task_wallpaper_catalog_invalidation_result_t *invalidated =
            &result->payload.catalog_invalidation;
        if (invalidated->reason >
                TASK_WALLPAPER_CATALOG_INVALIDATED_FACTORY_RESET ||
            invalidated->catalog_revision == 0U) {
            return false;
        }
        task->latest_catalog_request_sequence = 0U;
        if (invalidated->reason ==
                TASK_WALLPAPER_CATALOG_INVALIDATED_RESERVE_EVICTION ||
            invalidated->reason ==
                TASK_WALLPAPER_CATALOG_INVALIDATED_COMMIT) {
            const bool accepted = canonical_projection_is_active(task);
            const uint8_t selection_reason =
                invalidated->reason ==
                        TASK_WALLPAPER_CATALOG_INVALIDATED_RESERVE_EVICTION
                    ? APP_UI_WALLPAPER_SELECTION_RESERVE_EVICTION
                    : task->state.navigation.selection.reason;
            schedule_catalog_refresh(
                task, task->state.navigation.selection.item_id,
                task->state.navigation.selection.visible_index,
                accepted
                    ? task->state.navigation.receipt.request_sequence
                    : 0U,
                selection_reason, accepted, now_ms);
            return true;
        }
        if (invalidated->reason !=
            TASK_WALLPAPER_CATALOG_INVALIDATED_FACTORY_RESET) {
            return false;
        }

        clear_playback_permission(task);
        cancel_pending_playback_start(task);
        task->state.error_code = APP_UI_WALLPAPER_ERROR_NONE;
        terminalize_accepted_navigation(
            task, APP_UI_WALLPAPER_NAV_DEGRADED,
            APP_UI_WALLPAPER_NAV_REASON_FACTORY_RESET);
        task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
        task->pending_delete_item_id = WALLPAPER_NO_ITEM_ID;
        task->state.delete_refresh_pending = false;
        task->state.delete_visible_index = WALLPAPER_NO_VISIBLE_INDEX;
        (void)release_io_owner(task, TASK_WALLPAPER_IO_OWNER_DELETE);
        schedule_catalog_refresh(
            task, WALLPAPER_NO_ITEM_ID, WALLPAPER_NO_VISIBLE_INDEX,
            0U, APP_UI_WALLPAPER_SELECTION_FACTORY_RESET, false,
            now_ms);
        return true;
    }
    if (result->type == TASK_WALLPAPER_RESULT_COMMIT_COMPLETE) {
        const bool accepted = canonical_projection_is_active(task);
        schedule_catalog_refresh(
            task, task->state.navigation.selection.item_id,
            task->state.navigation.selection.visible_index,
            accepted
                ? task->state.navigation.receipt.request_sequence : 0U,
            task->state.navigation.selection.reason, accepted, now_ms);
        return true;
    }
    if (result->type == TASK_WALLPAPER_RESULT_DELETE_ITEM) {
        const task_wallpaper_delete_result_t *deleted =
            &result->payload.delete_item;
        if (task->delete_state != APP_UI_WALLPAPER_DELETE_PENDING ||
            deleted->item_id != task->pending_delete_item_id ||
            canonical_projection_is_active(task)) {
            return false;
        }
        if (deleted->result == TASK_WALLPAPER_DELETE_RESULT_OK) {
            task->state.error_code = APP_UI_WALLPAPER_ERROR_NONE;
            task->state.delete_refresh_pending = true;
            schedule_catalog_refresh(
                task, task->state.navigation.selection.item_id,
                task->state.delete_visible_index, 0U,
                APP_UI_WALLPAPER_SELECTION_DELETE_REPLACEMENT,
                false, now_ms);
            return true;
        }
        task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
        task->pending_delete_item_id = WALLPAPER_NO_ITEM_ID;
        task->state.delete_refresh_pending = false;
        task->state.delete_visible_index = WALLPAPER_NO_VISIBLE_INDEX;
        task->state.error_code =
            APP_UI_WALLPAPER_ERROR_DELETE_FAILED;
        (void)release_io_owner(task, TASK_WALLPAPER_IO_OWNER_DELETE);
        schedule_catalog_refresh(
            task, task->state.navigation.selection.item_id,
            task->state.navigation.selection.visible_index, 0U,
            task->state.navigation.selection.reason, false, now_ms);
        return true;
    }
    return false;
}

static bool drain_worker_results(
    task_wallpaper_t *task, uint64_t now_ms)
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
        if (result_is_current(task, &result)) {
            changed = apply_worker_result(task, &result, now_ms) || changed;
        }
    }
    return changed;
}

static bool projection_deadline_due(
    const task_wallpaper_t *task, uint64_t now_ms)
{
    return task->state.navigation.projection.status ==
               APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT &&
           now_ms >= task->navigation_projection_started_ms &&
           now_ms - task->navigation_projection_started_ms >=
               TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS;
}

static bool drain_deadline_projection_result(
    task_wallpaper_t *task, uint64_t now_ms)
{
    const uint32_t expected_generation =
        task->state.navigation.projection.generation;
    const uint32_t expected_worker_sequence =
        task->state.navigation.projection.worker_request_sequence;
    const uint32_t head_snapshot = atomic_load_explicit(
        &task->worker_result_queue.head, memory_order_acquire);
    bool changed = false;
    for (;;) {
        const uint32_t tail = atomic_load_explicit(
            &task->worker_result_queue.tail, memory_order_relaxed);
        if (tail == head_snapshot) {
            break;
        }
        const task_wallpaper_worker_result_t result =
            task->worker_result_queue.entries[
                tail % TASK_WALLPAPER_WORKER_RESULT_CAPACITY];
        atomic_store_explicit(
            &task->worker_result_queue.tail, tail + 1U,
            memory_order_release);
        const bool current_projection =
            result.type == TASK_WALLPAPER_RESULT_CATALOG &&
            result.payload.normalized_projection.projection_generation ==
                expected_generation &&
            result.payload.normalized_projection.worker_request_sequence ==
                expected_worker_sequence &&
            result_is_current(task, &result);
        if (result_is_current(task, &result)) {
            changed = apply_worker_result(task, &result, now_ms) || changed;
        }
        if (current_projection) {
            break;
        }
    }
    return changed;
}

static bool retry_catalog_refresh(
    task_wallpaper_t *task, uint64_t now_ms)
{
    if (!task->catalog_refresh_pending ||
        !enqueue_catalog_request(
            task, task->refresh_item_id,
            task->refresh_visible_index,
            task->refresh_navigation_request_sequence,
            task->refresh_selection_reason,
            task->refresh_reuse_projection_generation,
            now_ms)) {
        return false;
    }
    task->catalog_refresh_pending = false;
    return true;
}

static bool retry_playback_start(task_wallpaper_t *task)
{
    if (!task->playback_start_pending ||
        !enqueue_catalog_item_command(
            task, TASK_WALLPAPER_WORKER_PLAYBACK_START,
            task->pending_playback_item_id,
            task->pending_playback_request_sequence, false)) {
        return false;
    }
    task->playback_item_id = task->pending_playback_item_id;
    task->playback_request_sequence =
        task->pending_playback_request_sequence;
    task->playback_permission = APP_UI_WALLPAPER_PLAYBACK_PENDING;
    task->playback_start_pending = false;
    task->state.error_code = APP_UI_WALLPAPER_ERROR_NONE;
    return true;
}

static bool try_start_radio(task_wallpaper_t *task);

bool task_wallpaper_tick(task_wallpaper_t *task, uint64_t now_ms)
{
    if (task == NULL) {
        return false;
    }
    bool changed = drain_worker_results(task, now_ms);
    if (projection_deadline_due(task, now_ms)) {
        changed = drain_deadline_projection_result(task, now_ms) || changed;
    }
    changed = retry_catalog_refresh(task, now_ms) || changed;
    changed = retry_playback_start(task) || changed;
    changed = try_start_radio(task) || changed;
    if (projection_deadline_due(task, now_ms)) {
        changed = retry_current_projection(task, now_ms) || changed;
    }
    if (task->state.hold_active) {
        const uint8_t before = wallpaper_state_hold_percent(&task->state);
        const uint64_t elapsed = now_ms >= task->hold_started_ms
            ? now_ms - task->hold_started_ms : 0U;
        (void)wallpaper_state_update_hold(
            &task->state,
            elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed);
        changed = wallpaper_state_hold_percent(&task->state) != before ||
                  changed;
    }
    task->dirty = task->dirty || changed;
    return changed;
}

static bool request_catalog(task_wallpaper_t *task, uint64_t now_ms)
{
    if (canonical_projection_is_active(task) ||
        !command_queue_has_capacity(task, 1U, false)) {
        return false;
    }
    if (!atomic_load_explicit(&task->catalog_open,
                              memory_order_acquire)) {
        (void)advance_epoch(&task->catalog_epoch);
        atomic_store_explicit(
            &task->catalog_open, true, memory_order_release);
    }
    const uint16_t requested_visible_index =
        task->state.navigation.selection.item_id ==
                WALLPAPER_NO_ITEM_ID &&
            task->state.navigation.selection.visible_index ==
                WALLPAPER_NO_VISIBLE_INDEX
        ? 0U : task->state.navigation.selection.visible_index;
    return enqueue_catalog_request(
        task, task->state.navigation.selection.item_id,
        requested_visible_index,
        0U, task->state.navigation.selection.reason, false, now_ms);
}

static bool try_start_radio(task_wallpaper_t *task)
{
    if (!task->radio_start_pending ||
        task->state.page != WALLPAPER_PAGE_CAROUSEL ||
        atomic_load_explicit(&task->radio_open,
                             memory_order_acquire) ||
        !command_queue_has_capacity(task, 1U, false)) {
        return false;
    }
    task->radio_start_pending = false;
    const uint64_t epoch = advance_epoch(&task->radio_epoch);
    atomic_store_explicit(&task->radio_open, true, memory_order_release);
    (void)wallpaper_state_set_ble_status(
        &task->state, APP_UI_WALLPAPER_BLE_STARTING,
        APP_UI_WALLPAPER_BLE_STATUS_IDLE, "", 0U, 0U,
        APP_UI_WALLPAPER_REBIND_IDLE, 0U);
    enqueue_worker_command_unchecked(
        task,
        &(task_wallpaper_worker_command_t){
            .radio_epoch = epoch,
            .type = TASK_WALLPAPER_WORKER_RADIO_START,
        });
    return true;
}

static bool stop_radio(task_wallpaper_t *task)
{
    task->radio_start_pending = false;
    if (!atomic_load_explicit(&task->radio_open,
                              memory_order_acquire) ||
        !command_queue_has_capacity(task, 2U, true)) {
        return false;
    }
    atomic_store_explicit(&task->radio_open, false, memory_order_release);
    const uint64_t closed_epoch = advance_epoch(&task->radio_epoch);
    wallpaper_state_clear_radio(&task->state);
    enqueue_worker_command_unchecked(
        task,
        &(task_wallpaper_worker_command_t){
            .radio_epoch = closed_epoch,
            .type = TASK_WALLPAPER_WORKER_CANCEL_TRANSFER,
        });
    enqueue_worker_command_unchecked(
        task,
        &(task_wallpaper_worker_command_t){
            .radio_epoch = closed_epoch,
            .type = TASK_WALLPAPER_WORKER_RADIO_STOP,
        });
    return true;
}

static bool navigate(task_wallpaper_t *task, bool forward)
{
    if (task->delete_state == APP_UI_WALLPAPER_DELETE_PENDING ||
        wallpaper_state_is_empty(&task->state) ||
        task->state.navigation.projection.status ==
            APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT) {
        return false;
    }
    if (task->state.carousel.transition_active != 0U) {
        return false;
    }
    const bool changed = forward
        ? wallpaper_state_focus_next(&task->state)
        : wallpaper_state_focus_previous(&task->state);
    if (changed) {
        task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
    }
    return changed;
}

static const app_ui_wallpaper_slot_t *find_visible_slot(
    const task_wallpaper_t *task, uint32_t item_id)
{
    const app_ui_wallpaper_slot_t *slots[] = {
        &task->state.carousel.previous,
        &task->state.carousel.current,
        &task->state.carousel.next};
    for (size_t index = 0U; index < 3U; ++index) {
        if (slots[index]->valid != 0U &&
            slots[index]->item.item_id == item_id) {
            return slots[index];
        }
    }
    return NULL;
}

static bool wallpaper_delete_allowed(const task_wallpaper_t *task)
{
    return task != NULL &&
           atomic_load_explicit(&task->catalog_open,
                                memory_order_acquire) &&
           task_wallpaper_io_owner(task) ==
               TASK_WALLPAPER_IO_OWNER_IDLE &&
           task->state.navigation.projection.status !=
               APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT &&
           task->state.carousel.total_count > 0U &&
           task->state.ble_status !=
               APP_UI_WALLPAPER_BLE_STATUS_PAIRING &&
           task->state.ble_status !=
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING;
}

static bool enqueue_delete(task_wallpaper_t *task, uint32_t item_id)
{
    const app_ui_wallpaper_slot_t *slot =
        find_visible_slot(task, item_id);
    if (!wallpaper_delete_allowed(task) || slot == NULL ||
        item_id != task->state.carousel.selected_item_id ||
        slot->item.kind != APP_UI_WALLPAPER_ITEM_CUSTOM ||
        !command_queue_has_capacity(task, 1U, false) ||
        !try_acquire_io_owner(task, TASK_WALLPAPER_IO_OWNER_DELETE)) {
        return false;
    }
    task->pending_delete_item_id = item_id;
    task->state.delete_visible_index = slot->visible_index;
    task->state.error_code = APP_UI_WALLPAPER_ERROR_NONE;
    enqueue_worker_command_unchecked(
        task,
        &(task_wallpaper_worker_command_t){
            .catalog_epoch = atomic_load_explicit(
                &task->catalog_epoch, memory_order_acquire),
            .type = TASK_WALLPAPER_WORKER_DELETE_ITEM,
            .selected_visible_index = slot->visible_index,
            .item_id = item_id,
        });
    task->delete_state = APP_UI_WALLPAPER_DELETE_PENDING;
    return true;
}

static bool select_item(
    task_wallpaper_t *task, uint32_t item_id, uint64_t now_ms)
{
    if (task->delete_state == APP_UI_WALLPAPER_DELETE_PENDING ||
        item_id == WALLPAPER_NO_ITEM_ID ||
        task->state.navigation.projection.status ==
            APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT) {
        return false;
    }
    if (item_id == task->state.carousel.selected_item_id) {
        const bool changed =
            task->state.carousel.transition_active != 0U;
        wallpaper_state_cancel_transition(&task->state);
        return changed;
    }
    if (!wallpaper_state_finish_transition(&task->state, item_id)) {
        return false;
    }
    const uint16_t target_index =
        task->state.carousel.transition_target_visible_index;
    if (!enqueue_catalog_request(
            task, item_id, target_index, 0U,
            APP_UI_WALLPAPER_SELECTION_NAVIGATION, false, now_ms)) {
        return false;
    }
    return true;
}

static bool handle_navigation_begin(
    task_wallpaper_t *task,
    const app_ui_wallpaper_navigation_session_command_t *session)
{
    if (session == NULL || session->session_epoch == 0U ||
        session->session_epoch < task->latest_navigation_session_epoch) {
        return false;
    }
    if (session->session_epoch ==
        task->latest_navigation_session_epoch) {
        return task->state.navigation.active_session_epoch ==
            session->session_epoch;
    }
    task->latest_navigation_session_epoch = session->session_epoch;
    task->state.navigation.active_session_epoch = session->session_epoch;
    task->state.navigation.query =
        (app_ui_wallpaper_navigation_query_state_t){
            .result = APP_UI_WALLPAPER_NAV_QUERY_NONE,
            .reason = APP_UI_WALLPAPER_NAV_REASON_NONE,
            .reserved = {0U, 0U},
        };
    return true;
}

static bool handle_navigation_end(
    task_wallpaper_t *task,
    const app_ui_wallpaper_navigation_session_command_t *session)
{
    if (session == NULL || session->session_epoch == 0U ||
        task->state.navigation.active_session_epoch !=
            session->session_epoch) {
        return false;
    }
    task->state.navigation.active_session_epoch = 0U;
    return true;
}

static bool canonical_is_exact_duplicate(
    const task_wallpaper_t *task, const app_ui_command_t *command,
    uint32_t digest)
{
    const app_ui_wallpaper_navigation_receipt_t *receipt =
        &task->state.navigation.receipt;
    const app_ui_wallpaper_navigation_command_t *payload =
        &command->payload.wallpaper_navigation;
    return receipt->result != APP_UI_WALLPAPER_NAV_NONE &&
           receipt->request_sequence == command->sequence &&
           receipt->payload_digest == digest &&
           receipt->session_epoch == payload->session_epoch &&
           receipt->target_item_id == payload->target_item_id &&
           receipt->target_visible_index ==
               payload->target_visible_index &&
           receipt->direction == payload->direction;
}

static bool canonical_sequence_exists(
    const task_wallpaper_t *task, uint32_t request_sequence)
{
    const app_ui_wallpaper_navigation_receipt_t *receipt =
        &task->state.navigation.receipt;
    return receipt->result != APP_UI_WALLPAPER_NAV_NONE &&
           receipt->request_sequence == request_sequence;
}

static bool navigation_commit_structurally_valid(
    const app_ui_command_t *command)
{
    return command->version == APP_UI_COMMAND_VERSION &&
           command->size == sizeof(*command) &&
           command->sequence != 0U &&
           app_wallpaper_navigation_command_payload_valid(
               &command->payload.wallpaper_navigation);
}

static bool republish_canonical(task_wallpaper_t *task)
{
    task->dirty = true;
    return true;
}

static bool publish_conflict_observation(
    task_wallpaper_t *task, uint32_t request_sequence,
    uint32_t digest, app_ui_wallpaper_navigation_reason_t reason)
{
    task->state.navigation.receipt.observed_request_sequence =
        request_sequence;
    task->state.navigation.receipt.observed_payload_digest = digest;
    task->state.navigation.receipt.observed_reason =
        (uint8_t)reason;
    task->dirty = true;
    return true;
}

static const app_ui_wallpaper_slot_t *navigation_target_slot(
    const task_wallpaper_t *task, int8_t direction)
{
    return direction == 1 ? &task->state.carousel.next
                          : &task->state.carousel.previous;
}

static app_ui_wallpaper_navigation_reason_t
validate_commit_without_mutation(
    const task_wallpaper_t *task,
    const app_ui_command_t *command, uint32_t digest)
{
    (void)digest;
    const app_ui_wallpaper_navigation_command_t *payload =
        &command->payload.wallpaper_navigation;
    if (payload->session_epoch == 0U ||
        payload->session_epoch !=
            task->state.navigation.active_session_epoch) {
        return APP_UI_WALLPAPER_NAV_REASON_SESSION_MISMATCH;
    }
    if (command->version != APP_UI_COMMAND_VERSION ||
        command->size != sizeof(*command) || command->sequence == 0U ||
        !app_wallpaper_navigation_command_payload_valid(payload)) {
        return APP_UI_WALLPAPER_NAV_REASON_INVALID_COMMAND;
    }
    if (!atomic_load_explicit(
            &task->catalog_open, memory_order_acquire) ||
        task->state.carousel.total_count < 2U) {
        return APP_UI_WALLPAPER_NAV_REASON_BUSY;
    }
    if (task->state.navigation.projection.status ==
            APP_UI_WALLPAPER_PROJECTION_IN_FLIGHT ||
        task->state.carousel.transition_active != 0U) {
        return APP_UI_WALLPAPER_NAV_REASON_BUSY;
    }
    const app_ui_wallpaper_committed_selection_t *selection =
        &task->state.navigation.selection;
    if (payload->source_item_id != selection->item_id ||
        payload->source_visible_index != selection->visible_index ||
        payload->source_catalog_revision !=
            selection->catalog_revision ||
        task->state.carousel.current.item.item_id !=
            payload->source_item_id ||
        task->state.carousel.current.visible_index !=
            payload->source_visible_index ||
        task->state.carousel.catalog_revision !=
            payload->source_catalog_revision) {
        return APP_UI_WALLPAPER_NAV_REASON_STALE_SOURCE;
    }
    const uint16_t total = task->state.carousel.total_count;
    const uint16_t expected_index = payload->direction == 1
        ? (uint16_t)((payload->source_visible_index + 1U) % total)
        : (uint16_t)((payload->source_visible_index + total - 1U) %
                     total);
    const app_ui_wallpaper_slot_t *target =
        navigation_target_slot(task, payload->direction);
    if (payload->target_visible_index != expected_index ||
        target->valid != 1U || target->visible_index != expected_index ||
        target->item.item_id != payload->target_item_id) {
        return APP_UI_WALLPAPER_NAV_REASON_STALE_SOURCE;
    }
    if (task->delete_state != APP_UI_WALLPAPER_DELETE_CLOSED ||
        task->state.delete_refresh_pending) {
        return APP_UI_WALLPAPER_NAV_REASON_DELETE_BUSY;
    }
    if (task_wallpaper_io_owner(task) !=
            TASK_WALLPAPER_IO_OWNER_IDLE) {
        return APP_UI_WALLPAPER_NAV_REASON_BUSY;
    }
    return APP_UI_WALLPAPER_NAV_REASON_NONE;
}

static bool publish_rejected_receipt(
    task_wallpaper_t *task,
    const app_ui_wallpaper_navigation_command_t *payload,
    uint32_t request_sequence, uint32_t digest,
    app_ui_wallpaper_navigation_reason_t reason)
{
    task->state.navigation.receipt =
        (app_ui_wallpaper_navigation_receipt_t){
            .session_epoch = payload->session_epoch,
            .request_sequence = request_sequence,
            .payload_digest = digest,
            .target_item_id = payload->target_item_id,
            .target_visible_index = payload->target_visible_index,
            .direction = payload->direction,
            .projecting = 0U,
            .result = APP_UI_WALLPAPER_NAV_REJECTED,
            .reason = (uint8_t)reason,
            .observed_reason = APP_UI_WALLPAPER_NAV_REASON_NONE,
            .reserved = 0U,
        };
    task->dirty = true;
    return true;
}

static void publish_accepted_receipt(
    task_wallpaper_t *task,
    const app_ui_wallpaper_navigation_command_t *payload,
    uint32_t request_sequence, uint32_t digest)
{
    task->state.navigation.receipt =
        (app_ui_wallpaper_navigation_receipt_t){
            .session_epoch = payload->session_epoch,
            .request_sequence = request_sequence,
            .payload_digest = digest,
            .target_item_id = payload->target_item_id,
            .target_visible_index = payload->target_visible_index,
            .direction = payload->direction,
            .projecting = 1U,
            .result = APP_UI_WALLPAPER_NAV_ACCEPTED,
            .reason = APP_UI_WALLPAPER_NAV_REASON_NONE,
            .observed_reason = APP_UI_WALLPAPER_NAV_REASON_NONE,
            .reserved = 0U,
        };
}

static bool handle_navigation_commit(
    task_wallpaper_t *task,
    const app_ui_command_t *command, uint64_t now_ms)
{
    const app_ui_wallpaper_navigation_command_t *payload =
        &command->payload.wallpaper_navigation;
    const uint32_t digest =
        app_wallpaper_navigation_payload_digest(payload);
    const bool structurally_valid =
        navigation_commit_structurally_valid(command);
    if (canonical_sequence_exists(task, command->sequence)) {
        if (structurally_valid && canonical_is_exact_duplicate(
                task, command, digest)) {
            return republish_canonical(task);
        }
        return publish_conflict_observation(
            task, command->sequence, digest,
            structurally_valid
                ? APP_UI_WALLPAPER_NAV_REASON_SEQUENCE_CONFLICT
                : APP_UI_WALLPAPER_NAV_REASON_INVALID_COMMAND);
    }
    app_ui_wallpaper_navigation_reason_t reject =
        validate_commit_without_mutation(task, command, digest);
    task_wallpaper_worker_command_t *load = NULL;
    if (reject == APP_UI_WALLPAPER_NAV_REASON_NONE &&
        !reserve_worker_slot(task, &load)) {
        reject = APP_UI_WALLPAPER_NAV_REASON_BUSY;
    }
    if (reject != APP_UI_WALLPAPER_NAV_REASON_NONE) {
        cancel_reserved_worker_slot(task, load);
        if (canonical_projection_is_active(task)) {
            return publish_conflict_observation(
                task, command->sequence, digest, reject);
        }
        return publish_rejected_receipt(
            task, payload, command->sequence, digest, reject);
    }

    const uint32_t projection_generation = next_nonzero_u32(
        &task->state.navigation.projection.generation);
    const uint32_t worker_request_sequence =
        next_nonzero_u32(&task->worker_request_sequence);
    *load = make_projection_load(
        task, payload->target_item_id, payload->target_visible_index,
        command->sequence, projection_generation,
        worker_request_sequence);
    install_selection(
        task, payload->target_item_id, payload->target_visible_index,
        payload->source_catalog_revision,
        APP_UI_WALLPAPER_SELECTION_NAVIGATION);
    publish_accepted_receipt(
        task, payload, command->sequence, digest);
    begin_projection(
        task, projection_generation, worker_request_sequence,
        command->sequence, payload->target_item_id,
        payload->target_visible_index,
        APP_UI_WALLPAPER_SELECTION_NAVIGATION, now_ms);
    commit_reserved_worker_slot(task, load);
    task->dirty = true;
    return true;
}

static bool status_reserved_zero(
    const app_ui_wallpaper_navigation_status_command_t *status)
{
    for (size_t index = 0U; index < sizeof(status->reserved); ++index) {
        if (status->reserved[index] != 0U) {
            return false;
        }
    }
    return true;
}

static bool handle_navigation_status(
    task_wallpaper_t *task,
    const app_ui_wallpaper_navigation_status_command_t *status)
{
    if (status == NULL || status->session_epoch == 0U ||
        status->request_sequence == 0U || status->query_nonce == 0U ||
        !status_reserved_zero(status)) {
        return false;
    }
    const app_ui_wallpaper_navigation_receipt_t *receipt =
        &task->state.navigation.receipt;
    app_ui_wallpaper_navigation_query_state_t query = {
        .session_epoch = status->session_epoch,
        .query_nonce = status->query_nonce,
        .request_sequence = status->request_sequence,
        .requested_digest = status->payload_digest,
        .canonical_digest = receipt->payload_digest,
        .result = APP_UI_WALLPAPER_NAV_QUERY_NONE,
        .reason = APP_UI_WALLPAPER_NAV_REASON_NONE,
        .reserved = {0U, 0U},
    };
    if (status->session_epoch !=
        task->state.navigation.active_session_epoch) {
        query.result = APP_UI_WALLPAPER_NAV_QUERY_SESSION_MISMATCH;
        query.reason = APP_UI_WALLPAPER_NAV_REASON_SESSION_MISMATCH;
    } else if (receipt->result == APP_UI_WALLPAPER_NAV_NONE ||
               receipt->session_epoch != status->session_epoch ||
               receipt->request_sequence != status->request_sequence) {
        query.result = APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED;
    } else if (receipt->payload_digest != status->payload_digest) {
        query.result = APP_UI_WALLPAPER_NAV_QUERY_DIGEST_CONFLICT;
        query.reason = APP_UI_WALLPAPER_NAV_REASON_SEQUENCE_CONFLICT;
    } else {
        query.result = APP_UI_WALLPAPER_NAV_QUERY_MATCH;
        query.reason = (uint8_t)receipt->reason;
    }
    task->state.navigation.query = query;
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
    if (command->type != APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT &&
        (command->version != APP_UI_COMMAND_VERSION ||
         command->size != sizeof(*command))) {
        return false;
    }
    bool changed = false;
    if (command->type == APP_UI_CMD_REQUEST_STATE) {
        task->exit_requested = false;
        task->dirty = true;
        return true;
    }
    if (command->type == APP_UI_CMD_WALLPAPER_CATALOG_REQUEST) {
        changed = request_catalog(task, now_ms);
    } else if (command->type ==
               APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN) {
        changed = handle_navigation_begin(
            task, &command->payload.wallpaper_navigation_session);
    } else if (command->type ==
               APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END) {
        changed = handle_navigation_end(
            task, &command->payload.wallpaper_navigation_session);
    } else if (command->type ==
               APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS) {
        changed = handle_navigation_status(
            task, &command->payload.wallpaper_navigation_status);
    } else if (command->type ==
               APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT) {
        changed = handle_navigation_commit(task, command, now_ms);
    } else if (command->type == APP_UI_CMD_OPEN_APP) {
        task->exit_requested = false;
        changed = wallpaper_state_open_app(&task->state);
    } else if (command->type == APP_UI_CMD_CLOSE_APP) {
        task->exit_requested = false;
        changed = wallpaper_state_back_home(&task->state);
        if (changed) {
            task->hold_started_ms = 0U;
        }
    } else if (command->type == APP_UI_CMD_WALLPAPER_RADIO_START) {
        const bool was_pending = task->radio_start_pending;
        task->radio_start_pending = true;
        changed = try_start_radio(task) || !was_pending;
    } else if (command->type == APP_UI_CMD_WALLPAPER_RADIO_STOP) {
        changed = stop_radio(task);
    } else if (command->type == APP_UI_CMD_WALLPAPER_NEXT_PAGE) {
        changed = navigate(task, true);
    } else if (command->type ==
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE) {
        changed = navigate(task, false);
    } else if (command->type == APP_UI_CMD_WALLPAPER_SELECT) {
        changed = select_item(
            task, command->payload.wallpaper_select.item_id, now_ms);
    } else if (command->type ==
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) {
        const uint32_t item_id =
            command->payload.wallpaper_item.item_id;
        if (!(task->playback_item_id == item_id &&
              task->playback_request_sequence == command->sequence) &&
            find_visible_slot(task, item_id) != NULL) {
            task->pending_playback_item_id = item_id;
            task->pending_playback_request_sequence = command->sequence;
            task->playback_start_pending = true;
            changed = retry_playback_start(task) || true;
        }
    } else if (command->type ==
               APP_UI_CMD_WALLPAPER_PLAYBACK_STOP) {
        cancel_pending_playback_start(task);
        if (task->playback_permission !=
                APP_UI_WALLPAPER_PLAYBACK_NONE &&
            enqueue_catalog_item_command(
                task, TASK_WALLPAPER_WORKER_PLAYBACK_STOP,
                task->playback_item_id,
                task->playback_request_sequence, true)) {
            clear_playback_permission(task);
            changed = true;
        }
    } else if (command->type == APP_UI_CMD_HOLD_BEGIN) {
        task->exit_requested = false;
        changed = task_wallpaper_io_owner(task) !=
                      TASK_WALLPAPER_IO_OWNER_DELETE &&
                  wallpaper_state_begin_hold(&task->state);
        if (changed) {
            task->hold_started_ms = now_ms;
        }
    } else if (command->type == APP_UI_CMD_HOLD_RELEASE) {
        if (task->state.hold_active) {
            const uint64_t elapsed = now_ms >= task->hold_started_ms
                ? now_ms - task->hold_started_ms : 0U;
            (void)wallpaper_state_update_hold(
                &task->state,
                elapsed > UINT32_MAX ? UINT32_MAX
                                     : (uint32_t)elapsed);
            const bool ready = task->state.hold_ready;
            changed = wallpaper_state_release_hold(&task->state);
            task->hold_started_ms = 0U;
            task->exit_requested = ready;
        }
    } else if (command->type == APP_UI_CMD_HOLD_CANCEL) {
        changed = task->state.hold_active || task->exit_requested;
        wallpaper_state_cancel_hold(&task->state);
        task->hold_started_ms = 0U;
        task->exit_requested = false;
    } else if (
        command->type >= APP_UI_CMD_WALLPAPER_DELETE_REVEAL &&
        command->type <= APP_UI_CMD_WALLPAPER_DELETE) {
        if (task->delete_state == APP_UI_WALLPAPER_DELETE_PENDING) {
            changed = false;
        } else if (command->type ==
                   APP_UI_CMD_WALLPAPER_DELETE_REVEAL) {
            if (wallpaper_delete_allowed(task) &&
                task->delete_state ==
                    APP_UI_WALLPAPER_DELETE_CLOSED) {
                task->delete_state =
                    APP_UI_WALLPAPER_DELETE_REVEALED;
                changed = true;
            }
        } else if (command->type ==
                   APP_UI_CMD_WALLPAPER_DELETE_ARM) {
            if (wallpaper_delete_allowed(task) &&
                task->delete_state ==
                    APP_UI_WALLPAPER_DELETE_REVEALED) {
                task->delete_state = APP_UI_WALLPAPER_DELETE_ARMED;
                changed = true;
            }
        } else if (command->type ==
                   APP_UI_CMD_WALLPAPER_DELETE_CLOSE) {
            changed = task->delete_state !=
                APP_UI_WALLPAPER_DELETE_CLOSED;
            task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
        } else if (task->delete_state ==
                   APP_UI_WALLPAPER_DELETE_ARMED) {
            changed = enqueue_delete(
                task, command->payload.wallpaper_item.item_id);
        }
    }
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
    app_ui_wallpaper_state_t *output = &message->payload.wallpaper;
    output->carousel = task->state.carousel;
    output->playback_item_id = task->playback_item_id;
    output->playback_request_sequence =
        task->playback_request_sequence;
    output->playback_permission = task->playback_permission;
    output->transfer_received_bytes =
        task->state.transfer_received_bytes;
    output->transfer_total_bytes = task->state.transfer_total_bytes;
    output->custom_capacity = task->state.custom_capacity;
    output->error_code = task->state.error_code;
    output->page = (uint8_t)task->state.page;
    output->hold_active = task->state.hold_active ? 1U : 0U;
    output->hold_percent = wallpaper_state_hold_percent(&task->state);
    output->exit_requested = task->exit_requested ? 1U : 0U;
    output->ble_lifecycle = task->state.ble_lifecycle;
    output->ble_status = task->state.ble_status;
    memcpy(output->passkey_text, task->state.passkey_text,
           sizeof(output->passkey_text));
    output->delete_state = task->delete_state;
    output->rebind_error_code = task->state.rebind_error_code;
    output->rebind_state = task->state.rebind_state;
    output->rebind_seconds_remaining =
        task->state.rebind_seconds_remaining;
    output->navigation = task->state.navigation;
    task->dirty = false;
    task->exit_requested = false;
    return true;
}
