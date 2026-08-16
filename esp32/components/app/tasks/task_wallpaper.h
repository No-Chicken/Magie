#pragma once

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

#include "app_events.h"
#include "wallpaper_state.h"

#define TASK_WALLPAPER_WORKER_RESULT_CAPACITY 8U
#define TASK_WALLPAPER_WORKER_COMMAND_CAPACITY 8U
#define TASK_WALLPAPER_DEFAULT_RESULTS_PER_TICK 2U
#define TASK_WALLPAPER_NAV_PROJECTION_ATTEMPT_MS 1500U
#define TASK_WALLPAPER_NAV_PROJECTION_MAX_ATTEMPTS 3U

typedef enum {
    TASK_WALLPAPER_IO_OWNER_IDLE = 0,
    TASK_WALLPAPER_IO_OWNER_TRANSFER,
    TASK_WALLPAPER_IO_OWNER_DELETE,
    TASK_WALLPAPER_IO_OWNER_LIFECYCLE
} task_wallpaper_io_owner_t;

typedef enum {
    TASK_WALLPAPER_WORKER_RADIO_START = 0,
    TASK_WALLPAPER_WORKER_RADIO_STOP,
    TASK_WALLPAPER_WORKER_CANCEL_TRANSFER,
    TASK_WALLPAPER_WORKER_LOAD_CAROUSEL,
    TASK_WALLPAPER_WORKER_DELETE_ITEM,
    TASK_WALLPAPER_WORKER_PLAYBACK_START,
    TASK_WALLPAPER_WORKER_PLAYBACK_STOP
} task_wallpaper_worker_command_type_t;

typedef struct {
    uint64_t catalog_epoch;
    uint64_t radio_epoch;
    task_wallpaper_worker_command_type_t type;
    uint32_t item_id;
    uint32_t request_sequence;
    uint32_t projection_generation;
    uint32_t navigation_request_sequence;
    uint16_t selected_visible_index;
} task_wallpaper_worker_command_t;

typedef enum {
    TASK_WALLPAPER_RESULT_CATALOG = 0,
    TASK_WALLPAPER_RESULT_BLE_STATUS,
    TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
    TASK_WALLPAPER_RESULT_COMMIT_COMPLETE,
    TASK_WALLPAPER_RESULT_DELETE_ITEM,
    TASK_WALLPAPER_RESULT_PLAYBACK_GATE,
    TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED
} task_wallpaper_worker_result_type_t;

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

typedef struct {
    uint8_t lifecycle;
    uint8_t status;
    uint16_t error_code;
    char passkey_text[APP_UI_WALLPAPER_PASSKEY_BYTES];
    uint16_t rebind_error_code;
    uint8_t rebind_state;
    uint8_t rebind_seconds_remaining;
} task_wallpaper_ble_result_t;

typedef struct {
    uint32_t received_bytes;
    uint32_t total_bytes;
    uint16_t error_code;
} task_wallpaper_transfer_result_t;

typedef struct {
    uint32_t item_id;
} task_wallpaper_commit_result_t;

typedef enum {
    TASK_WALLPAPER_DELETE_RESULT_OK = 0,
    TASK_WALLPAPER_DELETE_RESULT_NOT_FOUND,
    TASK_WALLPAPER_DELETE_RESULT_STORAGE_IO,
} task_wallpaper_delete_result_code_t;

typedef struct {
    uint32_t item_id;
    task_wallpaper_delete_result_code_t result;
} task_wallpaper_delete_result_t;

typedef struct {
    uint32_t item_id;
    uint32_t request_sequence;
    bool allowed;
} task_wallpaper_playback_gate_result_t;

typedef enum {
    TASK_WALLPAPER_CATALOG_INVALIDATED_RESERVE_EVICTION = 0,
    TASK_WALLPAPER_CATALOG_INVALIDATED_COMMIT,
    TASK_WALLPAPER_CATALOG_INVALIDATED_FACTORY_RESET,
} task_wallpaper_catalog_invalidation_reason_t;

typedef struct {
    task_wallpaper_catalog_invalidation_reason_t reason;
    uint32_t catalog_revision;
} task_wallpaper_catalog_invalidation_result_t;

typedef struct {
    uint64_t catalog_epoch;
    uint64_t radio_epoch;
    task_wallpaper_worker_result_type_t type;
    union {
        task_wallpaper_normalized_projection_result_t normalized_projection;
        task_wallpaper_ble_result_t ble;
        task_wallpaper_transfer_result_t transfer;
        task_wallpaper_commit_result_t commit;
        task_wallpaper_delete_result_t delete_item;
        task_wallpaper_playback_gate_result_t playback_gate;
        task_wallpaper_catalog_invalidation_result_t
            catalog_invalidation;
    } payload;
} task_wallpaper_worker_result_t;

/*
 * C11 SPSC channels. Catalog/delete/playback traffic is fenced by
 * catalog_epoch; BLE/transfer/Rebind traffic is fenced by radio_epoch.
 * CANCEL_TRANSFER, RADIO_STOP, and PLAYBACK_STOP are non-discardable.
 */
typedef struct {
    task_wallpaper_worker_result_t
        entries[TASK_WALLPAPER_WORKER_RESULT_CAPACITY];
    _Atomic uint32_t head;
    _Atomic uint32_t tail;
} task_wallpaper_worker_result_queue_t;

typedef struct {
    task_wallpaper_worker_command_t
        entries[TASK_WALLPAPER_WORKER_COMMAND_CAPACITY];
    _Atomic uint32_t head;
    _Atomic uint32_t tail;
} task_wallpaper_worker_command_queue_t;

typedef struct {
    wallpaper_state_t state;
    task_wallpaper_worker_result_queue_t worker_result_queue;
    task_wallpaper_worker_command_queue_t worker_command_queue;
    uint64_t hold_started_ms;
    uint64_t latest_navigation_session_epoch;
    uint32_t sequence;
    uint32_t playback_item_id;
    uint32_t playback_request_sequence;
    uint32_t pending_playback_item_id;
    uint32_t pending_playback_request_sequence;
    app_ui_wallpaper_playback_permission_t playback_permission;
    uint32_t pending_delete_item_id;
    _Atomic uint64_t catalog_epoch;
    _Atomic uint64_t radio_epoch;
    _Atomic bool catalog_open;
    _Atomic bool radio_open;
    _Atomic(task_wallpaper_io_owner_t) io_owner;
    _Atomic uint32_t selected_item_id;
    uint64_t navigation_projection_started_ms;
    uint32_t navigation_projection_requested_item_id;
    uint32_t navigation_projection_exhausted_generation;
    uint32_t navigation_projection_exhausted_worker_sequence;
    uint16_t navigation_projection_requested_former_index;
    uint8_t navigation_projection_attempts;
    uint8_t navigation_projection_selection_reason;
    uint32_t worker_request_sequence;
    uint32_t latest_catalog_request_sequence;
    uint32_t refresh_item_id;
    uint32_t refresh_navigation_request_sequence;
    uint16_t refresh_visible_index;
    uint8_t refresh_selection_reason;
    bool refresh_reuse_projection_generation;
    uint8_t worker_results_per_tick;
    uint8_t delete_state;
    bool dirty;
    bool exit_requested;
    bool catalog_refresh_pending;
    bool radio_start_pending;
    bool playback_start_pending;
} task_wallpaper_t;

void task_wallpaper_init(task_wallpaper_t *task);
uint64_t task_wallpaper_catalog_epoch(const task_wallpaper_t *task);
uint64_t task_wallpaper_radio_epoch(const task_wallpaper_t *task);
bool task_wallpaper_catalog_epoch_is_current(
    const task_wallpaper_t *task, uint64_t catalog_epoch);
bool task_wallpaper_radio_epoch_is_current(
    const task_wallpaper_t *task, uint64_t radio_epoch);
task_wallpaper_io_owner_t task_wallpaper_io_owner(
    const task_wallpaper_t *task);
uint32_t task_wallpaper_selected_item_id(
    const task_wallpaper_t *task);
bool task_wallpaper_try_acquire_transfer(task_wallpaper_t *task);
bool task_wallpaper_release_transfer(task_wallpaper_t *task);
bool task_wallpaper_try_acquire_lifecycle(
    task_wallpaper_t *task,
    task_wallpaper_io_owner_t *previous_owner);
bool task_wallpaper_try_acquire_closed_lifecycle(
    task_wallpaper_t *task,
    task_wallpaper_io_owner_t *previous_owner);
bool task_wallpaper_rollback_lifecycle(
    task_wallpaper_t *task,
    task_wallpaper_io_owner_t previous_owner);
bool task_wallpaper_release_lifecycle(task_wallpaper_t *task);
bool task_wallpaper_configure_result_drain_limit(
    task_wallpaper_t *task, uint8_t results_per_tick);
bool task_wallpaper_enqueue_worker_result(
    task_wallpaper_t *task,
    const task_wallpaper_worker_result_t *result);
bool task_wallpaper_take_worker_command(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_t *command);
bool task_wallpaper_worker_command_is_current(
    const task_wallpaper_t *task,
    const task_wallpaper_worker_command_t *command);
bool task_wallpaper_tick(task_wallpaper_t *task, uint64_t now_ms);
bool task_wallpaper_handle_command(task_wallpaper_t *task,
                                   const app_ui_command_t *command,
                                   uint64_t now_ms);
bool task_wallpaper_take_state(task_wallpaper_t *task, uint64_t now_ms,
                               app_ui_msg_t *message);
