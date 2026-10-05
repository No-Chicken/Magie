/*
 * BSP 的音频部分：ES8311 codec 走 I2S，后面接 NS4150B 功放。
 *
 * 输入输出都做：喇叭走 BOARD_I2S_DOUT，板上的麦克风经 codec 的 ADC 走 BOARD_I2S_DIN。
 * 两个方向共用一个 I2S 控制器的 BCLK/WS，也就是 IDF 说的 full-duplex，所以 TX 和 RX
 * 通道必须在同一次 i2s_new_channel() 里一起建、并且用完全相同的 i2s_std_config_t 去
 * init —— 驱动是拿 memcmp 比两边的配置来判断"这两个通道能不能凑成全双工"的
 * （esp_driver_i2s/i2s_std.c 的 s_i2s_channel_try_to_constitude_std_duplex）。所以下面
 * 那个 std_cfg 是构造一次、两个方向各 init 一遍，而不是分别写两份看起来一样的配置。
 *
 * 功放的使能脚由这里自己驱动，而不是交给 codec 驱动（它本来能自己管一个 `pa_pin`）。
 * 交给它的话，功放的状态就会被绑在 codec 自己的 open/close 生命周期上，而
 * bsp_audio_enable() 的意义恰恰是让调用方能单独切掉功放 —— 那才是真正耗电、真正会
 * 出底噪的部分 —— 而不必把 codec 一起拆掉。
 */
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "sdkconfig.h"

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "bsp_audio.h"
#include "bsp_private.h"
#include "boards/board_select.h"

#if BOARD_HAS_CODEC_ES8311
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#endif

static const char *TAG = "bsp_audio";

#if BOARD_HAS_CODEC_ES8311

static i2s_chan_handle_t       s_tx_chan  = NULL;
static i2s_chan_handle_t       s_rx_chan  = NULL;
static const audio_codec_if_t *s_codec_if = NULL;
static const audio_codec_ctrl_if_t *s_ctrl_if = NULL;
static const audio_codec_data_if_t *s_data_if = NULL;
static esp_codec_dev_handle_t  s_dev      = NULL;

/* 记下 init 时实际用的格式。下面那几个诊断函数要自己合成、自己解析 PCM，必须按真实格式
   来 —— 不能假设自己就是第一个 init 的人（bsp_audio_init() 是幂等的，格式可能是别人定
   的）。 */
static uint32_t s_sample_rate = 0;
static uint8_t  s_bits        = 0;
static uint8_t  s_channels    = 0;

/* Settings may adjust volume while the audio worker closes/reopens the device. */
static portMUX_TYPE s_audio_guard_mux=portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t s_audio_guard_storage;
static SemaphoreHandle_t s_audio_guard;
static esp_err_t audio_guard_take(void)
{
    portENTER_CRITICAL(&s_audio_guard_mux);
    if(!s_audio_guard)s_audio_guard=xSemaphoreCreateRecursiveMutexStatic(&s_audio_guard_storage);
    SemaphoreHandle_t guard=s_audio_guard;
    portEXIT_CRITICAL(&s_audio_guard_mux);
    if(!guard)return ESP_ERR_NO_MEM;
    return xSemaphoreTakeRecursive(guard,portMAX_DELAY)==pdTRUE?ESP_OK:ESP_ERR_INVALID_STATE;
}
static void audio_guard_give(void) { xSemaphoreGiveRecursive(s_audio_guard); }

static esp_err_t pa_gpio_init(void)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << BOARD_AUDIO_PA_CTRL,
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "pa gpio config failed");
    /* NS4150B 的 CTRL 是高有效；上电先让它关着。 */
    return gpio_set_level(BOARD_AUDIO_PA_CTRL, 0);
}

static esp_err_t i2s_duplex_init(uint32_t sample_rate_hz, uint8_t bits, uint8_t channels)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(BOARD_I2S_NUM, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;   /* 欠载时送静音，而不是把上一个缓冲重放一遍 */
    /* 两个方向一次建出来：这就是驱动认定"这个控制器是全双工"的依据，于是 BCLK/WS 由
       两边共享（i2s_ll_share_bck_ws），而不是各自去抢同一对引脚。 */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx_chan, &s_rx_chan),
                        TAG, "i2s_new_channel failed");

    /* 两个方向必须用同一份配置，包括 gpio_cfg 里对方向不生效的那个引脚：驱动是 memcmp
       整个 i2s_std_config_t 的，差一个字节就退化成两个半双工通道，而半双工下两个通道
       会各自去驱动 BCLK/WS，那是引脚冲突。 */
    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate_hz),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
                        (i2s_data_bit_width_t)bits,
                        channels == 1 ? I2S_SLOT_MODE_MONO : I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_I2S_MCLK,
            .bclk = BOARD_I2S_BCLK,
            .ws   = BOARD_I2S_WS,
            .dout = BOARD_I2S_DOUT,
            .din  = BOARD_I2S_DIN,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    std_cfg.clk_cfg.mclk_multiple = BOARD_I2S_MCLK_MULTIPLE;

    /* 故意不在这里 enable：esp_codec_dev 的 I2S 数据接口会在 open/close 时自己
       enable / disable 这两个通道，而 enable 两次是错误。 */
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx_chan, &std_cfg), TAG, "i2s tx init failed");
    /* 后 init 的那个通道会被驱动改成 slave 角色（full_duplex_slave），这是全双工共享时钟
       的正常结果，不是配置错了 —— 时钟仍然由 ESP32 出，只是由 TX 那条路负责。 */
    return i2s_channel_init_std_mode(s_rx_chan, &std_cfg);
}

static esp_err_t audio_init(uint32_t sample_rate_hz, uint8_t bits_per_sample, uint8_t channels)
{
    ESP_RETURN_ON_FALSE(bits_per_sample == 16 || bits_per_sample == 32,
                        ESP_ERR_INVALID_ARG, TAG, "bits_per_sample must be 16 or 32");
    ESP_RETURN_ON_FALSE(channels == 1 || channels == 2,
                        ESP_ERR_INVALID_ARG, TAG, "channels must be 1 or 2");
    if (s_dev) {
        return ESP_OK;
    }
    esp_err_t ret=ESP_OK;
    if(s_tx_chan || s_rx_chan || s_codec_if || s_ctrl_if || s_data_if) {
        ret=bsp_audio_deinit();
        if(ret!=ESP_OK)return ret;
    }
    ESP_GOTO_ON_ERROR(bsp_priv_i2c_init(), failed, TAG, "i2c init failed");
    ESP_GOTO_ON_ERROR(pa_gpio_init(), failed, TAG, "pa init failed");
    ESP_GOTO_ON_ERROR(i2s_duplex_init(sample_rate_hz, bits_per_sample, channels),
                        failed, TAG, "i2s init failed");

    /* 这一层要的是 8 位形式的地址：它在交给 I2C master 驱动之前会自己右移一位。 */
    audio_codec_i2c_cfg_t i2c_cfg = {
        .port           = BOARD_I2C_NUM,
        .addr           = BOARD_I2C_ADDR_CODEC << 1,
        .bus_handle     = bsp_priv_i2c_bus(),
        .clock_speed_hz = BOARD_I2C_CLK_SPEED_HZ,
    };
    s_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    ESP_GOTO_ON_FALSE(s_ctrl_if, ESP_FAIL, failed, TAG, "codec i2c ctrl failed");

    es8311_codec_cfg_t es_cfg = {
        .ctrl_if     = s_ctrl_if,
        .gpio_if     = NULL,      /* 功放归我们自己管，见文件顶部注释 */
        .codec_mode  = ESP_CODEC_DEV_WORK_MODE_BOTH,   /* DAC 出喇叭 + ADC 收麦克风 */
        .pa_pin      = -1,
        .master_mode = false,     /* BCLK/WS 由 ESP32 驱动 */
        .use_mclk    = true,      /* MCLK 是接了的（BOARD_I2S_MCLK） */
        .digital_mic = false,     /* 板上是模拟 MIC，进 codec 自己的 ADC */
        /* 必须置 true。默认（false）会往 REG44 写 0x58，把 DAC 的输出接回 ADC 的右声道
           当内部参考信号 —— 那是给 codec 自测用的，留着的话录音里会混进正在播的声音，
           在既放又录的场合直接变成回环啸叫。true 写 0x08，只保留麦克风那一路。 */
        .no_dac_ref  = true,
        .mclk_div    = BOARD_I2S_MCLK_MULTIPLE,
    };
    s_codec_if = es8311_codec_new(&es_cfg);
    ESP_GOTO_ON_FALSE(s_codec_if, ESP_FAIL, failed, TAG, "es8311 not responding at 0x%02X",
                        BOARD_I2C_ADDR_CODEC);

    audio_codec_i2s_cfg_t i2s_cfg = {
        .port      = BOARD_I2S_NUM,
        .rx_handle = s_rx_chan,
        .tx_handle = s_tx_chan,
    };
    s_data_if = audio_codec_new_i2s_data(&i2s_cfg);
    ESP_GOTO_ON_FALSE(s_data_if, ESP_FAIL, failed, TAG, "codec i2s data failed");

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT,
        .codec_if = s_codec_if,
        .data_if  = s_data_if,
    };
    s_dev = esp_codec_dev_new(&dev_cfg);
    ESP_GOTO_ON_FALSE(s_dev, ESP_FAIL, failed, TAG, "codec dev new failed");

    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = bits_per_sample,
        .channel         = channels,
        .channel_mask    = 0,
        .sample_rate     = sample_rate_hz,
        .mclk_multiple   = BOARD_I2S_MCLK_MULTIPLE,
    };
    int rc = esp_codec_dev_open(s_dev, &fs);
    ESP_GOTO_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, failed, TAG, "codec open failed (%d)", rc);

    s_sample_rate = sample_rate_hz;
    s_bits        = bits_per_sample;
    s_channels    = channels;

    ESP_LOGI(TAG, "ES8311 ready (%" PRIu32 " Hz, %u bit, %u ch), duplex, amplifier off",
             sample_rate_hz, bits_per_sample, channels);
    return ESP_OK;
failed:
    (void)bsp_audio_deinit();
    return ret;
}

static esp_err_t audio_deinit(void)
{
    esp_err_t result=ESP_OK;
    if(s_dev || s_tx_chan || s_rx_chan)(void)gpio_set_level(BOARD_AUDIO_PA_CTRL,0);
    if(s_dev) { esp_codec_dev_delete(s_dev);s_dev=NULL; }
    if(s_codec_if) { audio_codec_delete_codec_if(s_codec_if);s_codec_if=NULL; }
    if(s_data_if) { audio_codec_delete_data_if(s_data_if);s_data_if=NULL; }
    if(s_ctrl_if) { audio_codec_delete_ctrl_if(s_ctrl_if);s_ctrl_if=NULL; }
    i2s_chan_handle_t *channels[]={&s_rx_chan,&s_tx_chan};
    for(unsigned i=0;i<2;i++)if(*channels[i]) {
        (void)i2s_channel_disable(*channels[i]);
        esp_err_t e=i2s_del_channel(*channels[i]);
        if(e==ESP_OK)*channels[i]=NULL;
        else result=e;
    }
    s_sample_rate=0;s_bits=0;s_channels=0;
    return result;
}

static esp_err_t audio_enable(bool enable)
{
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    return gpio_set_level(BOARD_AUDIO_PA_CTRL, enable ? 1 : 0);
}

static esp_err_t audio_write(const void *data, size_t len)
{
    ESP_RETURN_ON_FALSE(data, ESP_ERR_INVALID_ARG, TAG, "null data");
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    if (len == 0) {
        return ESP_OK;
    }
    /* esp_codec_dev_write() 收的是非 const 指针，但它并不改这块缓冲；在这里把 const
       抹掉，好让 BSP 自己的 API 保持诚实。 */
    int rc = esp_codec_dev_write(s_dev, (void *)data, (int)len);
    ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "write failed (%d)", rc);
    return ESP_OK;
}

static esp_err_t audio_read(void *data, size_t len)
{
    ESP_RETURN_ON_FALSE(data, ESP_ERR_INVALID_ARG, TAG, "null data");
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    if (len == 0) {
        return ESP_OK;
    }
    /* 底层是 i2s_channel_read()，它要么把 len 字节填满要么超时，所以这里的阻塞时长约等于
       len 对应的播放时长。调用方拿这个当节拍用就行，不用自己 delay。 */
    int rc = esp_codec_dev_read(s_dev, data, (int)len);
    ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "read failed (%d)", rc);
    return ESP_OK;
}

static esp_err_t audio_set_volume(int volume_percent)
{
    ESP_RETURN_ON_FALSE(volume_percent >= 0 && volume_percent <= 100,
                        ESP_ERR_INVALID_ARG, TAG, "volume out of 0..100");
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    /* 0 是明确静音；先关 DAC 输出，避免只靠音量衰减留下声音。 */
    if (volume_percent == 0) {
        int mute_rc = esp_codec_dev_set_out_mute(s_dev, true);
        ESP_RETURN_ON_FALSE(mute_rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG,
                            "mute failed (%d)", mute_rc);
    }
    int rc = esp_codec_dev_set_out_vol(s_dev, volume_percent);
    ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "set volume failed (%d)", rc);
    if (volume_percent > 0) {
        rc = esp_codec_dev_set_out_mute(s_dev, false);
        ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG,
                            "unmute failed (%d)", rc);
    }
    return ESP_OK;
}

static esp_err_t audio_set_mic_gain(int gain_db)
{
    /* ES8311 的 MIC PGA 只有 0/6/12/.../42 dB 这八档，驱动按区间落档，所以传中间值会被
       向下取到最近一档。这里只拦掉真正越界的值。 */
    ESP_RETURN_ON_FALSE(gain_db >= 0 && gain_db <= 42,
                        ESP_ERR_INVALID_ARG, TAG, "mic gain out of 0..42 dB");
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    int rc = esp_codec_dev_set_in_gain(s_dev, (float)gain_db);
    ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "set mic gain failed (%d)", rc);
    return ESP_OK;
}

/* Recursive ownership also covers internal calls and manual diagnostic reads/writes. */
#define AUDIO_GUARDED_CALL(expr) do { \
    esp_err_t lock_result=audio_guard_take(); \
    if(lock_result!=ESP_OK)return lock_result; \
    esp_err_t result=(expr);audio_guard_give();return result; \
} while(0)
esp_err_t bsp_audio_init(uint32_t rate,uint8_t bits,uint8_t channels) { AUDIO_GUARDED_CALL(audio_init(rate,bits,channels)); }
esp_err_t bsp_audio_deinit(void) { AUDIO_GUARDED_CALL(audio_deinit()); }
esp_err_t bsp_audio_enable(bool enable) { AUDIO_GUARDED_CALL(audio_enable(enable)); }
esp_err_t bsp_audio_write(const void *data,size_t len) { AUDIO_GUARDED_CALL(audio_write(data,len)); }
esp_err_t bsp_audio_read(void *data,size_t len) { AUDIO_GUARDED_CALL(audio_read(data,len)); }
esp_err_t bsp_audio_set_volume(int volume) { AUDIO_GUARDED_CALL(audio_set_volume(volume)); }
esp_err_t bsp_audio_set_mic_gain(int gain) { AUDIO_GUARDED_CALL(audio_set_mic_gain(gain)); }
#undef AUDIO_GUARDED_CALL

/* 手动音频诊断：放音、录音和回环。BSP_AUDIO_DIAGNOSTICS 控制编译，
 * 默认启动流程不调用这些接口；诊断需要外部声音或人工听音确认。
 */
#if BSP_AUDIO_DIAGNOSTICS

/* 上电测试用的格式。16 bit 单声道 16 kHz：下面几个函数要自己合成和解析 PCM，定死一种
   格式就不必为每种位宽各写一遍解析。16 kHz 对语音够用，也让每个缓冲的字节数很小。 */
#define DIAG_RATE_HZ        (16000)
#define DIAG_BITS           (16)
#define DIAG_CHANNELS       (1)

/* 一块诊断缓冲对应多少毫秒。100 ms 在"日志刷得不算快"和"电平表跟得上说话"之间。 */
#define DIAG_CHUNK_MS       (100)
#define DIAG_CHUNK_SAMPLES  (DIAG_RATE_HZ * DIAG_CHUNK_MS / 1000)

/* 正弦幅度取满量程的一半。留 6 dB 余量：满幅方波式的削顶会让"引脚接错"和"数字过载"
   听起来一样难听，那就分不清了。 */
#define DIAG_TONE_AMPLITUDE (12000)

/* 诊断放音时的音量与麦克风增益。24 dB 是驻极体 MIC 在安静房间里录人声的起点。 */
#define DIAG_OUT_VOLUME     (70)
#define DIAG_MIC_GAIN_DB    (24)

/* 丢弃 ADC 建立期采样，避免满量程瞬态污染录音电平和回环底噪基线。
   若底噪基线被瞬态抬高，回环的相对峰值判据将无法满足。 */
#define DIAG_SETTLE_CHUNKS  (2)

/*
 * 确保音频已经起来，并且格式正好是诊断代码会解析的那一种。
 *
 * 已经被别人以别的格式 init 过就直接失败，而不是硬按自己的格式重来一遍：那会把调用方
 * 正在用的采样率悄悄换掉，而这些函数是诊断工具，没有资格那么做。
 */
static esp_err_t diag_audio_ready(void)
{
    ESP_RETURN_ON_ERROR(bsp_audio_init(DIAG_RATE_HZ, DIAG_BITS, DIAG_CHANNELS),
                        TAG, "audio init failed");
    if (s_sample_rate != DIAG_RATE_HZ || s_bits != DIAG_BITS || s_channels != DIAG_CHANNELS) {
        ESP_LOGE(TAG, "audio already running at %" PRIu32 " Hz/%u bit/%u ch; "
                      "diagnostics need %d/%d/%d",
                 s_sample_rate, s_bits, s_channels, DIAG_RATE_HZ, DIAG_BITS, DIAG_CHANNELS);
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

/* 整数递推正弦：s[n] = 2cos(w)*s[n-1] - s[n-2]。
   有限精度会累积误差，仅用于短时诊断音。 */
static void diag_fill_tone(int16_t *buf, size_t samples, int freq_hz, uint32_t *phase_q16)
{
    /* 用查表不如直接用相位累加 + 三角波近似？不行：三角波的谐波会让"喇叭是不是在响"
       这个判断被机壳共振干扰。这里用定点相位查一张 1/4 周期的正弦表。 */
    static const int16_t quarter[17] = {   /* sin(0..90°)，17 点，Q15 */
        0,   3212,  6393,  9512, 12539, 15446, 18204, 20787, 23170,
        25330, 27245, 28898, 30273, 31356, 32137, 32610, 32767,
    };
    /* 每个采样推进的相位，Q16 的一整圈 = 65536。 */
    uint32_t step = (uint32_t)(((uint64_t)freq_hz << 16) / DIAG_RATE_HZ);

    for (size_t i = 0; i < samples; i++) {
        uint32_t ph = (*phase_q16) & 0xFFFF;
        /* 把整圈折进 1/4 周期：0..16383 是第一象限。 */
        uint32_t q   = ph >> 14;            /* 象限 0..3 */
        uint32_t off = ph & 0x3FFF;         /* 象限内偏移 0..16383 */
        uint32_t idx = (q & 1) ? (16 - (off * 16 / 16384)) : (off * 16 / 16384);
        int32_t  s   = quarter[idx];
        if (q >= 2) {
            s = -s;
        }
        buf[i] = (int16_t)((s * DIAG_TONE_AMPLITUDE) >> 15);
        *phase_q16 += step;
    }
}

/* 把 ADC 建立期的那几块读掉并丢弃，见 DIAG_SETTLE_CHUNKS。 */
static esp_err_t diag_discard_settle(int16_t *buf)
{
    for (int i = 0; i < DIAG_SETTLE_CHUNKS; i++) {
        ESP_RETURN_ON_ERROR(bsp_audio_read(buf, DIAG_CHUNK_SAMPLES * sizeof(int16_t)),
                            TAG, "settle read failed");
    }
    return ESP_OK;
}

/* 一块 PCM 的峰值绝对幅度。用峰值不用 RMS：要判断的是"有没有信号"，而峰值不需要开方，
   也不会被一段里的静音段拉低。 */
static int diag_peak(const int16_t *buf, size_t samples)
{
    int peak = 0;
    for (size_t i = 0; i < samples; i++) {
        int v = buf[i] < 0 ? -buf[i] : buf[i];
        if (v > peak) {
            peak = v;
        }
    }
    return peak;
}

esp_err_t bsp_audio_tone(int freq_hz, int ms) {
    
    ESP_RETURN_ON_FALSE(freq_hz > 0 && freq_hz < DIAG_RATE_HZ / 2, ESP_ERR_INVALID_ARG,
                        TAG, "freq must be under Nyquist (%d Hz)", DIAG_RATE_HZ / 2);
    ESP_RETURN_ON_FALSE(ms > 0, ESP_ERR_INVALID_ARG, TAG, "ms must be positive");
    ESP_RETURN_ON_ERROR(diag_audio_ready(), TAG, "audio not ready");

    int16_t *buf = malloc(DIAG_CHUNK_SAMPLES * sizeof(int16_t));
    ESP_RETURN_ON_FALSE(buf, ESP_ERR_NO_MEM, TAG, "no memory for tone buffer");

    bsp_audio_set_volume(DIAG_OUT_VOLUME);
    ESP_LOGI(TAG, "---- tone: %d Hz for %d ms (listen for it) ----", freq_hz, ms);
    esp_err_t err = bsp_audio_enable(true);

    uint32_t phase = 0;
    int remaining = ms;
    while (err == ESP_OK && remaining > 0) {
        int chunk_ms = remaining > DIAG_CHUNK_MS ? DIAG_CHUNK_MS : remaining;
        size_t samples = (size_t)DIAG_RATE_HZ * chunk_ms / 1000;
        diag_fill_tone(buf, samples, freq_hz, &phase);
        err = bsp_audio_write(buf, samples * sizeof(int16_t));
        remaining -= chunk_ms;
    }

    /* 关功放前先等一下：DMA 里还压着最后一两块，立刻断功放会把尾音削掉，听起来像
       "播放中途断了"，那是个假故障。 */
    vTaskDelay(pdMS_TO_TICKS(50));
    bsp_audio_enable(false);
    free(buf);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tone failed: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "---- tone done (no sound => check I2S BCLK/WS/DOUT and PA_CTRL) ----");
    }
    return err;
}

int bsp_audio_mic_monitor(int seconds) {
    if (seconds <= 0) {
        return -1;
    }
    if (diag_audio_ready() != ESP_OK) {
        return -1;
    }

    int16_t *buf = malloc(DIAG_CHUNK_SAMPLES * sizeof(int16_t));
    if (buf == NULL) {
        ESP_LOGE(TAG, "no memory for mic buffer");
        return -1;
    }

    /* 功放全程关着：喇叭和 MIC 在这块板子上离得很近，开着录到的就是自己。 */
    bsp_audio_enable(false);
    bsp_audio_set_mic_gain(DIAG_MIC_GAIN_DB);

    if (diag_discard_settle(buf) != ESP_OK) {
        free(buf);
        ESP_LOGE(TAG, "mic read failed");
        return -1;
    }

    ESP_LOGI(TAG, "---- mic monitor: TALK OR SNAP NOW (%d s, gain %d dB) ----",
             seconds, DIAG_MIC_GAIN_DB);

    int peak_overall = 0;
    const int chunks = seconds * 1000 / DIAG_CHUNK_MS;
    for (int i = 0; i < chunks; i++) {
        if (bsp_audio_read(buf, DIAG_CHUNK_SAMPLES * sizeof(int16_t)) != ESP_OK) {
            free(buf);
            ESP_LOGE(TAG, "mic read failed");
            return -1;
        }
        int peak = diag_peak(buf, DIAG_CHUNK_SAMPLES);
        if (peak > peak_overall) {
            peak_overall = peak;
        }
        /* 电平条按满量程的 1/16 一格，光看数字很难感觉到强弱变化。 */
        int bars = peak / 2048;
        ESP_LOGI(TAG, "  %5d %.*s", peak, bars, "################");
    }

    free(buf);
    ESP_LOGI(TAG, "---- mic monitor done: peak %d ----", peak_overall);
    /* 一路全 0 意味着 ADC 根本没在转换，或者 DIN 那根线没接上 —— 真麦克风即使在安静房间
       里也总有点底噪。 */
    if (peak_overall == 0) {
        ESP_LOGW(TAG, "silence: check I2S DIN and that the codec ADC is enabled");
    }
    return peak_overall;
}

esp_err_t bsp_audio_loopback_test(void) {
    ESP_RETURN_ON_ERROR(diag_audio_ready(), TAG, "audio not ready");

    int16_t *tone = malloc(DIAG_CHUNK_SAMPLES * sizeof(int16_t));
    int16_t *rec  = malloc(DIAG_CHUNK_SAMPLES * sizeof(int16_t));
    if (tone == NULL || rec == NULL) {
        free(tone);
        free(rec);
        ESP_LOGE(TAG, "no memory for loopback buffers");
        return ESP_ERR_NO_MEM;
    }

    bsp_audio_set_volume(DIAG_OUT_VOLUME);
    bsp_audio_set_mic_gain(DIAG_MIC_GAIN_DB);

    /* 第一步：静音下量底噪。没有这个基线就没法说"放音时的电平更高"—— 环境噪声和 MIC
       自己的底噪会因为房间而差好几倍，写死一个门限只会在别的房间里误判。 */
    bsp_audio_enable(false);
    ESP_LOGI(TAG, "---- loopback: measuring noise floor (stay quiet) ----");
    esp_err_t err = diag_discard_settle(rec);
    int floor_peak = 0;
    for (int i = 0; i < 3 && err == ESP_OK; i++) {
        err = bsp_audio_read(rec, DIAG_CHUNK_SAMPLES * sizeof(int16_t));
        int p = diag_peak(rec, DIAG_CHUNK_SAMPLES);
        if (p > floor_peak) {
            floor_peak = p;
        }
    }
    if (err != ESP_OK) {
        free(tone); free(rec);
        ESP_LOGE(TAG, "loopback: mic read failed: %s", esp_err_to_name(err));
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "  noise floor peak %d", floor_peak);

    /* 第二步：一边放一边录。循环里先写后读，所以每次读到的那 100 ms 里喇叭已经在响；
       取 5 块而不是 1 块，是因为功放和 DMA 各有几十毫秒的建立时间，只看第一块容易
       把「还没起来」误判成「不通」。 */
    uint32_t phase = 0;
    bsp_audio_enable(true);
    ESP_LOGI(TAG, "---- loopback: playing 1 kHz while recording ----");

    int tone_peak = 0;
    for (int i = 0; i < 5 && err == ESP_OK; i++) {
        diag_fill_tone(tone, DIAG_CHUNK_SAMPLES, 1000, &phase);
        err = bsp_audio_write(tone, DIAG_CHUNK_SAMPLES * sizeof(int16_t));
        if (err != ESP_OK) {
            break;
        }
        err = bsp_audio_read(rec, DIAG_CHUNK_SAMPLES * sizeof(int16_t));
        int p = diag_peak(rec, DIAG_CHUNK_SAMPLES);
        if (p > tone_peak) {
            tone_peak = p;
        }
    }
    bsp_audio_enable(false);
    free(tone);
    free(rec);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "loopback failed: %s", esp_err_to_name(err));
        return ESP_FAIL;
    }

    /* 门限：放音时的峰值要比底噪高出一倍以上。用倍数而不是绝对值，理由同上 —— 这个判断
       必须在不同房间里都成立。 */
    bool heard = tone_peak > floor_peak * 2 && tone_peak > 500;
    ESP_LOGI(TAG, "---- loopback %s: floor %d -> tone %d ----",
             heard ? "PASS" : "FAIL", floor_peak, tone_peak);
    if (!heard) {
        ESP_LOGW(TAG, "mic works (it heard the floor) but playback did not reach it: "
                      "check I2S DOUT, PA_CTRL, and that the speaker is not covered");
    }
    return heard ? ESP_OK : ESP_ERR_NOT_FOUND;
}

#endif /* BSP_AUDIO_DIAGNOSTICS */

#else /* !BOARD_HAS_CODEC_ES8311 */

esp_err_t bsp_audio_init(uint32_t sample_rate_hz, uint8_t bits_per_sample, uint8_t channels)
{
    (void)sample_rate_hz; (void)bits_per_sample; (void)channels;
    ESP_LOGD(TAG, "no codec on this board profile");
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_audio_deinit(void)                    { return ESP_OK; }
esp_err_t bsp_audio_enable(bool enable)              { (void)enable; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t bsp_audio_write(const void *data, size_t len) { (void)data; (void)len; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t bsp_audio_read(void *data, size_t len)     { (void)data; (void)len; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t bsp_audio_set_volume(int volume_percent)   { (void)volume_percent; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t bsp_audio_set_mic_gain(int gain_db)        { (void)gain_db; return ESP_ERR_NOT_SUPPORTED; }

#endif /* BOARD_HAS_CODEC_ES8311 */
