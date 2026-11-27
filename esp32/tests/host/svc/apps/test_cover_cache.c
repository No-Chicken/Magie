#include "svc_apps_state.h"
#include "esp_heap_caps.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static int reads,loads,fail_read,live,held;
static size_t live_bytes;
BaseType_t xSemaphoreTake(SemaphoreHandle_t l,TickType_t t){(void)l;(void)t;assert(!held);held=1;return pdTRUE;}
BaseType_t xSemaphoreGive(SemaphoreHandle_t l){(void)l;assert(held);held=0;return pdTRUE;}
void *heap_caps_malloc(size_t n,unsigned caps){
 (void)caps;assert(!held);
 size_t *allocation=malloc(sizeof(*allocation)+n);
 assert(allocation);*allocation=n;live++;live_bytes+=n;
 return allocation+1;
}
void heap_caps_free(void *p){
 assert(!held);size_t *allocation=(size_t *)p-1;
 live--;live_bytes-=*allocation;free(allocation);
}
tinyrt_status_t tinyrt_manager_cover_query(tinyrt_manager_t*m,const tinyrt_package_id_t*id,tinyrt_package_cover_t*meta){(void)m;(void)id;assert(!held);loads++;meta->codec=TINYRT_COVER_CODEC_RGB565LE_TWO_SIZES;return TINYRT_OK;}
tinyrt_status_t tinyrt_manager_cover_read(tinyrt_manager_t*m,const tinyrt_package_id_t*id,uint32_t offset,void*out,uint32_t n){(void)m;(void)id;(void)offset;assert(!held);reads++;memset(out,0x5a,n);return fail_read?TINYRT_IO_ERROR:TINYRT_OK;}
static svc_apps_request_t *pending;
static bool defer_load;
svc_apps_request_t *svc_apps_request_new(uint32_t kind,const void*data,uint32_t length,bool wait){(void)kind;(void)data;(void)length;(void)wait;return calloc(1,sizeof(svc_apps_request_t));}
void svc_apps_release(svc_apps_request_t*r){free(r);}
static void drain(void){svc_apps_cover_load_owner(pending->cover);svc_apps_cover_release(pending->cover);svc_apps_release(pending);pending=NULL;}
BaseType_t xQueueSend(QueueHandle_t q,const void*item,TickType_t wait){svc_apps_request_t *const *r=item;(void)q;(void)wait;assert(!pending);pending=*r;if(!defer_load)drain();return pdTRUE;}

static void invalidate_versions(tinyrt_package_id_t id, uint32_t last){
 for(id.version=1;id.version<=last;++id.version)svc_apps_cover_cache_invalidate(&id);
}

int main(void){
 svc_apps_lock=svc_apps_queue=(void*)1;
 tinyrt_package_id_t id={.app_id="a",.version=1};
 svc_apps_cover_t *a=svc_apps_cover_request(&id,210);assert(a&&a->result==0);svc_apps_cover_release(a);
 int before=loads;
 a=svc_apps_cover_request(&id,210);assert(a&&loads==before); /* reentry must avoid Flash */
 svc_apps_cover_t *b=svc_apps_cover_request(&id,150);assert(b&&b!=a&&loads==before+1);svc_apps_cover_release(b);
 id.version++;b=svc_apps_cover_request(&id,210);assert(b&&b!=a);svc_apps_cover_release(b);
 id.sha256[0]=1;b=svc_apps_cover_request(&id,210);assert(b&&b!=a);svc_apps_cover_release(b);
 for(int i=0;i<12;i++){id.version++;b=svc_apps_cover_request(&id,210);assert(b);svc_apps_cover_release(b);}
 assert(a->pixels[0]==0x5a); /* eviction must preserve live UI handles */
 assert(live<=5); /* at most four 210px cache entries plus pinned a */
 svc_apps_cover_release(a);
 fail_read=1;id.version++;b=svc_apps_cover_request(&id,150);assert(b&&b->result!=0);svc_apps_cover_release(b);
 fail_read=0;before=loads;b=svc_apps_cover_request(&id,150);assert(b&&b->result==0&&loads==before+1);svc_apps_cover_release(b);

 svc_apps_cover_cache_invalidate(&id);before=loads;
 b=svc_apps_cover_request(&id,150);assert(b&&loads==before+1);svc_apps_cover_release(b);
 assert(live_bytes<=400u*1024u&&live<=6);
 /* A duplicate successful load must not consume another cache slot. */
 int count=live;
 b=calloc(1,sizeof(*b));atomic_init(&b->refs,1);atomic_init(&b->ready,false);b->app=id;b->edge=150;
 svc_apps_cover_load_owner(b);svc_apps_cover_release(b);assert(live==count);
 invalidate_versions(id,id.version);
 assert(live==0);
 /* Six small entries exercise the count limit independently of byte limit. */
 for(int i=1;i<=6;i++){id.version=i;b=svc_apps_cover_request(&id,150);svc_apps_cover_release(b);}
 assert(live==6);
 id.version=1;before=loads;b=svc_apps_cover_request(&id,150);svc_apps_cover_release(b);assert(loads==before);
 id.version=7;b=svc_apps_cover_request(&id,150);svc_apps_cover_release(b);
 id.version=1;before=loads;b=svc_apps_cover_request(&id,150);svc_apps_cover_release(b);assert(loads==before);
 id.version=2;b=svc_apps_cover_request(&id,150);svc_apps_cover_release(b);assert(loads==before+1);
 /* A page can close before Flash work finishes; worker ownership survives. */
 defer_load=true;id.version=100;b=svc_apps_cover_request(&id,210);
 assert(b&&!atomic_load(&b->ready));svc_apps_cover_release(b);drain();defer_load=false;
 before=loads;b=svc_apps_cover_request(&id,210);assert(b&&loads==before);svc_apps_cover_release(b);
 svc_apps_cover_cache_invalidate(&id);
 invalidate_versions(id,7);
 assert(live==0);
return 0;}
