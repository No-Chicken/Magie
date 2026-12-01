#include "tinyrt_port_opus.h"
#include "esp_heap_caps.h"
#include "esp_opus_dec.h"
#include "esp_opus_enc.h"
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* 16 kHz、单声道、S16。Opus 包最长 120 ms。 */
enum { PCM_BYTES_PER_MS = 32, MAX_PCM_BYTES = 120 * PCM_BYTES_PER_MS };
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static void *encoder, *decoder;
static uint8_t *enc_pcm, *dec_pcm;
static int enc_pcm_bytes, enc_packet_bytes;
static uint32_t plc_bytes;

/* 2.6.2 的 Opus open 通过 AUD_Codec 的两个弱符号分配句柄和状态。
 * S31 PIE 的向量加载不能访问 RTC 堆。只在当前任务打开 Opus 的期间指定 PSRAM。 */
static _Thread_local bool opening_opus;
enum { OPUS_ALIGNMENT = 16, OPUS_MEMORY = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT };

void *media_lib_module_malloc(const char *module, size_t size)
{
    if (opening_opus && module && strcmp(module, "AUD_Codec") == 0)
        return heap_caps_aligned_alloc(OPUS_ALIGNMENT, size, OPUS_MEMORY);
    return malloc(size);
}

void *media_lib_module_calloc(const char *module, size_t count, size_t size)
{
    if (opening_opus && module && strcmp(module, "AUD_Codec") == 0)
        return heap_caps_aligned_calloc(OPUS_ALIGNMENT, count, size, OPUS_MEMORY);
    return calloc(count, size);
}

static int32_t codec_result(esp_audio_err_t error)
{
    if (error == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) return -4;
    if (error == ESP_AUDIO_ERR_MEM_LACK) return -2;
    return error == ESP_AUDIO_ERR_OK ? 0 : -1;
}

int32_t tinyrt_port_opus_enc_open(uint32_t frame_ms, uint32_t bitrate, uint32_t complexity)
{
    esp_opus_enc_config_t cfg = ESP_OPUS_ENC_CONFIG_DEFAULT();
    switch (frame_ms) {
    case 20: cfg.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_20_MS; break;
    case 40: cfg.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_40_MS; break;
    case 60: cfg.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS; break;
    default: return -1;
    }
    if (complexity > 10 || bitrate > INT_MAX) return -1;
    cfg.sample_rate = 16000;
    cfg.channel = 1;
    cfg.bitrate = bitrate ? (int)bitrate : ESP_OPUS_BITRATE_AUTO;
    cfg.complexity = (int)complexity;

    pthread_mutex_lock(&lock);
    int32_t rc = 1;
    if (!encoder) {
        opening_opus = true;
        rc = codec_result(esp_opus_enc_open(&cfg, sizeof(cfg), &encoder));
        opening_opus = false;
        if (!rc) rc = codec_result(esp_opus_enc_get_frame_size(encoder, &enc_pcm_bytes, &enc_packet_bytes));
        if (!rc && (enc_pcm_bytes != (int)frame_ms * PCM_BYTES_PER_MS || enc_packet_bytes <= 0)) rc = -2;
        if (!rc) {
            enc_pcm = heap_caps_aligned_alloc(OPUS_ALIGNMENT, enc_pcm_bytes, OPUS_MEMORY);
            if (!enc_pcm) rc = -2;
        }
        if (rc && encoder) {
            esp_opus_enc_close(encoder);
            encoder = NULL;
        }
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int32_t tinyrt_port_opus_encode(const void *pcm, uint32_t pcm_len, void *packet, uint32_t capacity)
{
    pthread_mutex_lock(&lock);
    int32_t rc = -1;
    if (encoder && pcm && packet && pcm_len == (uint32_t)enc_pcm_bytes) {
        rc = -4;
        if (capacity >= (uint32_t)enc_packet_bytes) {
            /* Wasm 的字节地址可以未对齐。传给编码器的 PCM 必须按 S16 对齐。 */
            memcpy(enc_pcm, pcm, pcm_len);
            esp_audio_enc_in_frame_t in = {.buffer = enc_pcm, .len = pcm_len};
            esp_audio_enc_out_frame_t out = {.buffer = packet, .len = (uint32_t)enc_packet_bytes};
            rc = codec_result(esp_opus_enc_process(encoder, &in, &out));
            if (!rc) rc = out.encoded_bytes && out.encoded_bytes <= out.len ? (int32_t)out.encoded_bytes : -1;
        }
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int32_t tinyrt_port_opus_enc_close(void)
{
    pthread_mutex_lock(&lock);
    if (encoder) esp_opus_enc_close(encoder);
    encoder = NULL;
    free(enc_pcm);
    enc_pcm = NULL;
    pthread_mutex_unlock(&lock);
    return 0;
}

int32_t tinyrt_port_opus_dec_open(void)
{
    esp_opus_dec_cfg_t cfg = ESP_OPUS_DEC_CONFIG_DEFAULT();
    cfg.sample_rate = 16000;
    cfg.channel = 1;
    /* 最短合法帧给出库的最低缓冲要求，实际输出长度由每个包确定。 */
    cfg.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_2_5_MS;
    pthread_mutex_lock(&lock);
    int32_t rc = 1;
    if (!decoder) {
        opening_opus = true;
        rc = codec_result(esp_opus_dec_open(&cfg, sizeof(cfg), &decoder));
        opening_opus = false;
        if (!rc) {
            dec_pcm = heap_caps_aligned_alloc(OPUS_ALIGNMENT, MAX_PCM_BYTES, OPUS_MEMORY);
            if (!dec_pcm) rc = -2;
        }
        if (rc && decoder) {
            esp_opus_dec_close(decoder);
            decoder = NULL;
        }
        plc_bytes = 60 * PCM_BYTES_PER_MS;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int32_t tinyrt_port_opus_decode(const void *packet, uint32_t packet_len, void *pcm, uint32_t capacity)
{
    if (!pcm || (capacity & 1) || (packet_len && !packet) || packet_len > INT_MAX) return -1;
    pthread_mutex_lock(&lock);
    int32_t rc = -1;
    if (decoder) {
        uint32_t limit = capacity < MAX_PCM_BYTES ? capacity : MAX_PCM_BYTES;
        rc = -4;
        if (limit && (packet_len || limit >= plc_bytes)) {
            /* 2.6.2 的 Opus 封装在 PLC 时也要求 buffer 非空。补偿沿用上一帧时长。 */
            uint8_t empty = 0;
            esp_audio_dec_in_raw_t raw = {
                .buffer = packet_len ? (uint8_t *)packet : &empty, .len = packet_len,
                .frame_recover = packet_len ? ESP_AUDIO_DEC_RECOVERY_NONE : ESP_AUDIO_DEC_RECOVERY_PLC,
            };
            esp_audio_dec_out_frame_t out = {.buffer = dec_pcm, .len = packet_len ? limit : plc_bytes};
            esp_audio_dec_info_t info = {0};
            rc = codec_result(esp_opus_dec_decode(decoder, &raw, &out, &info));
            if (!rc && (raw.consumed != packet_len || !out.decoded_size || out.decoded_size > out.len ||
                        (out.decoded_size & 1))) rc = -1;
            if (!rc) {
                memcpy(pcm, dec_pcm, out.decoded_size);
                plc_bytes = out.decoded_size;
                rc = (int32_t)out.decoded_size;
            }
        }
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

int32_t tinyrt_port_opus_dec_close(void)
{
    pthread_mutex_lock(&lock);
    if (decoder) esp_opus_dec_close(decoder);
    decoder = NULL;
    free(dec_pcm);
    dec_pcm = NULL;
    pthread_mutex_unlock(&lock);
    return 0;
}
