#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

void fake_runtime_reset(void);
void fake_event_loop_create_result(esp_err_t result);
void fake_queue_fail_create_after(size_t successful_creates);
size_t fake_queue_create_count(void);
size_t fake_queue_delete_count(void);
size_t fake_event_loop_create_count(void);
size_t fake_event_loop_delete_count(void);

typedef void (*fake_runtime_decode_callback_t)(void *context);
typedef void (*fake_runtime_read_hook_t)(void *context);
typedef void (*fake_runtime_worker_done_hook_t)(void *context);
void fake_runtime_animation_set_blob(const uint8_t *bytes, uint32_t length);
void fake_runtime_animation_expect_key(const char *key);
void fake_runtime_animation_fail_alloc_after(size_t successful_allocations);
void fake_runtime_animation_fail_record_alloc_once_at(size_t allocation_index);
size_t fake_runtime_animation_record_live_allocations(void);
void *fake_runtime_animation_record_alloc(size_t bytes);
void fake_runtime_animation_record_free(void *memory);
void fake_runtime_animation_fail_task_create(bool fail);
void fake_runtime_animation_fail_reads(bool fail);
void fake_runtime_animation_set_read_hook(fake_runtime_read_hook_t hook,
                                           void *context);
void fake_runtime_animation_set_worker_done_hook(
    fake_runtime_worker_done_hook_t hook, void *context);
void fake_runtime_animation_worker_done(void *context);
bool fake_runtime_animation_package_cache_allowed(void);
void fake_runtime_animation_set_package_cache_allowed(bool allowed);
void fake_runtime_complete_decode(void);
size_t fake_runtime_live_allocations(void);
size_t fake_runtime_allocation_count(void);
size_t fake_runtime_free_count(void);
size_t fake_runtime_task_create_count(void);
size_t fake_runtime_task_delete_count(void);
size_t fake_runtime_read_count(void);
size_t fake_runtime_read_bytes(void);
size_t fake_runtime_free_while_read_count(void);
size_t fake_runtime_wrong_key_read_count(void);
size_t fake_runtime_keyed_read_count(void);
bool fake_runtime_animation_register(fake_runtime_decode_callback_t callback,
                                     void *context);
void fake_runtime_animation_unregister(void *context);
bool fake_runtime_animation_callback_active(void);
uint32_t fake_runtime_animation_length(void);
size_t fake_runtime_animation_read(uint32_t offset, uint8_t *bytes,
                                   size_t length);
size_t fake_runtime_animation_read_keyed(
    const char *key, uint32_t offset, uint8_t *bytes, size_t length);
