#pragma once

#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BSP_SELFTEST_PASS = 0,
    BSP_SELFTEST_FAIL,
    BSP_SELFTEST_SKIP,
    BSP_SELFTEST_UNKNOWN,
} bsp_selftest_status_t;

typedef struct {
    const char *name;
    bsp_selftest_status_t status;
    const char *detail;
} bsp_selftest_result_t;

#define BSP_SELFTEST_MAX_RESULTS 32

size_t bsp_selftest_run(bsp_selftest_result_t *out, size_t max);
const char *bsp_selftest_status_str(bsp_selftest_status_t status);
int bsp_i2c_scan(void);

#if CONFIG_EEBADGE_HAS_TOUCH
int bsp_touch_monitor(int seconds);
#endif

#ifdef __cplusplus
}
#endif
