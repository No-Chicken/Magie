/* Temporary CPU strips for standalone production drawing tests. */
#include <stdlib.h>
#include "app_frame.h"
void *app_frame_scratch_alloc_rows(uint32_t stride,uint32_t *rows)
{*rows=16;return malloc((size_t)stride*16);}
void app_frame_scratch_free(void *pixels){free(pixels);}
