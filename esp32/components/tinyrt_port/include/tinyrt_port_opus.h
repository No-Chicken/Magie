#pragma once
#include <stdint.h>

int32_t tinyrt_port_opus_enc_open(uint32_t frame_ms, uint32_t bitrate, uint32_t complexity);
int32_t tinyrt_port_opus_encode(const void *pcm, uint32_t pcm_len, void *packet, uint32_t capacity);
int32_t tinyrt_port_opus_enc_close(void);
int32_t tinyrt_port_opus_dec_open(void);
int32_t tinyrt_port_opus_decode(const void *packet, uint32_t packet_len, void *pcm, uint32_t capacity);
int32_t tinyrt_port_opus_dec_close(void);
