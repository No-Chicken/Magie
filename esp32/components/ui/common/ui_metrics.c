#include "ui_metrics.h"

#define UI_METRICS_EDGE_DIVISOR 8

static int32_t positive_or_one(int32_t value)
{
    return value > 0 ? value : 1;
}

int32_t ui_metrics_width(void)
{
    return positive_or_one(
        lv_display_get_horizontal_resolution(NULL));
}

int32_t ui_metrics_height(void)
{
    return positive_or_one(
        lv_display_get_vertical_resolution(NULL));
}

int32_t ui_metrics_top_edge(void)
{
    return positive_or_one(ui_metrics_height() / UI_METRICS_EDGE_DIVISOR);
}

int32_t ui_metrics_bottom_edge(void)
{
    return positive_or_one(ui_metrics_height() / UI_METRICS_EDGE_DIVISOR);
}

int32_t ui_metrics_round_safe_size(void)
{
    const int32_t width = ui_metrics_width();
    const int32_t height = ui_metrics_height();
    const int32_t smaller = width < height ? width : height;
    return smaller > 2 ? smaller - 2 : smaller;
}
