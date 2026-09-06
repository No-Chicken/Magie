#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/storage.h"
#include "esp_err.h"
#include "esp_spiffs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define STEP_BYTES (64U * 1024U)
#define TARGET_BYTES 3182572U
#define MAX_CALLS 64U

typedef struct {
    size_t total;
    size_t used;
    size_t targets[MAX_CALLS];
    size_t calls;
    size_t fail_call;
    size_t delays;
    size_t observer_starts;
    size_t observer_completes;
    bool observer_valid;
} fake_state_t;

static fake_state_t g_fake;

esp_err_t esp_spiffs_info(
    const char *partition_label, size_t *total_bytes, size_t *used_bytes)
{
    if (partition_label == NULL || strcmp(partition_label, "storage") != 0 ||
        total_bytes == NULL || used_bytes == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *total_bytes = g_fake.total;
    *used_bytes = g_fake.used;
    return ESP_OK;
}

esp_err_t esp_spiffs_gc(
    const char *partition_label, size_t size_to_gc)
{
    if (partition_label == NULL || strcmp(partition_label, "storage") != 0 ||
        g_fake.calls >= MAX_CALLS) {
        return ESP_FAIL;
    }
    g_fake.targets[g_fake.calls++] = size_to_gc;
    return g_fake.fail_call != 0U && g_fake.calls == g_fake.fail_call
               ? ESP_ERR_NOT_FINISHED
               : ESP_OK;
}

void vTaskDelay(TickType_t ticks)
{
    if (ticks != 1U) {
        g_fake.observer_valid = false;
    }
    g_fake.delays++;
}

static void observe(
    void *ctx, size_t target_bytes, bool completed, bool succeeded)
{
    fake_state_t *state = ctx;
    if (state != &g_fake || target_bytes == 0U) {
        g_fake.observer_valid = false;
        return;
    }
    if (!completed) {
        state->observer_starts++;
        if (succeeded || state->observer_starts !=
                             state->observer_completes + 1U) {
            state->observer_valid = false;
        }
        return;
    }
    state->observer_completes++;
    if (!succeeded || state->observer_completes != state->observer_starts) {
        state->observer_valid = false;
    }
}

static void reset_fake(eebadge_spiffs_context_t *context)
{
    memset(&g_fake, 0, sizeof(g_fake));
    g_fake.total = 6353217U;
    g_fake.used = 3117036U;
    g_fake.observer_valid = true;
    memset(context, 0, sizeof(*context));
    memcpy(
        context->directory.partition_label, "storage",
        sizeof("storage"));
}

static bool test_success_reaches_exact_target(void)
{
    eebadge_spiffs_context_t context;
    reset_fake(&context);
    const eebadge_spiffs_reclaim_result_t result =
        eebadge_spiffs_reclaim_deleted_incrementally(
            &context, TARGET_BYTES, STEP_BYTES, observe, &g_fake);
    const size_t expected_calls =
        (TARGET_BYTES + STEP_BYTES - 1U) / STEP_BYTES;
    if (result != EEBADGE_SPIFFS_RECLAIM_SUCCEEDED ||
        g_fake.calls != expected_calls ||
        g_fake.delays != expected_calls ||
        g_fake.observer_starts != expected_calls ||
        g_fake.observer_completes != expected_calls ||
        !g_fake.observer_valid ||
        g_fake.targets[expected_calls - 1U] != TARGET_BYTES) {
        return false;
    }
    for (size_t index = 0U; index < expected_calls; ++index) {
        const size_t expected =
            (index + 1U) * STEP_BYTES < TARGET_BYTES
                ? (index + 1U) * STEP_BYTES
                : TARGET_BYTES;
        if (g_fake.targets[index] != expected) {
            return false;
        }
    }
    return true;
}

static bool test_fail_closed_paths(void)
{
    eebadge_spiffs_context_t context;
    reset_fake(&context);
    g_fake.fail_call = 3U;
    if (eebadge_spiffs_reclaim_deleted_incrementally(
            &context, TARGET_BYTES, STEP_BYTES, NULL, NULL) !=
            EEBADGE_SPIFFS_RECLAIM_FULL ||
        g_fake.calls != 3U || g_fake.delays != 3U ||
        context.directory.last_error != EEBADGE_STORAGE_ERROR_FULL) {
        return false;
    }
    reset_fake(&context);
    g_fake.used = g_fake.total - TARGET_BYTES + 1U;
    return eebadge_spiffs_reclaim_deleted_incrementally(
               &context, TARGET_BYTES, STEP_BYTES, NULL, NULL) ==
               EEBADGE_SPIFFS_RECLAIM_FULL &&
           g_fake.calls == 0U && g_fake.delays == 0U &&
           context.directory.last_error == EEBADGE_STORAGE_ERROR_FULL;
}

int main(void)
{
    if (!test_success_reaches_exact_target() ||
        !test_fail_closed_paths()) {
        fputs("EEBADGE_SPIFFS_RECLAIM_TEST_FAILED\n", stderr);
        return 1;
    }
    puts(
        "EEBADGE_SPIFFS_RECLAIM_HOST_OK cases=3 step=65536 "
        "target=3182572 fail_closed=1");
    return 0;
}
