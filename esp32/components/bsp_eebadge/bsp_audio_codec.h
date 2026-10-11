/* 仅供 BSP 诊断读取实际格式；访问必须遵循音频调用方的生命周期。 */
#pragma once
#include <stdint.h>
extern uint32_t s_sample_rate;
extern uint8_t s_bits,s_channels;
#include "boards/board_select.h"
#if BOARD_HAS_CODEC_ES8311
#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
extern i2s_chan_handle_t s_tx_chan,s_rx_chan;
extern const audio_codec_if_t *s_codec_if;
extern const audio_codec_ctrl_if_t *s_ctrl_if;
extern const audio_codec_data_if_t *s_data_if;
extern esp_codec_dev_handle_t s_dev;
#endif
