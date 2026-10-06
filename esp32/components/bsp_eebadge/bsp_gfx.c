#include "bsp_gfx.h"
#include "soc/soc_caps.h"
#include "esp_log.h"
#include <stdatomic.h>
/* Keep hardware drawing opt-in until target workloads are measured. */
static atomic_bool s_enabled = false;
void bsp_gfx_enabled_set(bool enabled) { atomic_store(&s_enabled, enabled); }
#if SOC_PPA_SUPPORTED
#include "driver/ppa.h"
#include "esp_memory_utils.h"
#include <sys/lock.h>
static ppa_client_handle_t s_fill;
static _lock_t s_lock;
#endif
esp_err_t bsp_gfx_init(void)
{
#if SOC_PPA_SUPPORTED
    _lock_acquire(&s_lock);
    esp_err_t err=ESP_OK;
    if (!s_fill) {
        const ppa_client_config_t cfg={.oper_type=PPA_OPERATION_FILL,
                                      .max_pending_trans_num=1,
                                      .data_burst_length=PPA_DATA_BURST_LENGTH_64};
        err=ppa_register_client(&cfg,&s_fill);
        if(err==ESP_OK) ESP_LOGI("bsp_gfx","RGB565 PPA fill ready; small/unaligned regions use CPU");
    }
    _lock_release(&s_lock);
    return err;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
bool bsp_gfx_fill_rgb565(uint16_t *pixels,uint32_t stride,uint32_t rows,
                       uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint16_t color)
{
#if SOC_PPA_SUPPORTED
    /* Never round beyond the caller-owned buffer for cache maintenance. */
    if (!atomic_load(&s_enabled)) return false;
    uint64_t size=(uint64_t)stride*rows*2;
    if(!pixels || !w || !h || x>=stride || w>stride-x || y>=rows || h>rows-y ||
       size>UINT32_MAX || ((uintptr_t)pixels&63u) || (size&63u) ||
       ((uint64_t)w*h<1024) || stride>4095 || rows>4095 ||
       (!esp_ptr_internal(pixels) && !esp_ptr_external_ram(pixels))) return false;
    ppa_fill_oper_config_t cfg={
        .out={.buffer=pixels,.buffer_size=(uint32_t)size,.pic_w=stride,.pic_h=rows,
              .block_offset_x=x,.block_offset_y=y,.fill_cm=PPA_FILL_COLOR_MODE_RGB565},
        .fill_block_w=w,.fill_block_h=h,.mode=PPA_TRANS_MODE_BLOCKING,
    };
    /* PPA expects an ARGB8888 input color even for RGB565 destinations. */
    uint32_t r=(color>>11)&31u,g=(color>>5)&63u,b=color&31u;
    cfg.fill_color_val=0xff000000u|(((r<<3)|(r>>2))<<16)|(((g<<2)|(g>>4))<<8)|((b<<3)|(b>>2));
    _lock_acquire(&s_lock);
    bool ok=s_fill && ppa_do_fill(s_fill,&cfg)==ESP_OK;
    _lock_release(&s_lock);
    return ok;
#else
    (void)pixels;(void)stride;(void)rows;(void)x;(void)y;(void)w;(void)h;(void)color;
    return false;
#endif
}
