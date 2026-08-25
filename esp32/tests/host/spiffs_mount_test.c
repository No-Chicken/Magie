#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/storage.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_spiffs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TEST_PARTITION_BYTES 1025U
#define LARGE_PARTITION_BYTES (27U * 1024U * 1024U)
#define EXPECTED_SCAN_CHUNK_BYTES 4096U
#define EXPECTED_DELAY_BUDGET_BYTES (64U * 1024U)
#define EXPECTED_READS_PER_DELAY \
    (EXPECTED_DELAY_BUDGET_BYTES / EXPECTED_SCAN_CHUNK_BYTES)
#define EXPECTED_LARGE_READ_CALLS \
    (LARGE_PARTITION_BYTES / EXPECTED_SCAN_CHUNK_BYTES)
#define RECLAIM_STEP_BYTES (64U * 1024U)
#define RECLAIM_TARGET_BYTES 3182572U
#define MAX_RECLAIM_CALLS 64U

typedef struct {
    esp_err_t mount_results[2];
    size_t mount_calls;
    bool mount_format[2];
    bool mount_label_null[2];
    char mount_label[2][17];
    bool partition_available;
    esp_partition_t partition;
    size_t find_calls;
    bool find_label_null;
    char find_label[17];
    size_t read_calls;
    size_t read_fail_call;
    size_t maximum_read_size;
    size_t total_read_size;
    size_t next_expected_offset;
    bool has_nonblank_byte;
    size_t nonblank_offset;
    bool read_bounds_valid;
    bool allocation_fail;
    size_t allocation_calls;
    size_t successful_allocations;
    size_t free_calls;
    size_t requested_allocation_size;
    uint32_t requested_allocation_caps;
    bool allocation_request_valid;
    bool allocation_outstanding;
    bool free_valid;
    size_t delay_calls;
    bool delay_ticks_valid;
    size_t reads_at_last_delay;
    size_t maximum_reads_between_delays;
    esp_err_t info_result;
    size_t info_total;
    size_t info_used;
    size_t info_calls;
    char info_label[17];
    esp_err_t gc_results[MAX_RECLAIM_CALLS];
    size_t gc_targets[MAX_RECLAIM_CALLS];
    size_t gc_calls;
    size_t gc_fail_call;
    char gc_label[17];
    esp_err_t unmount_result;
    size_t unmount_calls;
    char unmount_label[17];
} fake_state_t;

static fake_state_t g_fake;
static uint8_t g_scan_buffer[EXPECTED_SCAN_CHUNK_BYTES];

static bool check(bool condition, const char *test, const char *detail);

static void copy_label(char destination[17], const char *label)
{
    memset(destination, 0, 17U);
    if (label != NULL) {
        const size_t length = strlen(label);
        const size_t count = length < 16U ? length : 16U;
        memcpy(destination, label, count);
    }
}

static void reset_fake(void)
{
    memset(&g_fake, 0, sizeof(g_fake));
    g_fake.mount_results[0] = ESP_FAIL;
    g_fake.mount_results[1] = ESP_FAIL;
    g_fake.partition_available = true;
    g_fake.partition.size = TEST_PARTITION_BYTES;
    copy_label(g_fake.partition.label, "storage");
    g_fake.read_bounds_valid = true;
    g_fake.allocation_request_valid = true;
    g_fake.free_valid = true;
    g_fake.delay_ticks_valid = true;
    g_fake.info_result = ESP_OK;
    g_fake.info_total = 23U * 1024U * 1024U;
    g_fake.info_used = 5U * 1024U * 1024U;
    g_fake.unmount_result = ESP_OK;
}

esp_err_t esp_vfs_spiffs_register(const esp_vfs_spiffs_conf_t *config)
{
    if (config == NULL || g_fake.mount_calls >= 2U) {
        return ESP_ERR_INVALID_ARG;
    }
    const size_t call = g_fake.mount_calls++;
    g_fake.mount_format[call] = config->format_if_mount_failed;
    g_fake.mount_label_null[call] = config->partition_label == NULL;
    copy_label(g_fake.mount_label[call], config->partition_label);
    return g_fake.mount_results[call];
}

esp_err_t esp_vfs_spiffs_unregister(const char *partition_label)
{
    g_fake.unmount_calls++;
    copy_label(g_fake.unmount_label, partition_label);
    return g_fake.unmount_result;
}

static bool test_spiffs_operations_replace_stale_error(void)
{
    const char *test = "spiffs_operations_replace_stale_error";
    reset_fake();
    g_fake.mount_results[0] = ESP_OK;
    eebadge_spiffs_context_t context;
    if (!check(eebadge_spiffs_mount(
                   &context, "/storage", "storage"),
               test, "fixture mount must succeed")) {
        return false;
    }
    eebadge_blob_store_t store = eebadge_spiffs_blob_store(&context);
    context.directory.last_error = EEBADGE_STORAGE_ERROR_FULL;
    g_fake.info_result = ESP_FAIL;
    eebadge_blob_space_t space;
    if (!check(
            !eebadge_blob_space(&store, &space) &&
                eebadge_blob_last_error(&store) ==
                    EEBADGE_STORAGE_ERROR_IO,
            test, "geometry failure must replace stale FULL with IO")) {
        return false;
    }
    context.directory.last_error = EEBADGE_STORAGE_ERROR_FULL;
    g_fake.unmount_result = ESP_FAIL;
    return check(
        !eebadge_spiffs_unmount(&context) &&
            eebadge_blob_last_error(&store) == EEBADGE_STORAGE_ERROR_IO &&
            g_fake.unmount_calls == 1U &&
            strcmp(g_fake.unmount_label, "storage") == 0,
        test, "unmount failure must capture its own partition-local IO");
}

esp_err_t esp_spiffs_info(
    const char *partition_label, size_t *total_bytes, size_t *used_bytes)
{
    g_fake.info_calls++;
    copy_label(g_fake.info_label, partition_label);
    if (g_fake.info_result != ESP_OK ||
        total_bytes == NULL || used_bytes == NULL) {
        return g_fake.info_result == ESP_OK
                   ? ESP_ERR_INVALID_ARG : g_fake.info_result;
    }
    *total_bytes = g_fake.info_total;
    *used_bytes = g_fake.info_used;
    return ESP_OK;
}

esp_err_t esp_spiffs_gc(
    const char *partition_label, size_t size_to_gc)
{
    copy_label(g_fake.gc_label, partition_label);
    if (g_fake.gc_calls >= MAX_RECLAIM_CALLS) {
        return ESP_FAIL;
    }
    const size_t call = g_fake.gc_calls++;
    g_fake.gc_targets[call] = size_to_gc;
    if (g_fake.gc_fail_call != 0U &&
        g_fake.gc_calls == g_fake.gc_fail_call) {
        return ESP_ERR_NOT_FINISHED;
    }
    return g_fake.gc_results[call];
}

const esp_partition_t *esp_partition_find_first(
    esp_partition_type_t type,
    esp_partition_subtype_t subtype,
    const char *label)
{
    if (type != ESP_PARTITION_TYPE_DATA ||
        subtype != ESP_PARTITION_SUBTYPE_DATA_SPIFFS) {
        return NULL;
    }
    g_fake.find_calls++;
    g_fake.find_label_null = label == NULL;
    copy_label(g_fake.find_label, label);
    return g_fake.partition_available ? &g_fake.partition : NULL;
}

esp_err_t esp_partition_read(
    const esp_partition_t *partition,
    size_t src_offset,
    void *destination,
    size_t size)
{
    g_fake.read_calls++;
    if (partition != &g_fake.partition ||
        destination == NULL ||
        src_offset != g_fake.next_expected_offset ||
        src_offset > partition->size ||
        size > (size_t)partition->size - src_offset) {
        g_fake.read_bounds_valid = false;
        return ESP_ERR_INVALID_ARG;
    }
    if (size > g_fake.maximum_read_size) {
        g_fake.maximum_read_size = size;
    }
    if (g_fake.read_fail_call != 0U &&
        g_fake.read_calls == g_fake.read_fail_call) {
        return ESP_FAIL;
    }
    memset(destination, 0xff, size);
    if (g_fake.has_nonblank_byte &&
        g_fake.nonblank_offset >= src_offset &&
        g_fake.nonblank_offset - src_offset < size) {
        ((uint8_t *)destination)[g_fake.nonblank_offset - src_offset] = 0x00;
    }
    g_fake.total_read_size += size;
    g_fake.next_expected_offset += size;
    return ESP_OK;
}

void *heap_caps_malloc(size_t size, uint32_t caps)
{
    g_fake.allocation_calls++;
    g_fake.requested_allocation_size = size;
    g_fake.requested_allocation_caps = caps;
    if (size != sizeof(g_scan_buffer) ||
        (caps & MALLOC_CAP_8BIT) == 0U ||
        g_fake.allocation_outstanding) {
        g_fake.allocation_request_valid = false;
        return NULL;
    }
    if (g_fake.allocation_fail) {
        return NULL;
    }
    g_fake.successful_allocations++;
    g_fake.allocation_outstanding = true;
    return g_scan_buffer;
}

void heap_caps_free(void *memory)
{
    g_fake.free_calls++;
    if (memory != g_scan_buffer || !g_fake.allocation_outstanding) {
        g_fake.free_valid = false;
        return;
    }
    g_fake.allocation_outstanding = false;
}

void vTaskDelay(TickType_t ticks)
{
    g_fake.delay_calls++;
    if (ticks < 1U) {
        g_fake.delay_ticks_valid = false;
    }
    const size_t reads_since_delay =
        g_fake.read_calls - g_fake.reads_at_last_delay;
    if (reads_since_delay > g_fake.maximum_reads_between_delays) {
        g_fake.maximum_reads_between_delays = reads_since_delay;
    }
    g_fake.reads_at_last_delay = g_fake.read_calls;
}

static bool check(bool condition, const char *test, const char *detail)
{
    if (!condition) {
        fprintf(
            stderr,
            "EEBADGE_SPIFFS_MOUNT_TEST_FAILED case=%s detail=%s\n",
            test,
            detail);
    }
    return condition;
}

static bool allocation_is_balanced(void)
{
    return g_fake.free_calls == g_fake.successful_allocations &&
           !g_fake.allocation_outstanding &&
           g_fake.free_valid;
}

static bool test_direct_mount_success(void)
{
    const char *test = "direct_mount_success";
    reset_fake();
    g_fake.mount_results[0] = ESP_OK;
    eebadge_spiffs_context_t context;
    if (!check(
            eebadge_spiffs_mount(&context, "/storage", "storage"),
            test,
            "initial mount must succeed")) {
        return false;
    }
    return check(
        g_fake.mount_calls == 1U &&
            !g_fake.mount_format[0] &&
            g_fake.find_calls == 0U &&
            g_fake.read_calls == 0U,
        test,
        "successful initial mount must not scan or format");
}

static bool test_mounted_store_reports_runtime_geometry(void)
{
    const char *test = "mounted_store_reports_runtime_geometry";
    reset_fake();
    g_fake.mount_results[0] = ESP_OK;
    eebadge_spiffs_context_t context;
    if (!check(eebadge_spiffs_mount(
                   &context, "/storage", "storage"),
               test, "fixture mount must succeed")) {
        return false;
    }
    const eebadge_blob_store_t store =
        eebadge_spiffs_blob_store(&context);
    eebadge_blob_space_t space = {0};
    if (!check(eebadge_blob_space(&store, &space), test,
               "mounted store must expose SPIFFS geometry")) {
        return false;
    }
    return check(
        space.total_bytes == g_fake.info_total &&
            space.used_bytes == g_fake.info_used &&
            g_fake.info_calls == 1U &&
            strcmp(g_fake.info_label, "storage") == 0,
        test, "geometry must come from the mounted partition label");
}

typedef struct {
    size_t started;
    size_t completed;
    size_t last_target;
    bool order_valid;
    bool success_valid;
} reclaim_observer_state_t;

static void observe_reclaim(
    void *ctx, size_t target_bytes, bool completed, bool succeeded)
{
    reclaim_observer_state_t *state = ctx;
    if (state == NULL || target_bytes < state->last_target) {
        if (state != NULL) {
            state->order_valid = false;
        }
        return;
    }
    if (!completed) {
        state->started++;
        state->last_target = target_bytes;
        if (succeeded || state->started != state->completed + 1U) {
            state->order_valid = false;
        }
        return;
    }
    state->completed++;
    if (state->completed != state->started || !succeeded) {
        state->success_valid = false;
    }
}

static bool test_reclaim_deleted_pages_uses_incremental_targets(void)
{
    const char *test = "reclaim_deleted_pages_incremental";
    reset_fake();
    g_fake.mount_results[0] = ESP_OK;
    g_fake.info_total = 6353217U;
    g_fake.info_used = 3117036U;
    eebadge_spiffs_context_t context;
    if (!check(eebadge_spiffs_mount(
                   &context, "/storage", "storage"),
               test, "fixture mount must succeed")) {
        return false;
    }
    reclaim_observer_state_t observer = {
        .order_valid = true,
        .success_valid = true,
    };
    const eebadge_spiffs_reclaim_result_t result =
        eebadge_spiffs_reclaim_deleted_incrementally(
            &context, RECLAIM_TARGET_BYTES, RECLAIM_STEP_BYTES,
            observe_reclaim, &observer);
    const size_t expected_calls =
        (RECLAIM_TARGET_BYTES + RECLAIM_STEP_BYTES - 1U) /
        RECLAIM_STEP_BYTES;
    bool targets_valid = g_fake.gc_calls == expected_calls;
    for (size_t index = 0U;
         targets_valid && index < g_fake.gc_calls; ++index) {
        const size_t expected =
            (index + 1U) * RECLAIM_STEP_BYTES < RECLAIM_TARGET_BYTES
                ? (index + 1U) * RECLAIM_STEP_BYTES
                : RECLAIM_TARGET_BYTES;
        targets_valid = g_fake.gc_targets[index] == expected;
    }
    return check(
        result == EEBADGE_SPIFFS_RECLAIM_SUCCEEDED &&
            targets_valid &&
            g_fake.gc_targets[g_fake.gc_calls - 1U] ==
                RECLAIM_TARGET_BYTES &&
            g_fake.delay_calls == expected_calls &&
            observer.started == expected_calls &&
            observer.completed == expected_calls &&
            observer.order_valid && observer.success_valid &&
            strcmp(g_fake.gc_label, "storage") == 0,
        test,
        "GC must advance by 64 KiB, yield per batch, and hit exact target");
}

static bool test_reclaim_deleted_pages_fails_closed(void)
{
    const char *test = "reclaim_deleted_pages_fail_closed";
    reset_fake();
    g_fake.mount_results[0] = ESP_OK;
    g_fake.info_total = 6353217U;
    g_fake.info_used = 3117036U;
    g_fake.gc_fail_call = 3U;
    eebadge_spiffs_context_t context;
    if (!check(eebadge_spiffs_mount(
                   &context, "/storage", "storage"),
               test, "fixture mount must succeed")) {
        return false;
    }
    const eebadge_spiffs_reclaim_result_t gc_failure =
        eebadge_spiffs_reclaim_deleted_incrementally(
            &context, RECLAIM_TARGET_BYTES, RECLAIM_STEP_BYTES,
            NULL, NULL);
    const size_t calls_after_gc_failure = g_fake.gc_calls;
    const size_t delays_after_gc_failure = g_fake.delay_calls;
    g_fake.gc_fail_call = 0U;
    g_fake.info_used = g_fake.info_total - RECLAIM_TARGET_BYTES + 1U;
    const eebadge_spiffs_reclaim_result_t capacity_failure =
        eebadge_spiffs_reclaim_deleted_incrementally(
            &context, RECLAIM_TARGET_BYTES, RECLAIM_STEP_BYTES,
            NULL, NULL);
    const eebadge_blob_store_t store =
        eebadge_spiffs_blob_store(&context);
    return check(
        gc_failure == EEBADGE_SPIFFS_RECLAIM_FULL &&
            calls_after_gc_failure == 3U &&
            delays_after_gc_failure == 3U &&
            capacity_failure == EEBADGE_SPIFFS_RECLAIM_FULL &&
            g_fake.gc_calls == calls_after_gc_failure &&
            eebadge_blob_last_error(&store) ==
                EEBADGE_STORAGE_ERROR_FULL,
        test,
        "GC failure and theoretical shortfall must stop before advertising");
}

static bool test_directory_failure_captures_its_own_error(void)
{
    const char *test = "directory_failure_captures_its_own_error";
    eebadge_directory_context_t context;
    if (!check(eebadge_directory_context_init(
                   &context, "Z:/eebadge/path/that/does/not/exist"),
               test, "context initialization must be lexical")) {
        return false;
    }
    const eebadge_blob_store_t store =
        eebadge_directory_blob_store(&context);
    if (!check(
        store.last_error != NULL &&
            !eebadge_blob_open_staging(&store, "upload.tmp", 1U) &&
            eebadge_blob_last_error(&store) == EEBADGE_STORAGE_ERROR_IO,
        test, "failing operation must expose its immediately captured error")) {
        return false;
    }
    context.last_error = EEBADGE_STORAGE_ERROR_FULL;
    eebadge_directory_blob_stream_t stream = {
        .directory = &context,
    };
    uint8_t byte = 0U;
    return check(
        !eebadge_directory_blob_stream_read(
            &stream, 0U, &byte, sizeof(byte)) &&
            eebadge_blob_last_error(&store) == EEBADGE_STORAGE_ERROR_IO,
        test, "stream read must replace a stale error with its own failure");
}

static bool test_blank_partition_formats_once(void)
{
    const char *test = "blank_partition_formats_once";
    reset_fake();
    g_fake.mount_results[1] = ESP_OK;
    eebadge_spiffs_context_t context;
    if (!check(
            eebadge_spiffs_mount(&context, "/storage", "storage"),
            test,
            "blank partition must receive one formatting retry")) {
        return false;
    }
    return check(
        g_fake.mount_calls == 2U &&
            !g_fake.mount_format[0] &&
            g_fake.mount_format[1] &&
            g_fake.find_calls == 1U &&
            g_fake.read_bounds_valid &&
            g_fake.total_read_size == TEST_PARTITION_BYTES &&
            g_fake.maximum_read_size <= EXPECTED_SCAN_CHUNK_BYTES &&
            g_fake.allocation_request_valid &&
            allocation_is_balanced(),
        test,
        "scan must cover the partition in bounded reads before retry");
}

static bool test_large_blank_partition_scans_cooperatively(void)
{
    const char *test = "large_blank_partition_scans_cooperatively";
    reset_fake();
    g_fake.partition.size = LARGE_PARTITION_BYTES;
    g_fake.mount_results[1] = ESP_OK;
    eebadge_spiffs_context_t context;
    if (!check(
            eebadge_spiffs_mount(&context, "/storage", "storage"),
            test,
            "large blank partition must receive one formatting retry")) {
        return false;
    }
    const size_t final_reads_since_delay =
        g_fake.read_calls - g_fake.reads_at_last_delay;
    return check(
        g_fake.mount_calls == 2U &&
            g_fake.read_bounds_valid &&
            g_fake.total_read_size == LARGE_PARTITION_BYTES &&
            g_fake.read_calls <= EXPECTED_LARGE_READ_CALLS &&
            g_fake.maximum_read_size == EXPECTED_SCAN_CHUNK_BYTES &&
            g_fake.delay_calls >= EXPECTED_LARGE_READ_CALLS /
                                      EXPECTED_READS_PER_DELAY - 1U &&
            g_fake.delay_calls <= EXPECTED_LARGE_READ_CALLS /
                                      EXPECTED_READS_PER_DELAY &&
            g_fake.delay_ticks_valid &&
            g_fake.maximum_reads_between_delays <=
                EXPECTED_READS_PER_DELAY &&
            final_reads_since_delay <= EXPECTED_READS_PER_DELAY &&
            g_fake.allocation_request_valid &&
            allocation_is_balanced(),
        test,
        "27 MiB scan must use <=6912 reads and yield at least every 64 KiB");
}

static bool test_nonblank_partition_never_formats(void)
{
    const char *test = "nonblank_partition_never_formats";
    reset_fake();
    g_fake.has_nonblank_byte = true;
    g_fake.nonblank_offset = 513U;
    eebadge_spiffs_context_t context;
    if (!check(
            !eebadge_spiffs_mount(&context, "/storage", "storage"),
            test,
            "nonblank partition must fail closed")) {
        return false;
    }
    return check(
        g_fake.mount_calls == 1U &&
            g_fake.find_calls == 1U &&
            g_fake.read_calls != 0U &&
            !g_fake.mount_format[0] &&
            allocation_is_balanced(),
        test,
        "nonblank data must prevent a formatting retry");
}

static bool test_read_error_never_formats(void)
{
    const char *test = "read_error_never_formats";
    reset_fake();
    g_fake.partition.size = EXPECTED_SCAN_CHUNK_BYTES + 1U;
    g_fake.read_fail_call = 2U;
    eebadge_spiffs_context_t context;
    if (!check(
            !eebadge_spiffs_mount(&context, "/storage", "storage"),
            test,
            "scan error must fail closed")) {
        return false;
    }
    return check(
        g_fake.mount_calls == 1U &&
            g_fake.read_calls == 2U &&
            !g_fake.mount_format[0] &&
            allocation_is_balanced(),
        test,
        "read failure must prevent a formatting retry");
}

static bool test_format_retry_failure_is_returned(void)
{
    const char *test = "format_retry_failure_is_returned";
    reset_fake();
    eebadge_spiffs_context_t context;
    if (!check(
            !eebadge_spiffs_mount(&context, "/storage", "storage"),
            test,
            "failed formatting retry must return false")) {
        return false;
    }
    return check(
        g_fake.mount_calls == 2U &&
            !g_fake.mount_format[0] &&
            g_fake.mount_format[1] &&
            allocation_is_balanced(),
        test,
        "mount must be attempted exactly twice");
}

static bool test_empty_label_uses_default_partition(void)
{
    const char *test = "empty_label_uses_default_partition";
    reset_fake();
    g_fake.mount_results[1] = ESP_OK;
    eebadge_spiffs_context_t context;
    if (!check(
            eebadge_spiffs_mount(&context, "/storage", ""),
            test,
            "empty label must select and initialize the default partition")) {
        return false;
    }
    return check(
            g_fake.mount_label_null[0] &&
            g_fake.mount_label_null[1] &&
            g_fake.find_label_null &&
            allocation_is_balanced(),
        test,
        "empty label must be normalized to NULL for all ESP-IDF APIs");
}

static bool test_null_label_uses_default_partition(void)
{
    const char *test = "null_label_uses_default_partition";
    reset_fake();
    g_fake.mount_results[1] = ESP_OK;
    eebadge_spiffs_context_t context;
    if (!check(
            eebadge_spiffs_mount(&context, "/storage", NULL),
            test,
            "NULL label must select and initialize the default partition")) {
        return false;
    }
    return check(
        g_fake.mount_label_null[0] &&
            g_fake.mount_label_null[1] &&
            g_fake.find_label_null &&
            allocation_is_balanced(),
        test,
        "NULL label must remain NULL for all ESP-IDF APIs");
}

static bool test_missing_partition_never_formats(void)
{
    const char *test = "missing_partition_never_formats";
    reset_fake();
    g_fake.partition_available = false;
    eebadge_spiffs_context_t context;
    if (!check(
            !eebadge_spiffs_mount(&context, "/storage", "storage"),
            test,
            "missing partition must fail closed")) {
        return false;
    }
    return check(
        g_fake.mount_calls == 1U &&
            g_fake.find_calls == 1U &&
            g_fake.read_calls == 0U &&
            g_fake.allocation_calls == 0U,
        test,
        "missing partition must not allocate, read, or format");
}

static bool test_zero_size_partition_never_formats(void)
{
    const char *test = "zero_size_partition_never_formats";
    reset_fake();
    g_fake.partition.size = 0U;
    eebadge_spiffs_context_t context;
    if (!check(
            !eebadge_spiffs_mount(&context, "/storage", "storage"),
            test,
            "zero-size partition must fail closed")) {
        return false;
    }
    return check(
        g_fake.mount_calls == 1U &&
            g_fake.find_calls == 1U &&
            g_fake.read_calls == 0U &&
            g_fake.allocation_calls == 0U,
        test,
        "zero-size partition must not allocate, read, or format");
}

static bool test_allocator_failure_never_formats(void)
{
    const char *test = "allocator_failure_never_formats";
    reset_fake();
    g_fake.allocation_fail = true;
    eebadge_spiffs_context_t context;
    if (!check(
            !eebadge_spiffs_mount(&context, "/storage", "storage"),
            test,
            "allocator failure must fail closed")) {
        return false;
    }
    return check(
        g_fake.mount_calls == 1U &&
            g_fake.find_calls == 1U &&
            g_fake.allocation_calls == 1U &&
            g_fake.successful_allocations == 0U &&
            g_fake.read_calls == 0U &&
            g_fake.delay_calls == 0U,
        test,
        "allocator failure must not read, delay, free, or format");
}

typedef struct {
    size_t bytes;
    size_t calls;
    size_t maximum_chunk;
} sequential_read_state_t;

static bool consume_sequential_bytes(
    void *ctx, const uint8_t *bytes, size_t length)
{
    sequential_read_state_t *state = ctx;
    if (state == NULL || bytes == NULL || length == 0U) {
        return false;
    }
    state->bytes += length;
    state->calls++;
    if (length > state->maximum_chunk) {
        state->maximum_chunk = length;
    }
    return true;
}

static bool test_large_blob_read_is_sequential_and_cooperative(void)
{
    const char *test = "large_blob_read_is_sequential_and_cooperative";
    const char *key = "spiffs_sequential.bin";
    const size_t total =
        EXPECTED_DELAY_BUDGET_BYTES * 2U + 17U;
    uint8_t write_chunk[EXPECTED_SCAN_CHUNK_BYTES];
    memset(write_chunk, 0x5a, sizeof(write_chunk));
    FILE *file = fopen(key, "wb");
    if (!check(file != NULL, test, "fixture file must open")) {
        return false;
    }
    size_t written = 0U;
    while (written < total) {
        const size_t count =
            total - written < sizeof(write_chunk)
                ? total - written : sizeof(write_chunk);
        if (fwrite(write_chunk, 1U, count, file) != count) {
            fclose(file);
            remove(key);
            return check(false, test, "fixture file must be complete");
        }
        written += count;
    }
    if (fclose(file) != 0) {
        remove(key);
        return check(false, test, "fixture file must close");
    }

    reset_fake();
    eebadge_directory_context_t context;
    uint8_t scratch[EXPECTED_SCAN_CHUNK_BYTES];
    sequential_read_state_t state = {0};
    const bool initialized =
        eebadge_directory_context_init(&context, ".");
    const eebadge_blob_store_t store =
        eebadge_directory_blob_store(&context);
    const bool read = initialized &&
        eebadge_blob_read_sequential(
            &store, key, 0U, total,
            scratch, sizeof(scratch),
            consume_sequential_bytes, &state);
    const bool removed = remove(key) == 0;
    return check(
        read && removed &&
            state.bytes == total &&
            state.calls ==
                (total + EXPECTED_SCAN_CHUNK_BYTES - 1U) /
                    EXPECTED_SCAN_CHUNK_BYTES &&
            state.maximum_chunk == EXPECTED_SCAN_CHUNK_BYTES &&
            g_fake.delay_calls == 2U &&
            g_fake.delay_ticks_valid &&
            context.filesystem_calls <= state.calls + 2U,
        test,
        "one handle must yield after each complete 64 KiB budget");
}

int main(void)
{
    if (!test_directory_failure_captures_its_own_error() ||
        !test_spiffs_operations_replace_stale_error() ||
        !test_mounted_store_reports_runtime_geometry() ||
        !test_reclaim_deleted_pages_uses_incremental_targets() ||
        !test_reclaim_deleted_pages_fails_closed() ||
        !test_direct_mount_success() ||
        !test_blank_partition_formats_once() ||
        !test_large_blank_partition_scans_cooperatively() ||
        !test_nonblank_partition_never_formats() ||
        !test_read_error_never_formats() ||
        !test_format_retry_failure_is_returned() ||
        !test_empty_label_uses_default_partition() ||
        !test_null_label_uses_default_partition() ||
        !test_missing_partition_never_formats() ||
        !test_zero_size_partition_never_formats() ||
        !test_allocator_failure_never_formats() ||
        !test_large_blob_read_is_sequential_and_cooperative()) {
        return 1;
    }
    puts(
        "EEBADGE_SPIFFS_MOUNT_HOST_OK "
        "cases=17 reads_27mib_max=6912 yield_interval_kib=64 "
        "reclaim_target=3182572 fail_closed=1");
    return 0;
}
