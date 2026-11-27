#include "svc_apps_state.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <stdlib.h>
#include <string.h>

#if CONFIG_TINYRT_PERFORMANCE
static const char *TAG = "svc_apps";
#endif

/* 缓存、UI 与队列分别持有引用；lock 只保护缓存元数据，释放放在锁外。 */
enum { COVER_CACHE_LIMIT = 6, COVER_CACHE_MAX_BYTES = 400 * 1024 };
static svc_apps_cover_t *svc_apps_cover_cache[COVER_CACHE_LIMIT];
static unsigned svc_apps_cover_cache_count;
static uint32_t svc_apps_cover_cache_bytes;

static bool svc_apps_cover_identity_equal(const tinyrt_package_id_t *a, const tinyrt_package_id_t *b) {
    return a->version == b->version &&
           strncmp(a->app_id, b->app_id, sizeof(a->app_id)) == 0 &&
           memcmp(a->sha256, b->sha256, sizeof(a->sha256)) == 0;
}

static svc_apps_cover_t *svc_apps_cover_cache_remove_locked(unsigned index) {
    svc_apps_cover_t *c = svc_apps_cover_cache[index];
    svc_apps_cover_cache_bytes -= c->bytes;
    --svc_apps_cover_cache_count;
    memmove(&svc_apps_cover_cache[index], &svc_apps_cover_cache[index + 1],
            (svc_apps_cover_cache_count - index) * sizeof(svc_apps_cover_cache[0]));
    return c;
}

static svc_apps_cover_t *svc_apps_cover_cache_get(const tinyrt_package_id_t *id, uint16_t edge) {
    svc_apps_cover_t *found = NULL;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    for (unsigned i = 0; i < svc_apps_cover_cache_count; ++i) {
        svc_apps_cover_t *c = svc_apps_cover_cache[i];
        if (c->edge != edge || !svc_apps_cover_identity_equal(&c->app, id)) continue;
        found = svc_apps_cover_cache_remove_locked(i);
        svc_apps_cover_cache[svc_apps_cover_cache_count++] = found;
        svc_apps_cover_cache_bytes += found->bytes;
        atomic_fetch_add(&found->refs, 1);
        break;
    }
    xSemaphoreGive(svc_apps_lock);
    return found;
}

static void svc_apps_cover_cache_store(svc_apps_cover_t *c) {
    if (c->result != TINYRT_OK || c->bytes > COVER_CACHE_MAX_BYTES) return;
    svc_apps_cover_t *removed[COVER_CACHE_LIMIT];
    unsigned count = 0;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    /* Concurrent cold requests may finish independently; keep only one copy. */
    for (unsigned i = 0; i < svc_apps_cover_cache_count; ++i) {
        if (svc_apps_cover_cache[i]->edge == c->edge && svc_apps_cover_identity_equal(&svc_apps_cover_cache[i]->app, &c->app)) {
            xSemaphoreGive(svc_apps_lock);
            return;
        }
    }
    while (svc_apps_cover_cache_count && (svc_apps_cover_cache_count == COVER_CACHE_LIMIT ||
            svc_apps_cover_cache_bytes + c->bytes > COVER_CACHE_MAX_BYTES))
        removed[count++] = svc_apps_cover_cache_remove_locked(0);
    atomic_fetch_add(&c->refs, 1);
    svc_apps_cover_cache[svc_apps_cover_cache_count++] = c;
    svc_apps_cover_cache_bytes += c->bytes;
    xSemaphoreGive(svc_apps_lock);
    for (unsigned i = 0; i < count; ++i) svc_apps_cover_release(removed[i]);
}

void svc_apps_cover_cache_invalidate(const tinyrt_package_id_t *id) {
    svc_apps_cover_t *removed[COVER_CACHE_LIMIT];
    unsigned count = 0;
    xSemaphoreTake(svc_apps_lock, portMAX_DELAY);
    for (unsigned i = 0; i < svc_apps_cover_cache_count;) {
        if (svc_apps_cover_identity_equal(&svc_apps_cover_cache[i]->app, id))
            removed[count++] = svc_apps_cover_cache_remove_locked(i);
        else ++i;
    }
    xSemaphoreGive(svc_apps_lock);
    for (unsigned i = 0; i < count; ++i) svc_apps_cover_release(removed[i]);
}

void svc_apps_cover_load_owner(svc_apps_cover_t *c) {
#if CONFIG_TINYRT_PERFORMANCE
    int64_t svc_apps_started=esp_timer_get_time();
#endif
    tinyrt_package_cover_t meta;c->result=tinyrt_manager_cover_query(svc_apps_manager,&c->app,&meta);
    c->bytes=(uint32_t)c->edge*c->edge*2u;
    if(c->result==TINYRT_OK&&meta.codec!=TINYRT_COVER_CODEC_RGB565LE_TWO_SIZES)c->result=TINYRT_CORRUPT;
    if(c->result==TINYRT_OK){c->pixels=heap_caps_malloc(c->bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(!c->pixels)c->result=TINYRT_NO_MEMORY;}
    uint32_t source=c->edge==210?32u:88232u;
    for(uint32_t offset=0;c->result==TINYRT_OK&&offset<c->bytes;) {
        uint32_t count=c->bytes-offset;if(count>4096)count=4096;
        c->result=tinyrt_manager_cover_read(svc_apps_manager,&c->app,source+offset,c->pixels+offset,count);offset+=count;
    }
    atomic_store_explicit(&c->ready,true,memory_order_release);
    svc_apps_cover_cache_store(c);
#if CONFIG_TINYRT_PERFORMANCE
    ESP_LOGI(TAG,"COVER_PERF edge=%u bytes=%lu load_us=%lld status=%d",
             (unsigned)c->edge,(unsigned long)c->bytes,
             (long long)(esp_timer_get_time()-svc_apps_started),(int)c->result);
#endif
}

svc_apps_cover_t *svc_apps_cover_request(const tinyrt_package_id_t *id,uint16_t edge) {
    if(!id||!svc_apps_queue||!svc_apps_lock||(edge!=210&&edge!=150))return NULL;
    svc_apps_cover_t *c=svc_apps_cover_cache_get(id,edge);if(c)return c;
    c=calloc(1,sizeof(*c));if(!c)return NULL;
    atomic_init(&c->refs,2);atomic_init(&c->ready,false);c->app=*id;c->edge=edge;
    svc_apps_request_t *r=svc_apps_request_new(CMD_COVER_LOAD,NULL,0,false);
    if(r){r->cover=c;if(xQueueSend(svc_apps_queue,&r,0)==pdTRUE)return c;svc_apps_release(r);}
    svc_apps_cover_release(c);svc_apps_cover_release(c);return NULL;
}

esp_err_t svc_apps_cover_status_get(const svc_apps_cover_t *c,svc_apps_cover_status_t *out) {
    if(!c||!out)return ESP_ERR_INVALID_ARG;
    memset(out,0,sizeof(*out));out->pending=!atomic_load_explicit(&c->ready,memory_order_acquire);
    if(!out->pending){out->result=c->result;out->pixels=c->result==TINYRT_OK?c->pixels:NULL;out->bytes=c->bytes;out->width=out->height=c->edge;}
    return ESP_OK;
}

void svc_apps_cover_release(svc_apps_cover_t *c) {
    if(c&&atomic_fetch_sub(&c->refs,1)==1){if(c->pixels)heap_caps_free(c->pixels);free(c);}
}
