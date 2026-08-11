#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "codex_usage_cache.h"

#define CODEX_USAGE_REFRESH_INTERVAL_MS UINT64_C(60000)
#define CODEX_USAGE_HOLD_DURATION_MS UINT64_C(2000)

typedef enum {
    CODEX_VIEW_NO_DATA_LOADING = 0,
    CODEX_VIEW_READY_FRESH,
    CODEX_VIEW_READY_REFRESHING,
    CODEX_VIEW_READY_STALE,
    CODEX_VIEW_ERROR_NO_DATA
} codex_usage_view_state_t;

typedef enum {
    CODEX_USAGE_PAGE_A = 0,
    CODEX_USAGE_PAGE_B
} codex_usage_page_t;

typedef enum {
    CODEX_USAGE_SWIPE_LEFT = 0,
    CODEX_USAGE_SWIPE_RIGHT
} codex_usage_swipe_t;

typedef enum {
    CODEX_USAGE_APPLY_DROPPED = 0,
    CODEX_USAGE_APPLY_READY,
    CODEX_USAGE_APPLY_STALE,
    CODEX_USAGE_APPLY_ERROR
} codex_usage_apply_outcome_t;

typedef struct {
    uint64_t request_id;
    char request_epoch[CODEX_AUTH_EPOCH_CAPACITY];
} codex_usage_refresh_request_t;

typedef struct {
    codex_usage_cache_t cache;
    codex_usage_view_state_t view;
    codex_usage_page_t page;
    char current_epoch[CODEX_AUTH_EPOCH_CAPACITY];
    uint64_t next_request_id;
    uint64_t pending_request_id;
    char pending_request_epoch[CODEX_AUTH_EPOCH_CAPACITY];
    uint64_t refresh_due_ms;
    uint64_t hold_started_ms;
    uint64_t hold_elapsed_ms;
    bool pending;
    bool refresh_requested;
    bool refresh_again;
    bool has_refresh_due;
    bool request_ids_exhausted;
    bool hold_active;
    bool hold_complete;
} codex_usage_state_t;

void codex_usage_state_init(codex_usage_state_t *state, uint64_t entered_ms);
bool codex_usage_state_request_refresh(codex_usage_state_t *state);
bool codex_usage_state_take_refresh(codex_usage_state_t *state,
                                    codex_usage_refresh_request_t *out);
bool codex_usage_state_tick(codex_usage_state_t *state, uint64_t now_ms);
codex_usage_apply_outcome_t codex_usage_state_apply(
    codex_usage_state_t *state,
    const codex_usage_service_result_t *result);
bool codex_usage_state_swipe(codex_usage_state_t *state,
                             codex_usage_swipe_t direction);
bool codex_usage_state_begin_hold(codex_usage_state_t *state,
                                  uint64_t now_ms);
bool codex_usage_state_update_hold(codex_usage_state_t *state,
                                   uint64_t now_ms);
bool codex_usage_state_release_hold(codex_usage_state_t *state);
void codex_usage_state_cancel_hold(codex_usage_state_t *state);
codex_usage_view_state_t codex_usage_state_view(
    const codex_usage_state_t *state);
codex_usage_page_t codex_usage_state_page(const codex_usage_state_t *state);
const codex_usage_snapshot_t *codex_usage_state_snapshot(
    const codex_usage_state_t *state);
bool codex_usage_state_request_pending(const codex_usage_state_t *state);
bool codex_usage_state_refresh_requested(const codex_usage_state_t *state);
uint8_t codex_usage_state_hold_percent(const codex_usage_state_t *state);
