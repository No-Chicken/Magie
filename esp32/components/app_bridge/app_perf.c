#include "app_perf.h"
#if CONFIG_TINYRT_PERFORMANCE
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <stdlib.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <string.h>
/* Bounded histograms: reported quantiles are bucket upper bounds, not exact
 * samples. No allocation/logging on the rendering or guest execution paths. */
#define BUCKETS 311
typedef struct {
    uint32_t histogram[BUCKETS], count, maximum;
    uint64_t total_us, bytes;
} timing_t;
typedef struct {
    timing_t timings[APP_PERF_TIMING_COUNT];
    uint32_t published, acquired, superseded;
    uint32_t scratch_internal,scratch_psram,scratch_direct,scratch_internal_16,scratch_internal_8;
    uint64_t guest_pixels;
} counters_t;
static counters_t *active, *reporting;
static bool initialization_attempted;
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t reporter;
static unsigned bucket(uint32_t us) {
    if(us<10000) return us/100;
    if(us<100000) return 100+(us-10000)/1000;
    if(us<1000000) return 190+(us-100000)/10000;
    if(us<4000000) return 280+(us-1000000)/100000;
    return 310;
}
static uint32_t upper(unsigned b) {
    if(b<100) return (b+1)*100;
    if(b<190) return 10000+(b-99)*1000;
    if(b<280) return 100000+(b-189)*10000;
    if(b<310) return 1000000+(b-279)*100000;
    return UINT32_MAX;
}
static uint32_t quantile(const timing_t *t,unsigned percent) {
    if(!t->count) return 0;
    uint32_t need=(t->count*percent+99)/100, sum=0;
    for(unsigned i=0;i<BUCKETS;i++){
        sum+=t->histogram[i];if(sum>=need)return upper(i);
    }
    return 0;
}
int64_t app_perf_now(void) { return esp_timer_get_time(); }
void app_perf_sample(app_perf_timing_t kind,int64_t started,uint32_t bytes) {
    if(kind>=APP_PERF_TIMING_COUNT)return;
    int64_t delta=esp_timer_get_time()-started;
    uint32_t us=delta<0?0:delta>UINT32_MAX?UINT32_MAX:(uint32_t)delta;
    portENTER_CRITICAL(&mux);
    if(!active) { portEXIT_CRITICAL(&mux);return; }
    timing_t *t=&active->timings[kind];
    t->count++;t->histogram[bucket(us)]++;t->total_us+=us;t->bytes+=bytes;
    if(us>t->maximum)t->maximum=us;
    portEXIT_CRITICAL(&mux);
}
void app_perf_count(app_perf_count_t kind,uint32_t bytes) {
    portENTER_CRITICAL(&mux);
    if(!active) { portEXIT_CRITICAL(&mux);return; }
    if(kind==APP_PERF_PUBLISH){active->published++;active->guest_pixels+=bytes;}
    else if(kind==APP_PERF_ACQUIRE)active->acquired++;
    else if(kind==APP_PERF_SUPERSEDE)active->superseded++;
    else if(kind==APP_PERF_SCRATCH_INTERNAL)active->scratch_internal++;
    else if(kind==APP_PERF_SCRATCH_INTERNAL_16){active->scratch_internal++;active->scratch_internal_16++;}
    else if(kind==APP_PERF_SCRATCH_INTERNAL_8){active->scratch_internal++;active->scratch_internal_8++;}
    else if(kind==APP_PERF_SCRATCH_PSRAM)active->scratch_psram++;
    else if(kind==APP_PERF_SCRATCH_DIRECT)active->scratch_direct++;
    portEXIT_CRITICAL(&mux);
}
static void report_task(void *unused) {
    (void)unused;int64_t previous=esp_timer_get_time();
    for(;;){
        vTaskDelay(pdMS_TO_TICKS(10000));
        int64_t current=esp_timer_get_time(),elapsed=current-previous;previous=current;
        /* 清空上次报告池在锁外完成；锁内仅交换指针，避免 PSRAM 大块复制关中断。 */
        memset(reporting,0,sizeof(*reporting));
        portENTER_CRITICAL(&mux);
        counters_t *previous=active;active=reporting;reporting=previous;
        portEXIT_CRITICAL(&mux);
        if(!reporting->published&&!reporting->timings[APP_PERF_CALLBACK].count)continue;
        ESP_LOGI("APP_PERF","window_us=%" PRId64 " published=%lu acquired=%lu superseded=%lu guest_pixel_bytes=%" PRIu64 " handoff_copy_bytes=0 handoff_copy_us=0",
                 elapsed,(unsigned long)reporting->published,(unsigned long)reporting->acquired,
                 (unsigned long)reporting->superseded,reporting->guest_pixels);
        ESP_LOGI("APP_PERF","scratch_internal=%lu scratch_psram=%lu scratch_direct=%lu scratch_internal_16=%lu scratch_internal_8=%lu",
                 (unsigned long)reporting->scratch_internal,(unsigned long)reporting->scratch_psram,
                 (unsigned long)reporting->scratch_direct,(unsigned long)reporting->scratch_internal_16,(unsigned long)reporting->scratch_internal_8);
        static const char *names[]={"callback","draw","command_cache","diagnostic_copy","publish_lock_wait","ready_to_acquire","native_strip","acquire_lock_wait","direct_raster","direct_transfer","direct_core","direct_hud","direct_pack"};
        for(unsigned i=0;i<APP_PERF_TIMING_COUNT;i++){
            const timing_t *t=&reporting->timings[i];
            ESP_LOGI("APP_PERF","kind=%s n=%lu total_us=%" PRIu64 " p50_upper_us=%lu p95_upper_us=%lu max_us=%lu bytes=%" PRIu64,
                names[i],(unsigned long)t->count,t->total_us,(unsigned long)quantile(t,50),
                (unsigned long)quantile(t,95),(unsigned long)t->maximum,t->bytes);
        }
    }
}
void app_perf_init(void) {
    portENTER_CRITICAL(&mux);
    if(initialization_attempted) { portEXIT_CRITICAL(&mux);return; }
    initialization_attempted=true;
    portEXIT_CRITICAL(&mux);
    /* 统计池只使用 PSRAM，不能争抢 BLE 和显示 DMA 的内部连续内存。 */
    counters_t *pool=heap_caps_calloc(2,sizeof(counters_t),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!pool) { ESP_LOGW("APP_PERF","PSRAM counters unavailable; statistics disabled");return; }
    portENTER_CRITICAL(&mux);
    active=pool;reporting=pool+1;
    portEXIT_CRITICAL(&mux);
    /* The reporter formats RAM counters in task context. It owns no flash or radio operations. */
    if(xTaskCreateWithCaps(report_task,"app_perf",4096,NULL,2,&reporter,
                           MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)!=pdPASS &&
       xTaskCreate(report_task,"app_perf",4096,NULL,2,&reporter)!=pdPASS) {
        portENTER_CRITICAL(&mux);active=reporting=NULL;portEXIT_CRITICAL(&mux);
        free(pool);ESP_LOGW("APP_PERF","reporter unavailable; statistics disabled");
    }
}
#endif
