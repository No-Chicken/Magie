#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_events.h"
#include "wallpaper_state.h"

#define TASK_WALLPAPER_WORKER_RESULT_CAPACITY 8U
#define TASK_WALLPAPER_WORKER_COMMAND_CAPACITY 8U
#define TASK_WALLPAPER_DEFAULT_RESULTS_PER_TICK 2U

typedef enum {
    TASK_WALLPAPER_WORKER_RADIO_START = 0,
    TASK_WALLPAPER_WORKER_RADIO_STOP,
    TASK_WALLPAPER_WORKER_CANCEL_TRANSFER,
    TASK_WALLPAPER_WORKER_LOAD_PAGE
} task_wallpaper_worker_command_type_t;

typedef struct {
    task_wallpaper_worker_command_type_t type;
    uint16_t page_offset;
} task_wallpaper_worker_command_t;

typedef enum {
    TASK_WALLPAPER_RESULT_REPOSITORY_PAGE = 0,
    TASK_WALLPAPER_RESULT_BLE_STATUS,
    TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
    TASK_WALLPAPER_RESULT_COMMIT_COMPLETE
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
} task_wallpaper_ble_result_t;

typedef struct {
    uint32_t transfer_id;
    uint32_t next_offset;
    uint32_t received_bytes;
    uint32_t total_bytes;
    uint16_t error_code;
    uint8_t status_ready;
    uint64_t grant_token;
} task_wallpaper_transfer_result_t;

typedef struct {
    uint32_t item_id;
} task_wallpaper_commit_result_t;

typedef struct {
    task_wallpaper_worker_result_type_t type;
    union {
        task_wallpaper_repository_page_t repository;
        task_wallpaper_ble_result_t ble;
        task_wallpaper_transfer_result_t transfer;
        task_wallpaper_commit_result_t commit;
    } payload;
} task_wallpaper_worker_result_t;

typedef struct {
    uint64_t grant_token;
    uint32_t transfer_id;
    uint32_t next_offset;
} task_wallpaper_status_ready_t;

typedef struct {
    wallpaper_state_t state;
    task_wallpaper_worker_result_t
        worker_results[TASK_WALLPAPER_WORKER_RESULT_CAPACITY];
    task_wallpaper_worker_command_t
        worker_commands[TASK_WALLPAPER_WORKER_COMMAND_CAPACITY];
    uint64_t hold_started_ms;
    uint64_t pending_grant_token;
    uint32_t sequence;
    uint8_t worker_result_head;
    uint8_t worker_result_count;
    uint8_t worker_command_head;
    uint8_t worker_command_count;
    uint8_t worker_results_per_tick;
    bool dirty;
    bool exit_requested;
    bool status_ready;
    task_wallpaper_status_ready_t pending_status;
} task_wallpaper_t;

void task_wallpaper_init(task_wallpaper_t *task);
bool task_wallpaper_configure_result_drain_limit(
    task_wallpaper_t *task, uint8_t results_per_tick);
bool task_wallpaper_enqueue_worker_result(
    task_wallpaper_t *task,
    const task_wallpaper_worker_result_t *result);
bool task_wallpaper_take_worker_command(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_t *command);
bool task_wallpaper_take_status_ready(
    task_wallpaper_t *task,
    task_wallpaper_status_ready_t *status);
bool task_wallpaper_tick(task_wallpaper_t *task, uint64_t now_ms);
bool task_wallpaper_handle_command(task_wallpaper_t *task,
                                   const app_ui_command_t *command,
                                   uint64_t now_ms);
bool task_wallpaper_take_state(task_wallpaper_t *task, uint64_t now_ms,
                               app_ui_msg_t *message);
