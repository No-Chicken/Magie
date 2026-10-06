/*
 * 音频：ES8311 codec（I2C 控制 + I2S 数据）、NS4150B 功放、板上的模拟麦克风。
 *
 * 收发共用一个 I2S 控制器的 BCLK/WS，也就是全双工，所以两个方向不能各用一个采样率
 * —— 换格式要整个重新 init。功放是单独一个使能脚，与 codec 的生命周期无关：它才是
 * 真正耗电、真正出底噪的那部分。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 拉起 codec 和到它的 I2S 链路，收发都开。
 *
 * 播放和录音共用同一套格式和同一个 I2S 控制器（硬件上 BCLK/WS 是共享的），所以两个
 * 方向不能各用一个采样率 —— 要换格式得整个重新 init。
 *
 * 功放保持静音；播放前要先调 bsp_audio_enable(true)。功放一开着就耗电，所以不隐式
 * 打开它。录音不需要功放，也不该开着 —— 喇叭和麦克风离得近，开着就是给自己加回环。
 *
 * @param sample_rate_hz  比如 16000 或 44100
 * @param bits_per_sample 16 或 32
 * @param channels        1 或 2
 */
esp_err_t bsp_audio_init(uint32_t sample_rate_hz, uint8_t bits_per_sample, uint8_t channels);

/** @brief 释放 codec 与 I2S DMA；只能在所有读写结束后由音频持有者调用。
 * 幂等；后续 bsp_audio_init() 可重新打开设备。 */
esp_err_t bsp_audio_deinit(void);

/** @brief 打开或关闭功放。 */
esp_err_t bsp_audio_enable(bool enable);

/**
 * @brief 写 PCM 帧，阻塞直到入队。
 * @param data  交织排列的采样，格式同传给 bsp_audio_init() 的那套
 * @param len   @p data 的字节数
 */
esp_err_t bsp_audio_write(const void *data, size_t len);

/**
 * @brief 从麦克风读 PCM 帧，阻塞直到读满。
 *
 * 格式同传给 bsp_audio_init() 的那套。因为要读满才返回，阻塞时长约等于 @p len 对应的
 * 时长，所以录音循环不需要自己再 delay —— 这个调用本身就是节拍。
 *
 * 开录初期存在 ADC 建立瞬态，可能达到满量程；信号分析应丢弃建立期采样。
 * 要据此判断电平的调用方自己丢掉开头几块。
 *
 * @param data  接收缓冲
 * @param len   要读的字节数
 */
esp_err_t bsp_audio_read(void *data, size_t len);

/** @brief 设置输出音量，0..100。 */
esp_err_t bsp_audio_set_volume(int volume_percent);

/**
 * @brief 设置麦克风前置增益，0..42 dB。
 *
 * ES8311 的 PGA 只有 0/6/12/.../42 这八档，中间值会落到下面最近的一档。板上是驻极体
 * MIC，安静环境下的人声一般要 24 dB 以上才有可用的电平。
 */
esp_err_t bsp_audio_set_mic_gain(int gain_db);

/* ---------------------------------------------------------------------------
 * 诊断。只有 bsp_audio.c 顶部的 BSP_AUDIO_DIAGNOSTICS 为 1 时才存在（默认是）；
 * 关掉之后调用它们是链接错误，那正是想要的效果 —— 比运行时静默返回不支持更早暴露。
 *
 * 诊断需要人工听音或外部声音输入，不由默认启动流程调用。
 * ------------------------------------------------------------------------- */
#include "sdkconfig.h"
#if CONFIG_EEBADGE_HARDWARE_DIAGNOSTICS
#define BSP_AUDIO_DIAGNOSTICS 1
#else
#define BSP_AUDIO_DIAGNOSTICS 0
#endif

#if BSP_AUDIO_DIAGNOSTICS

/**
 * @brief 放一段正弦音，用来验证喇叭那条链路。
 *
 * 自己 init 音频（幂等）、开功放、放完再关掉功放。
 *
 * 这是验证 I2S 四根线接对了的最直接手段：BCLK/WS/DOUT 里任意一根错了都不会出声。
 *
 * @param freq_hz 音调频率，比如 1000
 * @param ms      持续多少毫秒
 * @return ESP_OK 表示样本都送出去了（不代表真的听见了）。
 */
esp_err_t bsp_audio_tone(int freq_hz, int ms);

/**
 * @brief 录一段麦克风，把每 100 ms 的电平按 INFO 打出来。
 *
 * 功放全程关着 —— 喇叭和麦克风在这块板子上离得很近，开着功放录音只会录到自己。
 * 阻塞 @p seconds 秒，期间需要有人对着板子说话或者打个响指。
 *
 * @param seconds 录多久
 * @return 峰值幅度（0..32767），总线/驱动挂了返回 -1。
 */
int bsp_audio_mic_monitor(int seconds);

/**
 * @brief 一边放音一边录音，比对电平，判断收发两条链路是否同时通。
 *
 * 这是音频里唯一一件机器能自己下结论的事：开着功放放一段音，同时录，如果录到的电平明显
 * 高于静音时的底噪，就说明播放链路（I2S TX + codec DAC + 功放 + 喇叭）和录音链路
 * （MIC + codec ADC + I2S RX）都是通的 —— 声音是真的经过空气走了一趟。
 *
 * 注意它靠的是声学耦合，所以捂住喇叭、或者板子装进壳里之后，结论会偏保守。
 *
 * @return ESP_OK 双向都通；ESP_ERR_NOT_FOUND 放音时和静音时的电平没差别（大概率是
 *         播放侧不通，因为录音侧至少收到了底噪）；ESP_FAIL 是驱动层就失败了。
 */
esp_err_t bsp_audio_loopback_test(void);

#endif /* BSP_AUDIO_DIAGNOSTICS */

#ifdef __cplusplus
}
#endif
