/*
 * Audio block of the BSP: ES8311 codec over I2S, NS4150B amplifier behind it.
 *
 * Output path only for now -- the ES8311's ADC and the board's microphone are
 * wired (BOARD_I2S_DIN) but nothing above the BSP asks for capture yet, so the
 * RX channel is left uncreated rather than burning a DMA channel on it.
 *
 * The amplifier's enable pin is driven here rather than handed to the codec
 * driver (which can manage a `pa_pin` itself). The codec would then tie the
 * amplifier's state to its own open/close lifecycle, and the point of
 * bsp_audio_enable() is to let a caller cut the amplifier -- the part that
 * actually draws current and hisses -- without tearing down the codec.
 */
#include <inttypes.h>
#include <string.h>

#include "sdkconfig.h"

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_log.h"

#include "bsp_eebadge.h"
#include "bsp_private.h"
#include "boards/board_select.h"

#if BOARD_HAS_CODEC_ES8311
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#endif

static const char *TAG = "bsp_audio";

#if BOARD_HAS_CODEC_ES8311

static i2s_chan_handle_t       s_tx_chan  = NULL;
static const audio_codec_if_t *s_codec_if = NULL;
static esp_codec_dev_handle_t  s_dev      = NULL;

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
    /* NS4150B CTRL is active high; start shut down. */
    return gpio_set_level(BOARD_AUDIO_PA_CTRL, 0);
}

static esp_err_t i2s_tx_init(uint32_t sample_rate_hz, uint8_t bits, uint8_t channels)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(BOARD_I2S_NUM, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;   /* send silence rather than the last buffer on underrun */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx_chan, NULL), TAG, "i2s_new_channel failed");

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
            .din  = I2S_GPIO_UNUSED,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    std_cfg.clk_cfg.mclk_multiple = BOARD_I2S_MCLK_MULTIPLE;

    /* Deliberately not enabled here: esp_codec_dev's I2S data interface enables
       and disables the channel around open/close, and enabling it twice is an
       error. */
    return i2s_channel_init_std_mode(s_tx_chan, &std_cfg);
}

esp_err_t bsp_audio_init(uint32_t sample_rate_hz, uint8_t bits_per_sample, uint8_t channels)
{
    ESP_RETURN_ON_FALSE(bits_per_sample == 16 || bits_per_sample == 32,
                        ESP_ERR_INVALID_ARG, TAG, "bits_per_sample must be 16 or 32");
    ESP_RETURN_ON_FALSE(channels == 1 || channels == 2,
                        ESP_ERR_INVALID_ARG, TAG, "channels must be 1 or 2");
    if (s_dev) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(bsp_priv_i2c_init(), TAG, "i2c init failed");
    ESP_RETURN_ON_ERROR(pa_gpio_init(), TAG, "pa init failed");
    ESP_RETURN_ON_ERROR(i2s_tx_init(sample_rate_hz, bits_per_sample, channels), TAG, "i2s init failed");

    /* This layer wants the 8-bit form of the address: it shifts right by one
       before handing it to the I2C master driver. */
    audio_codec_i2c_cfg_t i2c_cfg = {
        .port           = BOARD_I2C_NUM,
        .addr           = BOARD_I2C_ADDR_CODEC << 1,
        .bus_handle     = bsp_priv_i2c_bus(),
        .clock_speed_hz = BOARD_I2C_CLK_SPEED_HZ,
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    ESP_RETURN_ON_FALSE(ctrl_if, ESP_FAIL, TAG, "codec i2c ctrl failed");

    es8311_codec_cfg_t es_cfg = {
        .ctrl_if     = ctrl_if,
        .gpio_if     = NULL,      /* PA is ours, see the file comment */
        .codec_mode  = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin      = -1,
        .master_mode = false,     /* the ESP32 drives BCLK/WS */
        .use_mclk    = true,      /* MCLK is wired (BOARD_I2S_MCLK) */
        .digital_mic = false,
        .mclk_div    = BOARD_I2S_MCLK_MULTIPLE,
    };
    s_codec_if = es8311_codec_new(&es_cfg);
    ESP_RETURN_ON_FALSE(s_codec_if, ESP_FAIL, TAG, "es8311 not responding at 0x%02X",
                        BOARD_I2C_ADDR_CODEC);

    audio_codec_i2s_cfg_t i2s_cfg = {
        .port      = BOARD_I2S_NUM,
        .rx_handle = NULL,
        .tx_handle = s_tx_chan,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    ESP_RETURN_ON_FALSE(data_if, ESP_FAIL, TAG, "codec i2s data failed");

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = s_codec_if,
        .data_if  = data_if,
    };
    s_dev = esp_codec_dev_new(&dev_cfg);
    ESP_RETURN_ON_FALSE(s_dev, ESP_FAIL, TAG, "codec dev new failed");

    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = bits_per_sample,
        .channel         = channels,
        .channel_mask    = 0,
        .sample_rate     = sample_rate_hz,
        .mclk_multiple   = BOARD_I2S_MCLK_MULTIPLE,
    };
    int rc = esp_codec_dev_open(s_dev, &fs);
    ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "codec open failed (%d)", rc);

    ESP_LOGI(TAG, "ES8311 ready (%" PRIu32 " Hz, %u bit, %u ch), amplifier off",
             sample_rate_hz, bits_per_sample, channels);
    return ESP_OK;
}

esp_err_t bsp_audio_enable(bool enable)
{
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    return gpio_set_level(BOARD_AUDIO_PA_CTRL, enable ? 1 : 0);
}

esp_err_t bsp_audio_write(const void *data, size_t len)
{
    ESP_RETURN_ON_FALSE(data, ESP_ERR_INVALID_ARG, TAG, "null data");
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    if (len == 0) {
        return ESP_OK;
    }
    /* esp_codec_dev_write() takes a non-const pointer but does not modify the
       buffer; casting away const here keeps the BSP's own API honest. */
    int rc = esp_codec_dev_write(s_dev, (void *)data, (int)len);
    ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "write failed (%d)", rc);
    return ESP_OK;
}

esp_err_t bsp_audio_set_volume(int volume_percent)
{
    ESP_RETURN_ON_FALSE(volume_percent >= 0 && volume_percent <= 100,
                        ESP_ERR_INVALID_ARG, TAG, "volume out of 0..100");
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "audio not initialized");
    int rc = esp_codec_dev_set_out_vol(s_dev, volume_percent);
    ESP_RETURN_ON_FALSE(rc == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "set volume failed (%d)", rc);
    return ESP_OK;
}

#else /* !BOARD_HAS_CODEC_ES8311 */

esp_err_t bsp_audio_init(uint32_t sample_rate_hz, uint8_t bits_per_sample, uint8_t channels)
{
    (void)sample_rate_hz; (void)bits_per_sample; (void)channels;
    ESP_LOGD(TAG, "no codec on this board profile");
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_audio_enable(bool enable)              { (void)enable; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t bsp_audio_write(const void *data, size_t len) { (void)data; (void)len; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t bsp_audio_set_volume(int volume_percent)   { (void)volume_percent; return ESP_ERR_NOT_SUPPORTED; }

#endif /* BOARD_HAS_CODEC_ES8311 */
