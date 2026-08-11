#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    UI_PAGE_TRANSITION_LEFT = 0,
    UI_PAGE_TRANSITION_RIGHT,
} ui_page_transition_direction_t;

typedef struct {
    int32_t outgoing_x;
    int32_t incoming_x;
} ui_page_transition_sample_t;

uint32_t ui_page_transition_duration_ms(void);
bool ui_page_transition_sample(ui_page_transition_direction_t direction,
                               uint32_t elapsed_ms,
                               ui_page_transition_sample_t *sample);
