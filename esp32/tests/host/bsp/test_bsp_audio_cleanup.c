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
#include "bsp_audio.h"
#include "bsp_audio_codec.h"
#include "bsp_private.h"
#include "boards/board_select.h"
#include "esp_codec_dev.h"
#include "driver/i2s_std.h"
#include "freertos/semphr.h"
#define CHECK(c) do { if(!(c)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c);exit(1);} }while(0)
static unsigned stage,fail_at,live,deletions,delete_failure;
static bool pa_enabled;
static atomic_bool volume_active,block_volume,deinit_started;
SemaphoreHandle_t xSemaphoreCreateRecursiveMutexStatic(StaticSemaphore_t *p){CHECK(mtx_init((mtx_t *)p,mtx_recursive)==thrd_success);return p;}
int xSemaphoreTakeRecursive(SemaphoreHandle_t p,TickType_t timeout){(void)timeout;return mtx_lock((mtx_t *)p)==thrd_success;}
int xSemaphoreGiveRecursive(SemaphoreHandle_t p){return mtx_unlock((mtx_t *)p)==thrd_success;}
static bool fail(void){return ++stage==fail_at;}
static resource_t *create(unsigned kind){resource_t *p=malloc(sizeof(*p));assert(p);p->kind=kind;live++;return p;}
static void release(const resource_t *p,unsigned kind){assert(p&&p->kind==kind);live--;deletions++;free((void *)p);}
esp_err_t bsp_priv_i2c_init(void){return ESP_OK;}
void *bsp_priv_i2c_bus(void){return NULL;}
esp_err_t gpio_config(const gpio_config_t *cfg){assert(cfg->pin_bit_mask==(1ULL<<BOARD_AUDIO_PA_CTRL));pa_enabled=false;return ESP_OK;}
esp_err_t gpio_set_level(int pin,int enabled){assert(pin==BOARD_AUDIO_PA_CTRL);pa_enabled=enabled!=0;return ESP_OK;}
esp_err_t i2s_new_channel(const i2s_chan_config_t *cfg,i2s_chan_handle_t *tx,i2s_chan_handle_t *rx){assert(cfg->auto_clear&&cfg->dma_desc_num==6&&cfg->dma_frame_num==240);if(fail())return ESP_FAIL;*tx=create(1);*rx=create(2);return ESP_OK;}
esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t chan,const i2s_std_config_t *cfg){assert(chan&&cfg->slot_cfg.width==16);return fail()?ESP_FAIL:ESP_OK;}
const audio_codec_ctrl_if_t *audio_codec_new_i2c_ctrl(const audio_codec_i2c_cfg_t *cfg){assert(cfg->addr==0x30);return fail()?NULL:create(3);}
const audio_codec_if_t *es8311_codec_new(const es8311_codec_cfg_t *cfg){assert(cfg->ctrl_if&&cfg->no_dac_ref);return fail()?NULL:create(4);}
const audio_codec_data_if_t *audio_codec_new_i2s_data(const audio_codec_i2s_cfg_t *cfg){assert(cfg->rx_handle&&cfg->tx_handle);return fail()?NULL:create(5);}
esp_codec_dev_handle_t esp_codec_dev_new(const esp_codec_dev_cfg_t *cfg){assert(cfg->codec_if&&cfg->data_if);return fail()?NULL:create(6);}
int esp_codec_dev_open(esp_codec_dev_handle_t dev,const esp_codec_dev_sample_info_t *cfg){assert(dev&&cfg->sample_rate==16000);return fail()?ESP_FAIL:ESP_CODEC_DEV_OK;}
void esp_codec_dev_delete(esp_codec_dev_handle_t dev){
 if(atomic_load(&volume_active)){fprintf(stderr,"FAIL codec released during active volume call\n");exit(1);}
 assert(bsp_audio_codec_if&&bsp_audio_data_if&&bsp_audio_ctrl_if);release(dev,6);}
int audio_codec_delete_codec_if(const audio_codec_if_t *p){assert(bsp_audio_ctrl_if);release(p,4);return 0;}
int audio_codec_delete_data_if(const audio_codec_data_if_t *p){assert(bsp_audio_rx_chan&&bsp_audio_tx_chan);release(p,5);return 0;}
int audio_codec_delete_ctrl_if(const audio_codec_ctrl_if_t *p){release(p,3);return 0;}
esp_err_t i2s_channel_disable(i2s_chan_handle_t p){assert(p);return ESP_OK;}
esp_err_t i2s_del_channel(i2s_chan_handle_t p){if(delete_failure){delete_failure--;return ESP_FAIL;}release(p,p->kind);return ESP_OK;}
int esp_codec_dev_write(esp_codec_dev_handle_t dev,void *data,int n){assert(dev&&data&&n);return 0;}
int esp_codec_dev_read(esp_codec_dev_handle_t dev,void *data,int n){assert(dev&&data&&n);return 0;}
int esp_codec_dev_set_out_mute(esp_codec_dev_handle_t dev,bool mute){(void)mute;assert(dev&&dev->kind==6);return 0;}
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t dev,float gain){(void)gain;assert(dev&&dev->kind==6);return 0;}
int esp_codec_dev_set_out_vol(esp_codec_dev_handle_t dev,int value){
 assert(dev&&dev->kind==6&&value>=0&&value<=100);atomic_store(&volume_active,true);
 while(atomic_load(&block_volume))thrd_yield();
 assert(dev->kind==6);atomic_store(&volume_active,false);return 0;
}
esp_err_t bsp_audio_deinit(void);

static int set_volume_thread(void *p){(void)p;CHECK(bsp_audio_set_volume(50)==ESP_OK);return 0;}
static int deinit_thread(void *p){(void)p;atomic_store(&deinit_started,true);CHECK(bsp_audio_deinit()==ESP_OK);return 0;}
int main(void){

 for(fail_at=1;fail_at<=8;fail_at++){
  stage=0;CHECK(bsp_audio_init(16000,16,1)!=ESP_OK);CHECK(live==0&&!bsp_audio_dev&&!bsp_audio_tx_chan&&!bsp_audio_rx_chan&&!bsp_audio_ctrl_if&&!bsp_audio_data_if&&!bsp_audio_codec_if);
  unsigned count=deletions;CHECK(bsp_audio_deinit()==ESP_OK&&deletions==count);
 }
 fail_at=0;stage=0;CHECK(bsp_audio_init(16000,16,1)==ESP_OK&&live==6);unsigned count=stage;
 CHECK(bsp_audio_init(16000,16,1)==ESP_OK&&stage==count);pa_enabled=true;
 CHECK(bsp_audio_deinit()==ESP_OK&&live==0&&!pa_enabled&&bsp_audio_sample_rate==0);
 stage=0;CHECK(bsp_audio_init(16000,16,1)==ESP_OK);delete_failure=1;
 CHECK(bsp_audio_deinit()!=ESP_OK&&live==1&&bsp_audio_rx_chan);CHECK(bsp_audio_deinit()==ESP_OK&&live==0);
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
