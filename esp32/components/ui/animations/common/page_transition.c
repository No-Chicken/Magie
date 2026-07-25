#include "page_transition.h"

#include <stddef.h>

#define UI_PAGE_TRANSITION_DURATION_MS 200U
#define UI_PAGE_TRANSITION_DISTANCE_PX 466

uint32_t ui_page_transition_duration_ms(void)
{
    return UI_PAGE_TRANSITION_DURATION_MS;
}

bool ui_page_transition_sample(ui_page_transition_direction_t direction,
                               uint32_t elapsed_ms,
                               ui_page_transition_sample_t *sample)
{
    if (sample == NULL ||
        (direction != UI_PAGE_TRANSITION_LEFT &&
         direction != UI_PAGE_TRANSITION_RIGHT)) {
        return false;
    }
    if (elapsed_ms > UI_PAGE_TRANSITION_DURATION_MS) {
        elapsed_ms = UI_PAGE_TRANSITION_DURATION_MS;
    }
    const int32_t distance =
        direction == UI_PAGE_TRANSITION_LEFT
            ? UI_PAGE_TRANSITION_DISTANCE_PX
            : -UI_PAGE_TRANSITION_DISTANCE_PX;
    const int32_t progressed =
        (int32_t)(((int64_t)distance * elapsed_ms) /
                  UI_PAGE_TRANSITION_DURATION_MS);
    sample->outgoing_x = -progressed;
    sample->incoming_x = distance - progressed;
    return true;
}
