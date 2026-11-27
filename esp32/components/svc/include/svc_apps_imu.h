#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Called by the TinyRT owner task, except rate/shake which cross task boundaries. */
int32_t svc_apps_imu_config(uint32_t rate, uint32_t mask);
int32_t svc_apps_imu_read(int32_t dst[7]);
void svc_apps_imu_reset(void);
uint32_t svc_apps_imu_rate(void);
uint32_t svc_apps_imu_mask(void);
void svc_apps_imu_shake(void);
int32_t svc_apps_imu_gesture(const int32_t sample[7]);
#ifdef __cplusplus
}
#endif
