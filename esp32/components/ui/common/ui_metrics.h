#pragma once

#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

int32_t ui_metrics_width(void);
int32_t ui_metrics_height(void);
int32_t ui_metrics_top_edge(void);
int32_t ui_metrics_bottom_edge(void);
int32_t ui_metrics_round_safe_size(void);

#ifdef __cplusplus
}
#endif
