#include "sdkconfig.h"
#include "esp_err.h"
#include "esp_lv_adapter.h"
#include "esp_memory_utils.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#if LVGL_VERSION_MAJOR != 9 || LVGL_VERSION_MINOR != 5
#error "Recheck direct display buffer ownership for this LVGL version"
#endif
#include "display/lv_display_private.h"
#include "bsp_display.h"
#include "bsp_display_direct.h"
#include "boards/board_select.h"

/* S3 同固件 Bird 台架对照已超过 Canvas；支持的独立原生帧默认直通。 */
static atomic_bool s_direct_enabled=true;
atomic_bool bsp_display_direct_mode,bsp_display_direct_last;
void bsp_display_direct_enabled_set(bool enabled) { atomic_store(&s_direct_enabled,enabled); }
bool bsp_display_direct_enabled_get(void) { return atomic_load(&s_direct_enabled); }
bool bsp_display_direct_active_get(void) { return atomic_load(&bsp_display_direct_mode); }
static StaticSemaphore_t s_direct_request_storage,s_direct_done_storage;
static SemaphoreHandle_t s_direct_request,s_direct_done;
TaskHandle_t bsp_display_direct_task;
static lv_display_t *s_direct_display;
static bool s_direct_pending,s_direct_timer_was_paused;
static void *s_direct_buffers[2];
static uint32_t s_direct_buffer_bytes;
static struct {
    lv_display_t *display;
    const void *pixels;
    int x,y,rows,width;
    esp_err_t result;
} s_direct_transfer;

/* 单独任务的 notification 0 只接 DMA 完成，不能和 LVGL worker 的
 * xTaskNotifyGive 唤醒信号共用，否则 wait=true 可能提前返回并复用源缓冲。 */
static void direct_sender(void *unused)
{
    (void)unused;
    for(;;) {
        xSemaphoreTake(s_direct_request,portMAX_DELAY);
        lv_display_t *display=s_direct_transfer.display;
        s_direct_transfer.result=esp_lv_adapter_dummy_draw_blit(display,s_direct_transfer.x,s_direct_transfer.y,
            s_direct_transfer.x+s_direct_transfer.width,s_direct_transfer.y+s_direct_transfer.rows,
            s_direct_transfer.pixels,true);
        xSemaphoreGive(s_direct_done);
    }
}
bool bsp_display_direct_buffer_supported(const void *pixels)
{
    return pixels && esp_ptr_internal(pixels) && esp_ptr_dma_capable(pixels);
}
bool bsp_display_direct_round_get(lv_display_t *display)
{
#if defined(BOARD_LCD_ROUND) && BOARD_LCD_ROUND
    return display && display==bsp_display_handle;
#else
    (void)display;
    return false;
#endif
}
esp_err_t bsp_display_direct_begin(lv_display_t *display)
{
    if(!display)return ESP_ERR_INVALID_ARG;
    if(BSP_LCD_TEAR_TE_SYNC)return ESP_ERR_NOT_SUPPORTED;
    if(display!=bsp_display_handle)return ESP_ERR_NOT_SUPPORTED;
    if(bsp_display_direct_mode)return display==s_direct_display?ESP_OK:ESP_ERR_INVALID_STATE;
    if(!display->refr_timer || display->render_mode!=LV_DISPLAY_RENDER_MODE_PARTIAL ||
       lv_display_get_color_format(display)!=LV_COLOR_FORMAT_RGB565_SWAPPED)
        return ESP_ERR_NOT_SUPPORTED;
    lv_draw_buf_t *first=display->buf_1,*second=display->buf_2;
    if(!first || !second || first->data==second->data ||
       !bsp_display_direct_buffer_supported(first->data) ||
       !bsp_display_direct_buffer_supported(second->data))return ESP_ERR_NOT_SUPPORTED;
    uint32_t bytes=first->data_size<second->data_size?first->data_size:second->data_size;
    if(bytes<(uint32_t)lv_display_get_horizontal_resolution(display)*4)
        return ESP_ERR_NOT_SUPPORTED;
    if(!bsp_display_direct_task) {
        s_direct_request=xSemaphoreCreateBinaryStatic(&s_direct_request_storage);
        s_direct_done=xSemaphoreCreateBinaryStatic(&s_direct_done_storage);
        if(!s_direct_request || !s_direct_done)return ESP_ERR_NO_MEM;
        if(xTaskCreateWithCaps(direct_sender,"app_panel",4096,NULL,3,&bsp_display_direct_task,
                               MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)!=pdPASS)return ESP_ERR_NO_MEM;
    }
    s_direct_timer_was_paused=lv_timer_get_paused(display->refr_timer);
    lv_timer_pause(display->refr_timer);
    /* adapter v9 仅等待 rendering_in_progress + 20 ms；末条带 DMA 还可能
     * 使用原 buffer。这里等待 ISR 的 flush_ready 明确释放源缓冲。 */
    while(display->flushing)vTaskDelay(pdMS_TO_TICKS(1));
    esp_err_t result=esp_lv_adapter_set_dummy_draw(display,true);
    if(result==ESP_OK) {
        s_direct_display=display;
        s_direct_buffers[0]=first->data;s_direct_buffers[1]=second->data;
        s_direct_buffer_bytes=bytes;s_direct_pending=false;
        bsp_display_direct_mode=true;
    } else if(!s_direct_timer_was_paused)lv_timer_resume(display->refr_timer);
    return result;
}
esp_err_t bsp_display_direct_buffers_get(lv_display_t *display,void **first,void **second,uint32_t *bytes)
{
    if(!first || !second || !bytes)return ESP_ERR_INVALID_ARG;
    *first=NULL;*second=NULL;*bytes=0;
    if(!display || !bsp_display_direct_mode || display!=s_direct_display)return ESP_ERR_INVALID_STATE;
    *first=s_direct_buffers[0];*second=s_direct_buffers[1];*bytes=s_direct_buffer_bytes;
    return ESP_OK;
}
esp_err_t bsp_display_direct_wait(lv_display_t *display)
{
    if(!display || !bsp_display_direct_mode || display!=s_direct_display)return ESP_ERR_INVALID_STATE;
    if(!s_direct_pending)return ESP_OK;
    xSemaphoreTake(s_direct_done,portMAX_DELAY);
    s_direct_pending=false;
    return s_direct_transfer.result;
}
esp_err_t bsp_display_direct_end(lv_display_t *display)
{
    if(!display)return ESP_ERR_INVALID_ARG;
    if(!bsp_display_direct_mode)return ESP_OK;
    if(display!=s_direct_display)return ESP_ERR_INVALID_STATE;
    esp_err_t transfer_result=bsp_display_direct_wait(display);
    esp_err_t result=esp_lv_adapter_set_dummy_draw(display,false);
    if(result==ESP_OK) {
        bsp_display_direct_mode=false;s_direct_display=NULL;
        s_direct_buffers[0]=s_direct_buffers[1]=NULL;s_direct_buffer_bytes=0;
        if(!s_direct_timer_was_paused)lv_timer_resume(display->refr_timer);
    }
    return result==ESP_OK?transfer_result:result;
}
esp_err_t bsp_display_direct_submit(lv_display_t *display,int x,int y,int width,int rows,
                                    const void *pixels,bool last)
{
    if(!display || !bsp_display_direct_mode || display!=s_direct_display || !bsp_display_direct_task)
        return ESP_ERR_INVALID_STATE;
    if(s_direct_pending)return ESP_ERR_INVALID_STATE;
    if(x<0 || y<0 || width<=0 || rows<=0 || ((x|y|width|rows)&1) ||
       x>lv_display_get_horizontal_resolution(display)-width ||
       y>lv_display_get_vertical_resolution(display)-rows || !bsp_display_direct_buffer_supported(pixels))
        return ESP_ERR_INVALID_ARG;
    if((pixels==s_direct_buffers[0] || pixels==s_direct_buffers[1]) &&
       (uint64_t)width*(uint64_t)rows*2>s_direct_buffer_bytes)return ESP_ERR_INVALID_ARG;
    bsp_display_direct_last=last;
    s_direct_transfer.display=display;s_direct_transfer.pixels=pixels;
    s_direct_transfer.x=x;s_direct_transfer.y=y;s_direct_transfer.rows=rows;
    s_direct_transfer.width=width;s_direct_pending=true;
    xSemaphoreGive(s_direct_request);
    return ESP_OK;
}
esp_err_t bsp_display_direct_blit(lv_display_t *display,int y,int rows,const void *pixels,bool last)
{
    if(!display)return ESP_ERR_INVALID_ARG;
    esp_err_t result=bsp_display_direct_submit(display,0,y,
        lv_display_get_horizontal_resolution(display),rows,pixels,last);
    return result==ESP_OK?bsp_display_direct_wait(display):result;
}
