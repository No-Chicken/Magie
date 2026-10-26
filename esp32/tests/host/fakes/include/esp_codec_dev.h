#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#define I2S_ROLE_MASTER 0
#define I2S_SLOT_MODE_MONO 1
#define I2S_SLOT_MODE_STEREO 2
#define ESP_CODEC_DEV_WORK_MODE_BOTH 3
#define ESP_CODEC_DEV_TYPE_IN_OUT 3
#define ESP_CODEC_DEV_OK 0
#define I2S_CHANNEL_DEFAULT_CONFIG(port,role) ((i2s_chan_config_t){(port),(role),false,0,0})
#define I2S_STD_CLK_DEFAULT_CONFIG(rate) ((clock_cfg_t){(rate),0})
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(bits,channels) ((slot_cfg_t){(bits),(channels)})
typedef struct resource {unsigned kind;} resource_t;
typedef resource_t *i2s_chan_handle_t;
typedef resource_t audio_codec_if_t;
typedef resource_t audio_codec_ctrl_if_t;
typedef resource_t audio_codec_data_if_t;
typedef resource_t *esp_codec_dev_handle_t;
typedef unsigned i2s_data_bit_width_t;
typedef struct {int port,role;bool auto_clear;unsigned dma_desc_num,dma_frame_num;} i2s_chan_config_t;
typedef struct {uint32_t rate,mclk_multiple;} clock_cfg_t;
typedef struct {unsigned width,channels;} slot_cfg_t;
typedef struct {clock_cfg_t clk_cfg;slot_cfg_t slot_cfg;struct {int mclk,bclk,ws,dout,din;struct {bool mclk_inv,bclk_inv,ws_inv;} invert_flags;} gpio_cfg;} i2s_std_config_t;
typedef struct {int port,addr;void *bus_handle;uint32_t clock_speed_hz;} audio_codec_i2c_cfg_t;
typedef struct {const audio_codec_ctrl_if_t *ctrl_if;void *gpio_if;int codec_mode,pa_pin;bool master_mode,use_mclk,digital_mic,no_dac_ref;uint32_t mclk_div;} es8311_codec_cfg_t;
typedef struct {int port;i2s_chan_handle_t rx_handle,tx_handle;} audio_codec_i2s_cfg_t;
typedef struct {int dev_type;const audio_codec_if_t *codec_if;const audio_codec_data_if_t *data_if;} esp_codec_dev_cfg_t;
typedef struct {unsigned bits_per_sample,channel,channel_mask,sample_rate,mclk_multiple;} esp_codec_dev_sample_info_t;
const audio_codec_ctrl_if_t *audio_codec_new_i2c_ctrl(const audio_codec_i2c_cfg_t *);
const audio_codec_if_t *es8311_codec_new(const es8311_codec_cfg_t *);
const audio_codec_data_if_t *audio_codec_new_i2s_data(const audio_codec_i2s_cfg_t *);
esp_codec_dev_handle_t esp_codec_dev_new(const esp_codec_dev_cfg_t *);
int esp_codec_dev_open(esp_codec_dev_handle_t,const esp_codec_dev_sample_info_t *);
void esp_codec_dev_delete(esp_codec_dev_handle_t);
int audio_codec_delete_codec_if(const audio_codec_if_t *);
int audio_codec_delete_data_if(const audio_codec_data_if_t *);
int audio_codec_delete_ctrl_if(const audio_codec_ctrl_if_t *);
int esp_codec_dev_write(esp_codec_dev_handle_t,void *,int);
int esp_codec_dev_read(esp_codec_dev_handle_t,void *,int);
int esp_codec_dev_set_out_mute(esp_codec_dev_handle_t,bool);
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t,float);
int esp_codec_dev_set_out_vol(esp_codec_dev_handle_t,int);
