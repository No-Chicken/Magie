/* 仅供 BSP 诊断读取实际格式；访问必须遵循音频调用方的生命周期。 */
#pragma once
#include <stdint.h>
extern uint32_t bsp_audio_sample_rate;
extern uint8_t bsp_audio_bits,bsp_audio_channels;
#include "boards/board_select.h"
#if BOARD_HAS_CODEC_ES8311
#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
extern i2s_chan_handle_t bsp_audio_tx_chan,bsp_audio_rx_chan;
extern const audio_codec_if_t *bsp_audio_codec_if;
extern const audio_codec_ctrl_if_t *bsp_audio_ctrl_if;
extern const audio_codec_data_if_t *bsp_audio_data_if;
extern esp_codec_dev_handle_t bsp_audio_dev;
#endif
