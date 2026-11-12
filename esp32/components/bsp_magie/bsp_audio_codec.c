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

#include "bsp_audio_codec.h"

static const char *TAG = "bsp_audio";

#if BOARD_HAS_CODEC_ES8311

i2s_chan_handle_t       bsp_audio_tx_chan  = NULL;
i2s_chan_handle_t       bsp_audio_rx_chan  = NULL;
const audio_codec_if_t *bsp_audio_codec_if = NULL;
const audio_codec_ctrl_if_t *bsp_audio_ctrl_if = NULL;
const audio_codec_data_if_t *bsp_audio_data_if = NULL;
esp_codec_dev_handle_t  bsp_audio_dev      = NULL;

/* 记下 init 时实际用的格式。下面那几个诊断函数要自己合成、自己解析 PCM，必须按真实格式
   来 —— 不能假设自己就是第一个 init 的人（bsp_audio_init() 是幂等的，格式可能是别人定
   的）。 */
uint32_t bsp_audio_sample_rate = 0;
uint8_t  bsp_audio_bits        = 0;
uint8_t  bsp_audio_channels    = 0;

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
    /* Bound the queued tail to 90 ms at 16 kHz. */
    chan_cfg.dma_desc_num = 6;
    chan_cfg.dma_frame_num = 240;
    chan_cfg.auto_clear = true;   /* 欠载时送静音，而不是把上一个缓冲重放一遍 */
    /* 两个方向一次建出来：这就是驱动认定"这个控制器是全双工"的依据，于是 BCLK/WS 由
       两边共享（i2s_ll_share_bck_ws），而不是各自去抢同一对引脚。 */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &bsp_audio_tx_chan, &bsp_audio_rx_chan),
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
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(bsp_audio_tx_chan, &std_cfg), TAG, "i2s tx init failed");
    /* 后 init 的那个通道会被驱动改成 slave 角色（full_duplex_slave），这是全双工共享时钟
       的正常结果，不是配置错了 —— 时钟仍然由 ESP32 出，只是由 TX 那条路负责。 */
    return i2s_channel_init_std_mode(bsp_audio_rx_chan, &std_cfg);
}

static esp_err_t audio_init(uint32_t sample_rate_hz, uint8_t bits_per_sample, uint8_t channels)
{
    ESP_RETURN_ON_FALSE(bits_per_sample == 16 || bits_per_sample == 32,
                        ESP_ERR_INVALID_ARG, TAG, "bits_per_sample must be 16 or 32");
    ESP_RETURN_ON_FALSE(channels == 1 || channels == 2,
                        ESP_ERR_INVALID_ARG, TAG, "channels must be 1 or 2");
    if (bsp_audio_dev) {
        return ESP_OK;
    }
    esp_err_t ret=ESP_OK;
    if(bsp_audio_tx_chan || bsp_audio_rx_chan || bsp_audio_codec_if || bsp_audio_ctrl_if || bsp_audio_data_if) {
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
    bsp_audio_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    ESP_GOTO_ON_FALSE(bsp_audio_ctrl_if, ESP_FAIL, failed, TAG, "codec i2c ctrl failed");

    es8311_codec_cfg_t es_cfg = {
        .ctrl_if     = bsp_audio_ctrl_if,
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
    bsp_audio_codec_if = es8311_codec_new(&es_cfg);
    ESP_GOTO_ON_FALSE(bsp_audio_codec_if, ESP_FAIL, failed, TAG, "es8311 not responding at 0x%02X",
                        BOARD_I2C_ADDR_CODEC);

    audio_codec_i2s_cfg_t i2s_cfg = {
        .port      = BOARD_I2S_NUM,
        .rx_handle = bsp_audio_rx_chan,
        .tx_handle = bsp_audio_tx_chan,
    };
    bsp_audio_data_if = audio_codec_new_i2s_data(&i2s_cfg);
    ESP_GOTO_ON_FALSE(bsp_audio_data_if, ESP_FAIL, failed, TAG, "codec i2s data failed");

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT,
        .codec_if = bsp_audio_codec_if,
        .data_if  = bsp_audio_data_if,
    };
    bsp_audio_dev = esp_codec_dev_new(&dev_cfg);
    ESP_GOTO_ON_FALSE(bsp_audio_dev, ESP_FAIL, failed, TAG, "codec dev new failed");

    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = bits_per_sample,
        .channel         = channels,
        .channel_mask    = 0,
        .sample_rate     = sample_rate_hz,
        .mclk_multiple   = BOARD_I2S_MCLK_MULTIPLE,
    };
    int rc = esp_codec_dev_open(bsp_audio_dev, &fs);
    ESP_GOTO_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, failed, TAG, "codec open failed (%d)", rc);

    bsp_audio_sample_rate = sample_rate_hz;
    bsp_audio_bits        = bits_per_sample;
    bsp_audio_channels    = channels;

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
    if(bsp_audio_dev || bsp_audio_tx_chan || bsp_audio_rx_chan)(void)gpio_set_level(BOARD_AUDIO_PA_CTRL,0);
    if(bsp_audio_dev) { esp_codec_dev_delete(bsp_audio_dev);bsp_audio_dev=NULL; }
    if(bsp_audio_codec_if) { audio_codec_delete_codec_if(bsp_audio_codec_if);bsp_audio_codec_if=NULL; }
    if(bsp_audio_data_if) { audio_codec_delete_data_if(bsp_audio_data_if);bsp_audio_data_if=NULL; }
    if(bsp_audio_ctrl_if) { audio_codec_delete_ctrl_if(bsp_audio_ctrl_if);bsp_audio_ctrl_if=NULL; }
    i2s_chan_handle_t *channels[]={&bsp_audio_rx_chan,&bsp_audio_tx_chan};
    for(unsigned i=0;i<2;i++)if(*channels[i]) {
        (void)i2s_channel_disable(*channels[i]);
        esp_err_t e=i2s_del_channel(*channels[i]);
        if(e==ESP_OK)*channels[i]=NULL;
        else result=e;
    }
    bsp_audio_sample_rate=0;bsp_audio_bits=0;bsp_audio_channels=0;
    return result;
}

static esp_err_t audio_enable(bool enable)
{
    ESP_RETURN_ON_FALSE(bsp_audio_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    return gpio_set_level(BOARD_AUDIO_PA_CTRL, enable ? 1 : 0);
}

static esp_err_t audio_write(const void *data, size_t len)
{
    ESP_RETURN_ON_FALSE(data, ESP_ERR_INVALID_ARG, TAG, "null data");
    ESP_RETURN_ON_FALSE(bsp_audio_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    if (len == 0) {
        return ESP_OK;
    }
    /* esp_codec_dev_write() 收的是非 const 指针，但它并不改这块缓冲；在这里把 const
       抹掉，好让 BSP 自己的 API 保持诚实。 */
    int rc = esp_codec_dev_write(bsp_audio_dev, (void *)data, (int)len);
    ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "write failed (%d)", rc);
    return ESP_OK;
}

static esp_err_t audio_read(void *data, size_t len)
{
    ESP_RETURN_ON_FALSE(data, ESP_ERR_INVALID_ARG, TAG, "null data");
    ESP_RETURN_ON_FALSE(bsp_audio_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    if (len == 0) {
        return ESP_OK;
    }
    /* 底层是 i2s_channel_read()，它要么把 len 字节填满要么超时，所以这里的阻塞时长约等于
       len 对应的播放时长。调用方拿这个当节拍用就行，不用自己 delay。 */
    int rc = esp_codec_dev_read(bsp_audio_dev, data, (int)len);
    ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "read failed (%d)", rc);
    return ESP_OK;
}

static esp_err_t audio_set_volume(int volume_percent)
{
    ESP_RETURN_ON_FALSE(volume_percent >= 0 && volume_percent <= 100,
                        ESP_ERR_INVALID_ARG, TAG, "volume out of 0..100");
    ESP_RETURN_ON_FALSE(bsp_audio_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    /* 0 是明确静音；先关 DAC 输出，避免只靠音量衰减留下声音。 */
    if (volume_percent == 0) {
        int mute_rc = esp_codec_dev_set_out_mute(bsp_audio_dev, true);
        ESP_RETURN_ON_FALSE(mute_rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG,
                            "mute failed (%d)", mute_rc);
    }
    int rc = esp_codec_dev_set_out_vol(bsp_audio_dev, volume_percent);
    ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "set volume failed (%d)", rc);
    if (volume_percent > 0) {
        rc = esp_codec_dev_set_out_mute(bsp_audio_dev, false);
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
    ESP_RETURN_ON_FALSE(bsp_audio_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    int rc = esp_codec_dev_set_in_gain(bsp_audio_dev, (float)gain_db);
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

#endif
