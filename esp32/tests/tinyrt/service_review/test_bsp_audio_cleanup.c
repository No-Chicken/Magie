/* Exact production init/unwind/deinit; fake codec and channel resources. */
#include <assert.h>
#include <threads.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include "esp_err.h"
#define ESP_FAIL (-1)
#define CHECK(c) do { if(!(c)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c);exit(1);} }while(0)
#define ESP_RETURN_ON_FALSE(c,e,tag,...) do { (void)(tag);if(!(c))return (e); }while(0)
#define ESP_RETURN_ON_ERROR(c,tag,...) do { (void)(tag);int error=(c);if(error)return error; }while(0)
#define ESP_GOTO_ON_FALSE(c,e,label,tag,...) do { (void)(tag);if(!(c)){ret=(e);goto label;} }while(0)
#define ESP_GOTO_ON_ERROR(c,label,tag,...) do { (void)(tag);int error=(c);if(error){ret=error;goto label;} }while(0)
#define ESP_LOGI(tag,...) ((void)(tag))
#define BOARD_I2S_NUM 0
#define BOARD_I2S_MCLK_MULTIPLE 256
#define BOARD_I2S_MCLK 1
#define BOARD_I2S_BCLK 2
#define BOARD_I2S_WS 3
#define BOARD_I2S_DOUT 4
#define BOARD_I2S_DIN 5
#define BOARD_AUDIO_PA_CTRL 6
#define BOARD_I2C_NUM 0
#define BOARD_I2C_ADDR_CODEC 0x18
#define BOARD_I2C_CLK_SPEED_HZ 400000
#define I2S_ROLE_MASTER 0
#define I2S_SLOT_MODE_MONO 1
#define I2S_SLOT_MODE_STEREO 2
#define ESP_CODEC_DEV_WORK_MODE_BOTH 3
#define ESP_CODEC_DEV_TYPE_IN_OUT 3
#define ESP_CODEC_DEV_OK 0
#define I2S_CHANNEL_DEFAULT_CONFIG(port,role) ((i2s_chan_config_t){(port),(role),false})
#define I2S_STD_CLK_DEFAULT_CONFIG(rate) ((clock_cfg_t){(rate),0})
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(bits,channels) ((slot_cfg_t){(bits),(channels)})
typedef struct resource {unsigned kind;} resource_t;
typedef resource_t *i2s_chan_handle_t;
typedef resource_t audio_codec_if_t;
typedef resource_t audio_codec_ctrl_if_t;
typedef resource_t audio_codec_data_if_t;
typedef resource_t *esp_codec_dev_handle_t;
typedef unsigned i2s_data_bit_width_t;
typedef struct {int port,role;bool auto_clear;} i2s_chan_config_t;
typedef struct {uint32_t rate,mclk_multiple;} clock_cfg_t;
typedef struct {unsigned width,channels;} slot_cfg_t;
typedef struct {clock_cfg_t clk_cfg;slot_cfg_t slot_cfg;struct {int mclk,bclk,ws,dout,din;struct {bool mclk_inv,bclk_inv,ws_inv;} invert_flags;} gpio_cfg;} i2s_std_config_t;
typedef struct {int port,addr;void *bus_handle;uint32_t clock_speed_hz;} audio_codec_i2c_cfg_t;
typedef struct {const audio_codec_ctrl_if_t *ctrl_if;void *gpio_if;int codec_mode,pa_pin;bool master_mode,use_mclk,digital_mic,no_dac_ref;uint32_t mclk_div;} es8311_codec_cfg_t;
typedef struct {int port;i2s_chan_handle_t rx_handle,tx_handle;} audio_codec_i2s_cfg_t;
typedef struct {int dev_type;const audio_codec_if_t *codec_if;const audio_codec_data_if_t *data_if;} esp_codec_dev_cfg_t;
typedef struct {unsigned bits_per_sample,channel,channel_mask,sample_rate,mclk_multiple;} esp_codec_dev_sample_info_t;
static i2s_chan_handle_t s_tx_chan,s_rx_chan;
static const audio_codec_if_t *s_codec_if;
static const audio_codec_ctrl_if_t *s_ctrl_if;
static const audio_codec_data_if_t *s_data_if;
static esp_codec_dev_handle_t s_dev;
static uint32_t s_sample_rate;
static uint8_t s_bits,s_channels;
static const char *TAG="test_audio";
static unsigned stage,fail_at,live,deletions,delete_failure;
static bool pa_enabled;
static atomic_bool volume_active,block_volume,deinit_started;
static mtx_t guard_creation;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p),mtx_lock(&guard_creation))
#define portEXIT_CRITICAL(p) ((void)(p),mtx_unlock(&guard_creation))
#define portMAX_DELAY (-1)
#define pdTRUE 1
typedef struct {mtx_t mutex;} StaticSemaphore_t;
typedef StaticSemaphore_t *SemaphoreHandle_t;
static SemaphoreHandle_t xSemaphoreCreateRecursiveMutexStatic(StaticSemaphore_t *p){CHECK(mtx_init(&p->mutex,mtx_recursive)==thrd_success);return p;}
static int xSemaphoreTakeRecursive(SemaphoreHandle_t p,int timeout){(void)timeout;return mtx_lock(&p->mutex)==thrd_success;}
static int xSemaphoreGiveRecursive(SemaphoreHandle_t p){return mtx_unlock(&p->mutex)==thrd_success;}
static bool fail(void){return ++stage==fail_at;}
static resource_t *create(unsigned kind){resource_t *p=malloc(sizeof(*p));assert(p);p->kind=kind;live++;return p;}
static void release(const resource_t *p,unsigned kind){assert(p&&p->kind==kind);live--;deletions++;free((void *)p);}
static esp_err_t bsp_priv_i2c_init(void){return ESP_OK;}
static void *bsp_priv_i2c_bus(void){return NULL;}
static esp_err_t pa_gpio_init(void){pa_enabled=false;return ESP_OK;}
static esp_err_t gpio_set_level(int pin,int enabled){assert(pin==BOARD_AUDIO_PA_CTRL);pa_enabled=enabled!=0;return ESP_OK;}
static esp_err_t i2s_new_channel(const i2s_chan_config_t *cfg,i2s_chan_handle_t *tx,i2s_chan_handle_t *rx){assert(cfg->auto_clear);if(fail())return ESP_FAIL;*tx=create(1);*rx=create(2);return ESP_OK;}
static esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t chan,const i2s_std_config_t *cfg){assert(chan&&cfg->slot_cfg.width==16);return fail()?ESP_FAIL:ESP_OK;}
static const audio_codec_ctrl_if_t *audio_codec_new_i2c_ctrl(const audio_codec_i2c_cfg_t *cfg){assert(cfg->addr==0x30);return fail()?NULL:create(3);}
static const audio_codec_if_t *es8311_codec_new(const es8311_codec_cfg_t *cfg){assert(cfg->ctrl_if&&cfg->no_dac_ref);return fail()?NULL:create(4);}
static const audio_codec_data_if_t *audio_codec_new_i2s_data(const audio_codec_i2s_cfg_t *cfg){assert(cfg->rx_handle&&cfg->tx_handle);return fail()?NULL:create(5);}
static esp_codec_dev_handle_t esp_codec_dev_new(const esp_codec_dev_cfg_t *cfg){assert(cfg->codec_if&&cfg->data_if);return fail()?NULL:create(6);}
static int esp_codec_dev_open(esp_codec_dev_handle_t dev,const esp_codec_dev_sample_info_t *cfg){assert(dev&&cfg->sample_rate==16000);return fail()?ESP_FAIL:ESP_CODEC_DEV_OK;}
static void esp_codec_dev_delete(esp_codec_dev_handle_t dev){
 if(atomic_load(&volume_active)){fprintf(stderr,"FAIL codec released during active volume call\n");exit(1);}
 assert(s_codec_if&&s_data_if&&s_ctrl_if);release(dev,6);}
static int audio_codec_delete_codec_if(const audio_codec_if_t *p){assert(s_ctrl_if);release(p,4);return 0;}
static int audio_codec_delete_data_if(const audio_codec_data_if_t *p){assert(s_rx_chan&&s_tx_chan);release(p,5);return 0;}
static int audio_codec_delete_ctrl_if(const audio_codec_ctrl_if_t *p){release(p,3);return 0;}
static esp_err_t i2s_channel_disable(i2s_chan_handle_t p){assert(p);return ESP_OK;}
static esp_err_t i2s_del_channel(i2s_chan_handle_t p){if(delete_failure){delete_failure--;return ESP_FAIL;}release(p,p->kind);return ESP_OK;}
static int esp_codec_dev_write(esp_codec_dev_handle_t dev,void *data,int n){assert(dev&&data&&n);return 0;}
static int esp_codec_dev_read(esp_codec_dev_handle_t dev,void *data,int n){assert(dev&&data&&n);return 0;}
static int esp_codec_dev_set_out_mute(esp_codec_dev_handle_t dev,bool mute){(void)mute;assert(dev&&dev->kind==6);return 0;}
static int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t dev,float gain){(void)gain;assert(dev&&dev->kind==6);return 0;}
static int esp_codec_dev_set_out_vol(esp_codec_dev_handle_t dev,int value){
 assert(dev&&dev->kind==6&&value>=0&&value<=100);atomic_store(&volume_active,true);
 while(atomic_load(&block_volume))thrd_yield();
 assert(dev->kind==6);atomic_store(&volume_active,false);return 0;
}
esp_err_t bsp_audio_deinit(void);
#include "bsp_audio_under_test.h"
static int set_volume_thread(void *p){(void)p;CHECK(bsp_audio_set_volume(50)==ESP_OK);return 0;}
static int deinit_thread(void *p){(void)p;atomic_store(&deinit_started,true);CHECK(bsp_audio_deinit()==ESP_OK);return 0;}
int main(void){
 CHECK(mtx_init(&guard_creation,mtx_plain)==thrd_success);
 for(fail_at=1;fail_at<=8;fail_at++){
  stage=0;CHECK(bsp_audio_init(16000,16,1)!=ESP_OK);CHECK(live==0&&!s_dev&&!s_tx_chan&&!s_rx_chan&&!s_ctrl_if&&!s_data_if&&!s_codec_if);
  unsigned count=deletions;CHECK(bsp_audio_deinit()==ESP_OK&&deletions==count);
 }
 fail_at=0;stage=0;CHECK(bsp_audio_init(16000,16,1)==ESP_OK&&live==6);unsigned count=stage;
 CHECK(bsp_audio_init(16000,16,1)==ESP_OK&&stage==count);pa_enabled=true;
 CHECK(bsp_audio_deinit()==ESP_OK&&live==0&&!pa_enabled&&s_sample_rate==0);
 stage=0;CHECK(bsp_audio_init(16000,16,1)==ESP_OK);delete_failure=1;
 CHECK(bsp_audio_deinit()!=ESP_OK&&live==1&&s_rx_chan);CHECK(bsp_audio_deinit()==ESP_OK&&live==0);
 CHECK(bsp_audio_init(16000,8,1)==ESP_ERR_INVALID_ARG&&live==0);
 CHECK(bsp_audio_init(16000,16,1)==ESP_OK);
 atomic_store(&block_volume,true);thrd_t volume_thread,close_thread;
 CHECK(thrd_create(&volume_thread,set_volume_thread,NULL)==thrd_success);
 while(!atomic_load(&volume_active))thrd_yield();
 CHECK(thrd_create(&close_thread,deinit_thread,NULL)==thrd_success);
 while(!atomic_load(&deinit_started))thrd_yield();
 struct timespec delay={0,20000000};thrd_sleep(&delay,NULL);
 atomic_store(&block_volume,false);thrd_join(volume_thread,NULL);thrd_join(close_thread,NULL);
 CHECK(live==0);
 puts("BSP_AUDIO_CLEANUP PASS 8 init failure stages, idempotent release, failed channel release retry");return 0;
}
