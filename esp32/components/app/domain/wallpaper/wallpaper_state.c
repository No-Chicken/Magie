#include "wallpaper_state.h"

#include <stddef.h>

static bool page_supports_hold(wallpaper_page_t page)
{
    return page == WALLPAPER_PAGE_GALLERY ||
           page == WALLPAPER_PAGE_FULLSCREEN;
}

void wallpaper_state_init(wallpaper_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->page = WALLPAPER_PAGE_APP_HOME;
    state->selected_index = WALLPAPER_NO_SELECTION;
    state->hold_active = false;
    state->hold_ready = false;
    state->hold_elapsed_ms = 0U;
}

bool wallpaper_state_open_app(wallpaper_state_t *state)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_APP_HOME) {
        return false;
    }
    state->page = WALLPAPER_PAGE_GALLERY;
    return true;
}

bool wallpaper_state_back_home(wallpaper_state_t *state)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_GALLERY) {
        return false;
    }
    state->page = WALLPAPER_PAGE_APP_HOME;
    state->selected_index = WALLPAPER_NO_SELECTION;
    wallpaper_state_cancel_hold(state);
    return true;
}

bool wallpaper_state_select(wallpaper_state_t *state, size_t index,
                            size_t item_count)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_GALLERY ||
        index >= item_count) {
        return false;
    }
    state->selected_index = index;
    state->page = WALLPAPER_PAGE_FULLSCREEN;
    wallpaper_state_cancel_hold(state);
    return true;
}

bool wallpaper_state_begin_hold(wallpaper_state_t *state)
{
    if (state == NULL || !page_supports_hold(state->page) ||
        state->hold_active) {
        return false;
    }
    state->hold_active = true;
    state->hold_ready = false;
    state->hold_elapsed_ms = 0U;
    return true;
}

bool wallpaper_state_update_hold(wallpaper_state_t *state,
                                 uint32_t elapsed_ms)
{
    if (state == NULL || !page_supports_hold(state->page) ||
        !state->hold_active) {
        return false;
    }
    state->hold_elapsed_ms =
        elapsed_ms < WALLPAPER_HOLD_DURATION_MS
            ? elapsed_ms
            : WALLPAPER_HOLD_DURATION_MS;
    state->hold_ready = elapsed_ms >= WALLPAPER_HOLD_DURATION_MS;
    return true;
}

bool wallpaper_state_release_hold(wallpaper_state_t *state)
{
    if (state == NULL || !state->hold_active) {
        return false;
    }
    const bool ready = state->hold_ready;
    const wallpaper_page_t page = state->page;
    wallpaper_state_cancel_hold(state);
    if (!ready) {
        return true;
    }
    if (page == WALLPAPER_PAGE_FULLSCREEN) {
        state->page = WALLPAPER_PAGE_GALLERY;
    } else {
        state->page = WALLPAPER_PAGE_APP_HOME;
        state->selected_index = WALLPAPER_NO_SELECTION;
    }
    return true;
}

void wallpaper_state_cancel_hold(wallpaper_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->hold_active = false;
    state->hold_ready = false;
    state->hold_elapsed_ms = 0U;
}

uint8_t wallpaper_state_hold_percent(const wallpaper_state_t *state)
{
    if (state == NULL || !state->hold_active) {
        return 0U;
    }
    return state->hold_elapsed_ms >= WALLPAPER_HOLD_DURATION_MS
               ? 100U
               : (uint8_t)((state->hold_elapsed_ms * 100U) /
                           WALLPAPER_HOLD_DURATION_MS);
}
