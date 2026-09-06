#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "tasks/task_wallpaper.h"

/*
 * Dedicated non-UI I/O owner:
 * - stack: 12288 bytes (repository/codec call-frame headroom)
 * - priority: 3 (below the 20 ms business runtime at priority 4)
 * - callback queue: WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH fixed entries
 * - callback copy: WALLPAPER_BLE_CALLBACK_MAX_FRAME_BYTES maximum
 * - poll: WALLPAPER_IO_WORKER_COMMAND_POLL_MS
 *
 * NimBLE callback overflow is coalesced to BUSY. The worker executes at most
 * one immutable command action per iteration. The worker only consults atomic
 * epoch snapshots before radio/storage side effects; normalized LOAD results
 * are admitted against Task-owned generation and request identity. Teardown
 * commands retain Task 5 FIFO semantics.
 */
#define WALLPAPER_IO_WORKER_STACK_BYTES 12288U
#define WALLPAPER_IO_WORKER_PRIORITY 3U
#define WALLPAPER_IO_WORKER_COMMAND_POLL_MS 10U

esp_err_t wallpaper_io_worker_start(
    task_wallpaper_t *business, bool persistence_available);
esp_err_t wallpaper_io_worker_stop(void);

/* Internal product reset hook; no UI command exposes this operation. */
bool wallpaper_io_worker_factory_reset(void);
