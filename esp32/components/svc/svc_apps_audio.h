#pragma once
#include "tinyrt_manager.h"
/* 仅 owner 启动时初始化；播放回调只复制有界数据，不碰 I2S。 */
tinyrt_status_t svc_apps_audio_init(tinyrt_manager_audio_t *adapter);
int32_t svc_apps_audio_write(const void *pcm,uint32_t length);
int32_t svc_apps_audio_queue_free(void);
int32_t svc_apps_audio_tone(uint32_t hz,uint32_t ms);
