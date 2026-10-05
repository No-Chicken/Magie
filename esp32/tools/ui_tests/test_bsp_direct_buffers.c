/* 编译真实 BSP helper，仅替换 FreeRTOS/adapter/DMA 平台边界。 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <setjmp.h>
#include <stdatomic.h>
#include "lvgl.h"
#include "src/display/lv_display_private.h"
#include "bsp_display.h"

#define BSP_LCD_TEAR_TE_SYNC 0
#define BOARD_LCD_ROUND 1
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(x) (x)
typedef struct { int available; } StaticSemaphore_t;
typedef StaticSemaphore_t *SemaphoreHandle_t;
typedef void *TaskHandle_t;
static lv_display_t *s_bsp_display;
static lv_display_t *test_display;
static bool task_fail, semaphore_fail, begin_fail, end_fail, dma_fail;
static bool adapter_active;
static unsigned delay_calls, draw_calls, done_waits;
static void (*sender_entry)(void *);
static SemaphoreHandle_t request_sem,done_sem;
static jmp_buf sender_return;
static bool running_sender;
static const void *last_pixels;
static int last_x,last_y,last_width,last_rows;

static SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *storage)
{
    if(semaphore_fail)return NULL;
    storage->available=0;
    if(!request_sem)request_sem=storage;else done_sem=storage;
    return storage;
}
static int xTaskCreateWithCaps(void (*entry)(void *),const char *name,unsigned stack,
                              void *arg,unsigned priority,TaskHandle_t *handle,unsigned caps)
{
    (void)name;(void)stack;(void)arg;(void)priority;(void)caps;
    if(task_fail)return 0;
    sender_entry=entry;*handle=(void *)entry;return pdPASS;
}
static int xSemaphoreGive(SemaphoreHandle_t sem)
{
    assert(sem && !sem->available);sem->available=1;return 1;
}
static int xSemaphoreTake(SemaphoreHandle_t sem,uint32_t timeout)
{
    assert(timeout==portMAX_DELAY);
    if(sem==request_sem && running_sender && !sem->available)longjmp(sender_return,1);
    if(sem==done_sem) {
        done_waits++;
        assert(lv_timer_get_paused(test_display->refr_timer));
        if(!sem->available) {
            assert(request_sem->available && sender_entry);
            running_sender=true;
            if(!setjmp(sender_return))sender_entry(NULL);
            running_sender=false;
        }
    }
    assert(sem->available);sem->available=0;return 1;
}
static void vTaskDelay(unsigned ticks)
{
    assert(ticks==1 && test_display->flushing);
    assert(lv_timer_get_paused(test_display->refr_timer));
    delay_calls++;test_display->flushing=0;
}
static bool esp_ptr_internal(const void *pixels) { return pixels!=NULL; }
static bool esp_ptr_dma_capable(const void *pixels) { return pixels!=NULL; }
static esp_err_t esp_lv_adapter_set_dummy_draw(lv_display_t *display,bool enabled)
{
    assert(display==test_display && lv_timer_get_paused(display->refr_timer));
    assert(!display->flushing);
    if(enabled && begin_fail)return ESP_FAIL;
    if(!enabled && end_fail)return ESP_FAIL;
    if(!enabled)assert(!request_sem->available && !done_sem->available);
    adapter_active=enabled;return ESP_OK;
}
static esp_err_t esp_lv_adapter_dummy_draw_blit(lv_display_t *display,int x,int y,
                                               int x2,int y2,const void *pixels,bool wait)
{
    assert(display==test_display && adapter_active && running_sender && wait);
    assert(lv_timer_get_paused(display->refr_timer));
    draw_calls++;last_pixels=pixels;last_x=x;last_y=y;last_width=x2-x;last_rows=y2-y;
    return dma_fail?ESP_FAIL:ESP_OK;
}

#include "bsp_direct_under_test.h"

static void reset_sender_creation(void)
{
    assert(!bsp_display_direct_active_get());
    s_direct_task=NULL;request_sem=NULL;done_sem=NULL;
    semaphore_fail=task_fail=false;
}
int main(void)
{
    lv_init();
    test_display=lv_display_create(466,466);s_bsp_display=test_display;
    assert(test_display && test_display->refr_timer);
    _Alignas(64) static uint8_t first_data[30720],second_data[30720];
    lv_display_set_color_format(test_display,LV_COLOR_FORMAT_RGB565_SWAPPED);
    lv_display_set_buffers(test_display,first_data,second_data,sizeof(first_data),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_timer_resume(test_display->refr_timer);
    lv_draw_buf_t *first=test_display->buf_1,*second=test_display->buf_2;
    assert(bsp_display_direct_round_get(test_display));
    assert(bsp_display_direct_begin(NULL)==ESP_ERR_INVALID_ARG);
    lv_display_t *foreign=lv_display_create(466,466);
    assert(bsp_display_direct_begin(foreign)==ESP_ERR_NOT_SUPPORTED);lv_display_delete(foreign);
    test_display->buf_2=NULL;
    assert(bsp_display_direct_begin(test_display)==ESP_ERR_NOT_SUPPORTED);
    assert(!lv_timer_get_paused(test_display->refr_timer));test_display->buf_2=second;
    semaphore_fail=true;
    assert(bsp_display_direct_begin(test_display)==ESP_ERR_NO_MEM);
    assert(!lv_timer_get_paused(test_display->refr_timer));reset_sender_creation();
    task_fail=true;
    assert(bsp_display_direct_begin(test_display)==ESP_ERR_NO_MEM);
    assert(!lv_timer_get_paused(test_display->refr_timer));reset_sender_creation();
    begin_fail=true;
    assert(bsp_display_direct_begin(test_display)==ESP_FAIL);
    assert(!bsp_display_direct_active_get() && !lv_timer_get_paused(test_display->refr_timer));
    lv_timer_pause(test_display->refr_timer);
    assert(bsp_display_direct_begin(test_display)==ESP_FAIL);
    assert(lv_timer_get_paused(test_display->refr_timer));
    begin_fail=false;lv_timer_resume(test_display->refr_timer);
    test_display->flushing=1;
    assert(bsp_display_direct_begin(test_display)==ESP_OK && delay_calls==1);
    assert(test_display->buf_1==first && test_display->buf_2==second);
    assert(lv_timer_get_paused(test_display->refr_timer));
    void *a,*b;uint32_t bytes;
    assert(bsp_display_direct_buffers_get(test_display,&a,&b,&bytes)==ESP_OK);
    assert(a==first_data && b==second_data && bytes==30720);
    assert(bsp_display_direct_begin(test_display)==ESP_OK);
    assert(bsp_display_direct_submit(test_display,1,0,20,2,a,false)==ESP_ERR_INVALID_ARG);
    assert(bsp_display_direct_submit(test_display,0,0,466,34,a,false)==ESP_ERR_INVALID_ARG);
    assert(bsp_display_direct_submit(test_display,460,0,8,2,a,false)==ESP_ERR_INVALID_ARG);
    assert(bsp_display_direct_submit(test_display,20,32,40,16,a,false)==ESP_OK);
    assert(draw_calls==0);
    assert(bsp_display_direct_submit(test_display,20,48,40,16,b,true)==ESP_ERR_INVALID_STATE);
    assert(bsp_display_direct_wait(test_display)==ESP_OK);
    assert(draw_calls==1 && last_pixels==a && last_x==20 && last_y==32 && last_width==40 && last_rows==16);
    assert(bsp_display_direct_wait(test_display)==ESP_OK && done_waits==1);
    assert(bsp_display_direct_submit(test_display,20,48,40,16,b,true)==ESP_OK);
    end_fail=true;
    assert(bsp_display_direct_end(test_display)==ESP_FAIL);
    assert(draw_calls==2 && bsp_display_direct_active_get() && lv_timer_get_paused(test_display->refr_timer));
    end_fail=false;
    assert(bsp_display_direct_end(test_display)==ESP_OK);
    assert(!lv_timer_get_paused(test_display->refr_timer));
    assert(bsp_display_direct_buffers_get(test_display,&a,&b,&bytes)==ESP_ERR_INVALID_STATE);
    assert(a==NULL && b==NULL && bytes==0);
    lv_timer_pause(test_display->refr_timer);
    assert(bsp_display_direct_begin(test_display)==ESP_OK);
    assert(bsp_display_direct_blit(test_display,0,2,first_data,true)==ESP_OK);
    assert(last_width==466);
    assert(bsp_display_direct_end(test_display)==ESP_OK);
    assert(lv_timer_get_paused(test_display->refr_timer));
    lv_timer_resume(test_display->refr_timer);
    assert(bsp_display_direct_begin(test_display)==ESP_OK);
    assert(bsp_display_direct_submit(test_display,0,0,466,2,first_data,true)==ESP_OK);
    dma_fail=true;
    assert(bsp_display_direct_end(test_display)==ESP_FAIL);
    assert(!bsp_display_direct_active_get() && !adapter_active && !lv_timer_get_paused(test_display->refr_timer));
    assert(bsp_display_direct_end(test_display)==ESP_OK); /* owner 重试可幂等退出 */
    assert(bsp_display_direct_wait(test_display)==ESP_ERR_INVALID_STATE);
    dma_fail=false;
    second->data_size=15360;
    assert(bsp_display_direct_begin(test_display)==ESP_OK);
    assert(bsp_display_direct_buffers_get(test_display,&a,&b,&bytes)==ESP_OK && bytes==15360);
    assert(bsp_display_direct_submit(test_display,0,0,466,32,a,true)==ESP_ERR_INVALID_ARG);
    assert(bsp_display_direct_submit(test_display,0,0,466,16,b,true)==ESP_OK);
    assert(bsp_display_direct_end(test_display)==ESP_OK);
    second->data_size=30720;
    lv_display_delete(test_display);lv_deinit();
    puts("BSP direct buffer ownership tests passed");return 0;
}
