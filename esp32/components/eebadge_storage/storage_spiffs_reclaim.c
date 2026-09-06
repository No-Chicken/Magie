#include "eebadge/storage.h"

#ifdef ESP_PLATFORM

#include "esp_err.h"
#include "esp_spiffs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static eebadge_spiffs_reclaim_result_t reclaim_failure(
    eebadge_spiffs_context_t *context,
    eebadge_spiffs_reclaim_result_t result)
{
    if (context != NULL) {
        context->directory.last_error =
            result == EEBADGE_SPIFFS_RECLAIM_FULL
                ? EEBADGE_STORAGE_ERROR_FULL
                : EEBADGE_STORAGE_ERROR_IO;
    }
    return result;
}

eebadge_spiffs_reclaim_result_t
eebadge_spiffs_reclaim_deleted_incrementally(
    eebadge_spiffs_context_t *context, size_t target_bytes,
    size_t step_bytes, eebadge_spiffs_reclaim_observer_t observer,
    void *observer_ctx)
{
    if (context == NULL || target_bytes == 0U || step_bytes == 0U ||
        context->directory.partition_label[0] == '\0') {
        return reclaim_failure(context, EEBADGE_SPIFFS_RECLAIM_IO);
    }
    context->directory.last_error = EEBADGE_STORAGE_ERROR_NONE;
    size_t total = 0U;
    size_t used = 0U;
    const char *label = context->directory.partition_label;
    if (esp_spiffs_info(label, &total, &used) != ESP_OK || used > total) {
        return reclaim_failure(context, EEBADGE_SPIFFS_RECLAIM_IO);
    }
    if (target_bytes > total - used) {
        return reclaim_failure(context, EEBADGE_SPIFFS_RECLAIM_FULL);
    }

    size_t target = 0U;
    while (target < target_bytes) {
        const size_t remaining = target_bytes - target;
        target += remaining < step_bytes ? remaining : step_bytes;
        if (observer != NULL) {
            observer(observer_ctx, target, false, false);
        }
        const esp_err_t error = esp_spiffs_gc(label, target);
        if (observer != NULL) {
            observer(observer_ctx, target, true, error == ESP_OK);
        }
        vTaskDelay(1U);
        if (error != ESP_OK) {
            return reclaim_failure(
                context,
                error == ESP_ERR_NOT_FINISHED
                    ? EEBADGE_SPIFFS_RECLAIM_FULL
                    : EEBADGE_SPIFFS_RECLAIM_IO);
        }
    }
    return EEBADGE_SPIFFS_RECLAIM_SUCCEEDED;
}

#endif
