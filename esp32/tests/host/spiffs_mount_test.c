#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/storage.h"
#include "esp_partition.h"
#include "esp_spiffs.h"

#define TEST_PARTITION_BYTES 1025U
#define EXPECTED_SCAN_MAX_BYTES 256U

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
} fake_state_t;

static fake_state_t g_fake;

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
            g_fake.maximum_read_size <= EXPECTED_SCAN_MAX_BYTES,
        test,
        "scan must cover the partition in bounded reads before retry");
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
            !g_fake.mount_format[0],
        test,
        "nonblank data must prevent a formatting retry");
}

static bool test_read_error_never_formats(void)
{
    const char *test = "read_error_never_formats";
    reset_fake();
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
            !g_fake.mount_format[0],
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
            g_fake.mount_format[1],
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
            g_fake.find_label_null,
        test,
        "empty label must be normalized to NULL for all ESP-IDF APIs");
}

int main(void)
{
    if (!test_direct_mount_success() ||
        !test_blank_partition_formats_once() ||
        !test_nonblank_partition_never_formats() ||
        !test_read_error_never_formats() ||
        !test_format_retry_failure_is_returned() ||
        !test_empty_label_uses_default_partition()) {
        return 1;
    }
    puts(
        "EEBADGE_SPIFFS_MOUNT_HOST_OK "
        "cases=6 blank_scan=bounded fail_closed=1");
    return 0;
}
