#pragma once
#include "svc_apps_mic.h"
#include "sdkconfig.h"
#include <stddef.h>

int32_t svc_apps_mic_open(uint32_t rate, uint32_t flags);
void svc_apps_mic_guest_allowed(bool allowed);
int32_t svc_apps_mic_read(void *dst, uint32_t length);
int32_t svc_apps_mic_features(void *dst, uint32_t length);
int32_t svc_apps_mic_gain(int32_t db);
int32_t svc_apps_mic_close(void);
bool svc_apps_mic_take_level(int32_t out[3]);

#if CONFIG_EEBADGE_EEDB
/* PCM16 ×160、ABI 帧 32 B、增益 u16、输入 flags u16、录音序号 u32。 */
int32_t svc_apps_mic_record_start(uint32_t blocks, int gain, bool features);
int32_t svc_apps_mic_record_read(void *dst, size_t capacity, uint32_t *lost, bool *done);
void svc_apps_mic_record_close(void);
#endif
