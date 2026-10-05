#pragma once
#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
esp_err_t bsp_audio_init(uint32_t,uint8_t,uint8_t);
esp_err_t bsp_audio_deinit(void);
esp_err_t bsp_audio_set_volume(int);
esp_err_t bsp_audio_enable(bool);
esp_err_t bsp_audio_write(const void *,size_t);
