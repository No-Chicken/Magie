#pragma once
#include "sdkconfig.h"
#if CONFIG_MAGIE_EEDB
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* EEDB 录音记录由 160 个 PCM16 样本、32 字节特征帧、增益、标志和序号组成。 */
int32_t svc_apps_mic_record_start(uint32_t blocks, int gain, bool features);
int32_t svc_apps_mic_record_read(void *dst, size_t capacity, uint32_t *lost, bool *done);
void svc_apps_mic_record_close(void);
#endif
