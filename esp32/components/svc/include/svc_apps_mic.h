#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* 系统图层真正刷新红点后才放行采样。锁屏/熄屏期间拒绝重新打开。 */
bool svc_apps_mic_requested(void);
void svc_apps_mic_indicator_visible(void);
void svc_apps_mic_screen_block(bool blocked);
void svc_apps_mic_force_close(void);
#ifdef __cplusplus
}
#endif
