#include "codex_usage_state.h"

#include <stddef.h>
#include <string.h>

static uint64_t saturating_add(uint64_t left, uint64_t right)
{
    return UINT64_MAX - left < right ? UINT64_MAX : left + right;
}

static bool epoch_equal(const char *left, const char *right)
{
    return left != NULL && right != NULL &&
           strnlen(left, CODEX_AUTH_EPOCH_CAPACITY) <
               CODEX_AUTH_EPOCH_CAPACITY &&
           strnlen(right, CODEX_AUTH_EPOCH_CAPACITY) <
               CODEX_AUTH_EPOCH_CAPACITY &&
           strcmp(left, right) == 0;
}

static void set_terminal_view(codex_usage_state_t *state, bool fresh)
{
    if (fresh) {
        state->view = CODEX_VIEW_READY_FRESH;
    } else {
        state->view = codex_usage_cache_has_data(&state->cache)
                          ? CODEX_VIEW_READY_STALE
                          : CODEX_VIEW_ERROR_NO_DATA;
    }
}

void codex_usage_state_init(codex_usage_state_t *state, uint64_t entered_ms)
{
    (void)entered_ms;
    if (state == NULL) {
        return;
    }
    memset(state, 0, sizeof(*state));
    codex_usage_cache_init(&state->cache);
    state->view = CODEX_VIEW_NO_DATA_LOADING;
    state->page = CODEX_USAGE_PAGE_A;
    state->next_request_id = 1U;
    state->refresh_requested = true;
}

bool codex_usage_state_request_refresh(codex_usage_state_t *state)
{
    if (state == NULL) {
        return false;
    }
    if (state->pending) {
        if (state->refresh_again) {
            return false;
        }
        state->refresh_again = true;
        return true;
    }
    if (state->refresh_requested) {
        return false;
    }
    state->refresh_requested = true;
    return true;
}

bool codex_usage_state_take_refresh(codex_usage_state_t *state,
                                    codex_usage_refresh_request_t *out)
{
    if (state == NULL || out == NULL || state->pending ||
        !state->refresh_requested || state->request_ids_exhausted ||
        state->next_request_id == 0U) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->request_id = state->next_request_id;
    memcpy(out->request_epoch, state->current_epoch,
           sizeof(out->request_epoch));
    if (state->next_request_id == UINT64_MAX) {
        state->request_ids_exhausted = true;
    } else {
        ++state->next_request_id;
    }
    state->pending = true;
    state->pending_request_id = out->request_id;
    memcpy(state->pending_request_epoch, out->request_epoch,
           sizeof(state->pending_request_epoch));
    state->refresh_requested = false;
    state->view = codex_usage_cache_has_data(&state->cache)
                      ? CODEX_VIEW_READY_REFRESHING
                      : CODEX_VIEW_NO_DATA_LOADING;
    return true;
}

bool codex_usage_state_tick(codex_usage_state_t *state, uint64_t now_ms)
{
    if (state == NULL || !state->has_refresh_due ||
        now_ms < state->refresh_due_ms) {
        return false;
    }
    state->has_refresh_due = false;
    return codex_usage_state_request_refresh(state);
}

codex_usage_apply_outcome_t codex_usage_state_apply(
    codex_usage_state_t *state,
    const codex_usage_service_result_t *result)
{
    if (state == NULL || result == NULL || !state->pending ||
        result->request_id != state->pending_request_id ||
        !epoch_equal(result->request_epoch, state->pending_request_epoch)) {
        return CODEX_USAGE_APPLY_DROPPED;
    }

    state->pending = false;
    state->pending_request_id = 0U;
    memset(state->pending_request_epoch, 0,
           sizeof(state->pending_request_epoch));
    state->refresh_due_ms = saturating_add(
        result->completed_ms, CODEX_USAGE_REFRESH_INTERVAL_MS);
    state->has_refresh_due = true;
    if (state->refresh_again) {
        state->refresh_again = false;
        state->refresh_requested = true;
    }

    if (result->transport_error != CODEX_TRANSPORT_NONE) {
        set_terminal_view(state, false);
        return codex_usage_cache_has_data(&state->cache)
                   ? CODEX_USAGE_APPLY_STALE
                   : CODEX_USAGE_APPLY_ERROR;
    }
    if (result->response_epoch[0] != '\0' &&
        !epoch_equal(result->response_epoch, state->current_epoch)) {
        codex_usage_cache_clear(&state->cache);
        memcpy(state->current_epoch, result->response_epoch,
               sizeof(state->current_epoch));
    }
    if (!epoch_equal(result->snapshot.auth_epoch,
                     result->response_epoch) ||
        !codex_usage_cache_replace(&state->cache, &result->snapshot)) {
        set_terminal_view(state, false);
        return codex_usage_cache_has_data(&state->cache)
                   ? CODEX_USAGE_APPLY_STALE
                   : CODEX_USAGE_APPLY_ERROR;
    }
    set_terminal_view(state, true);
    return CODEX_USAGE_APPLY_READY;
}

bool codex_usage_state_swipe(codex_usage_state_t *state,
                             codex_usage_swipe_t direction)
{
    if (state == NULL) {
        return false;
    }
    codex_usage_state_cancel_hold(state);
    if (direction == CODEX_USAGE_SWIPE_LEFT &&
        state->page == CODEX_USAGE_PAGE_A) {
        state->page = CODEX_USAGE_PAGE_B;
        return true;
    }
    if (direction == CODEX_USAGE_SWIPE_RIGHT &&
        state->page == CODEX_USAGE_PAGE_B) {
        state->page = CODEX_USAGE_PAGE_A;
        return true;
    }
    return false;
}

bool codex_usage_state_begin_hold(codex_usage_state_t *state,
                                  uint64_t now_ms)
{
    if (state == NULL || state->hold_active) {
        return false;
    }
    state->hold_active = true;
    state->hold_complete = false;
    state->hold_started_ms = now_ms;
    state->hold_elapsed_ms = 0U;
    return true;
}

bool codex_usage_state_update_hold(codex_usage_state_t *state,
                                   uint64_t now_ms)
{
    if (state == NULL || !state->hold_active) {
        return false;
    }
    const uint64_t elapsed =
        now_ms >= state->hold_started_ms
            ? now_ms - state->hold_started_ms
            : 0U;
    state->hold_elapsed_ms =
        elapsed < CODEX_USAGE_HOLD_DURATION_MS
            ? elapsed
            : CODEX_USAGE_HOLD_DURATION_MS;
    state->hold_complete = elapsed >= CODEX_USAGE_HOLD_DURATION_MS;
    return state->hold_complete;
}

bool codex_usage_state_release_hold(codex_usage_state_t *state)
{
    if (state == NULL || !state->hold_active) {
        return false;
    }
    const bool completed = state->hold_complete;
    codex_usage_state_cancel_hold(state);
    return completed;
}

void codex_usage_state_cancel_hold(codex_usage_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->hold_active = false;
    state->hold_complete = false;
    state->hold_started_ms = 0U;
    state->hold_elapsed_ms = 0U;
}

codex_usage_view_state_t codex_usage_state_view(
    const codex_usage_state_t *state)
{
    return state != NULL ? state->view : CODEX_VIEW_ERROR_NO_DATA;
}

codex_usage_page_t codex_usage_state_page(const codex_usage_state_t *state)
{
    return state != NULL ? state->page : CODEX_USAGE_PAGE_A;
}

const codex_usage_snapshot_t *codex_usage_state_snapshot(
    const codex_usage_state_t *state)
{
    return state != NULL ? codex_usage_cache_snapshot(&state->cache) : NULL;
}

bool codex_usage_state_request_pending(const codex_usage_state_t *state)
{
    return state != NULL && state->pending;
}

bool codex_usage_state_refresh_requested(const codex_usage_state_t *state)
{
    return state != NULL && state->refresh_requested;
}

uint8_t codex_usage_state_hold_percent(const codex_usage_state_t *state)
{
    if (state == NULL || !state->hold_active) {
        return 0U;
    }
    return state->hold_complete
               ? 100U
               : (uint8_t)((state->hold_elapsed_ms * 100U) /
                           CODEX_USAGE_HOLD_DURATION_MS);
}
