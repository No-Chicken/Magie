#pragma once

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

#include "app_events.h"
#include "wallpaper_state.h"

#define TASK_WALLPAPER_WORKER_RESULT_CAPACITY 8U
#define TASK_WALLPAPER_WORKER_COMMAND_CAPACITY 8U
#define TASK_WALLPAPER_DEFAULT_RESULTS_PER_TICK 2U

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
    TASK_WALLPAPER_WORKER_LOAD_PAGE,
    TASK_WALLPAPER_WORKER_DELETE_ITEM,
    TASK_WALLPAPER_WORKER_PLAYBACK_START,
    TASK_WALLPAPER_WORKER_PLAYBACK_STOP
} task_wallpaper_worker_command_type_t;

typedef struct {
    uint64_t session_epoch;
    task_wallpaper_worker_command_type_t type;
    uint16_t page_offset;
    uint32_t item_id;
    uint32_t request_sequence;
} task_wallpaper_worker_command_t;

typedef enum {
    TASK_WALLPAPER_RESULT_REPOSITORY_PAGE = 0,
    TASK_WALLPAPER_RESULT_BLE_STATUS,
    TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
    TASK_WALLPAPER_RESULT_COMMIT_COMPLETE,
    TASK_WALLPAPER_RESULT_DELETE_ITEM,
    TASK_WALLPAPER_RESULT_PLAYBACK_GATE
} task_wallpaper_worker_result_type_t;

typedef struct {
    uint16_t total_count;
    uint16_t custom_capacity;
    uint16_t page_offset;
    uint8_t item_count;
    app_ui_wallpaper_item_t items[APP_UI_WALLPAPER_PAGE_ITEMS];
} task_wallpaper_repository_page_t;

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

typedef struct {
    uint64_t session_epoch;
    task_wallpaper_worker_result_type_t type;
    union {
        task_wallpaper_repository_page_t repository;
        task_wallpaper_ble_result_t ble;
        task_wallpaper_transfer_result_t transfer;
        task_wallpaper_commit_result_t commit;
        task_wallpaper_delete_result_t delete_item;
        task_wallpaper_playback_gate_result_t playback_gate;
    } payload;
} task_wallpaper_worker_result_t;

/*
 * C11 SPSC channels:
 * - worker_result_queue producer: Wallpaper I/O worker
 * - worker_result_queue consumer: business runtime task
 * - worker_command_queue producer: business runtime task
 * - worker_command_queue consumer: Wallpaper I/O worker
 *
 * Head and tail are monotonic sequence counters. Neither task resets the
 * other task's live counter. The producer publishes an entry with a release
 * store to head; the consumer observes head with an acquire load, then frees
 * the entry with a release store to tail.
 *
 * Worker integration permits at most one in-flight command action. The worker
 * revalidates RADIO_START and LOAD_PAGE immediately before their side effect.
 * CANCEL_TRANSFER and RADIO_STOP are never epoch-discarded, which preserves
 * FIFO and eventual teardown before commands from a later OPEN. Worker
 * results remain fenced by both session_open and session_epoch.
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
    uint32_t sequence;
    uint32_t playback_item_id;
    uint32_t playback_request_sequence;
    app_ui_wallpaper_playback_permission_t playback_permission;
    uint32_t pending_delete_item_id;
    _Atomic uint64_t session_epoch;
    _Atomic bool session_open;
    _Atomic(task_wallpaper_io_owner_t) io_owner;
    _Atomic uint32_t selected_item_id;
    uint16_t repository_refresh_offset;
    uint8_t worker_results_per_tick;
    uint8_t delete_state;
    bool dirty;
    bool exit_requested;
    bool repository_refresh_pending;
} task_wallpaper_t;

void task_wallpaper_init(task_wallpaper_t *task);
uint64_t task_wallpaper_session_epoch(
    const task_wallpaper_t *task);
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
