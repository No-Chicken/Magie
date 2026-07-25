#include "codex_usage_service_fake.h"

#include <string.h>

#define DEMO_AUTH_EPOCH "0123456789abcdef0123456789abcdef"

typedef struct {
    const char *name;
    codex_usage_snapshot_t snapshot;
} codex_usage_demo_entry_t;

static const codex_usage_demo_entry_t DEMOS[] = {
    {
        .name = "complete",
        .snapshot = {
            .schema_version = 1U,
            .status = CODEX_USAGE_STATUS_READY,
            .auth_epoch = DEMO_AUTH_EPOCH,
            .fetched_at = UINT64_C(1784860200),
            .calendar_date = "2026-07-24",
            .has_plan_type = true,
            .plan_type = "Team Compatible Offline Demo",
            .primary = {
                .available = true,
                .used_percent = 68U,
                .has_window_minutes = true,
                .window_minutes = 300U,
            },
            .secondary = {
                .available = true,
                .used_percent = 37U,
                .has_window_minutes = true,
                .window_minutes = 10080U,
            },
            .today = {
                .available = true,
                .bucket_date = "2026-07-24",
                .total_tokens = UINT64_C(9876543210),
            },
        },
    },
    {
        .name = "partial",
        .snapshot = {
            .schema_version = 1U,
            .status = CODEX_USAGE_STATUS_PARTIAL,
            .auth_epoch = DEMO_AUTH_EPOCH,
            .fetched_at = UINT64_C(1784860260),
            .calendar_date = "2026-07-24",
            .primary = {
                .available = true,
                .used_percent = 99U,
                .has_window_minutes = true,
                .window_minutes = 300U,
            },
        },
    },
    {
        .name = "unavailable",
        .snapshot = {
            .schema_version = 1U,
            .status = CODEX_USAGE_STATUS_CODEX_UNAVAILABLE,
            .auth_epoch = DEMO_AUTH_EPOCH,
            .fetched_at = UINT64_C(1784860320),
            .calendar_date = "2026-07-24",
        },
    },
    {
        .name = "refreshing",
        .snapshot = {
            .schema_version = 1U,
            .status = CODEX_USAGE_STATUS_READY,
            .auth_epoch = DEMO_AUTH_EPOCH,
            .fetched_at = UINT64_C(1784860380),
            .calendar_date = "2026-07-24",
            .has_plan_type = true,
            .plan_type = "Team Compatible Offline Demo",
            .primary = {
                .available = true,
                .used_percent = 71U,
                .has_window_minutes = true,
                .window_minutes = 300U,
            },
            .secondary = {
                .available = true,
                .used_percent = 39U,
                .has_window_minutes = true,
                .window_minutes = 10080U,
            },
            .today = {
                .available = true,
                .bucket_date = "2026-07-24",
                .total_tokens = UINT64_C(9999999999),
            },
        },
    },
};

size_t codex_usage_demo_count(void)
{
    return sizeof(DEMOS) / sizeof(DEMOS[0]);
}

const char *codex_usage_demo_name(size_t index)
{
    return index < codex_usage_demo_count() ? DEMOS[index].name : NULL;
}

bool codex_usage_demo_get(size_t index, codex_usage_snapshot_t *output)
{
    if (index >= codex_usage_demo_count() || output == NULL) {
        return false;
    }
    *output = DEMOS[index].snapshot;
    return true;
}
