#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CODEX_AUTH_EPOCH_CAPACITY 33U
#define CODEX_DATE_CAPACITY 11U
#define CODEX_PLAN_CAPACITY 32U

typedef enum {
    CODEX_USAGE_STATUS_READY = 0,
    CODEX_USAGE_STATUS_PARTIAL,
    CODEX_USAGE_STATUS_LOGIN_REQUIRED,
    CODEX_USAGE_STATUS_UNSUPPORTED_AUTH,
    CODEX_USAGE_STATUS_CODEX_UNAVAILABLE,
    CODEX_USAGE_STATUS_PROTOCOL_ERROR,
    CODEX_USAGE_STATUS_UPSTREAM_ERROR
} codex_usage_status_t;

typedef struct {
    bool available;
    uint8_t used_percent;
    bool has_window_minutes;
    uint32_t window_minutes;
    bool has_resets_at;
    uint64_t resets_at;
} codex_usage_window_t;

typedef struct {
    bool available;
    char bucket_date[CODEX_DATE_CAPACITY];
    uint64_t total_tokens;
} codex_usage_today_t;

typedef struct {
    uint8_t schema_version;
    codex_usage_status_t status;
    char auth_epoch[CODEX_AUTH_EPOCH_CAPACITY];
    uint64_t fetched_at;
    char calendar_date[CODEX_DATE_CAPACITY];
    bool has_plan_type;
    char plan_type[CODEX_PLAN_CAPACITY];
    codex_usage_window_t primary;
    codex_usage_window_t secondary;
    codex_usage_today_t today;
} codex_usage_snapshot_t;

typedef enum {
    CODEX_TRANSPORT_NONE = 0,
    CODEX_TRANSPORT_BRIDGE_UNAVAILABLE,
    CODEX_TRANSPORT_TIMEOUT,
    CODEX_TRANSPORT_RESPONSE_TOO_LARGE,
    CODEX_TRANSPORT_INVALID_RESPONSE,
    CODEX_TRANSPORT_CANCELLED
} codex_usage_transport_error_t;

typedef struct {
    uint64_t request_id;
    char request_epoch[CODEX_AUTH_EPOCH_CAPACITY];
    char response_epoch[CODEX_AUTH_EPOCH_CAPACITY];
    uint64_t completed_ms;
    codex_usage_transport_error_t transport_error;
    codex_usage_snapshot_t snapshot;
} codex_usage_service_result_t;
