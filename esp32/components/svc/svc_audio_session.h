#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

/* 录音和播放任务共享 codec，最后一个使用者释放 I2S。 */
typedef enum { SVC_AUDIO_TX = 1, SVC_AUDIO_RX = 2 } svc_audio_user_t;
esp_err_t svc_audio_acquire(svc_audio_user_t user);
esp_err_t svc_audio_release(svc_audio_user_t user);
esp_err_t svc_audio_write(const void *pcm, size_t bytes);
bool svc_audio_playback(void);
