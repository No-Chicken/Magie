/* Real ESP_PLATFORM frame bridge; allocator failures cover every pool slot. */
#undef calloc
#undef free
#include "app_frame.h"
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned checks,caps_calls,default_calls,frees,mutex_calls,live;
static unsigned fail_at;
static int fail_mutex;
static void *allocated[3],*scratch_pointers[8];
static size_t scratch_sizes[8];
#define CHECK(c) do{checks++;if(!(c)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c);exit(1);}}while(0)
void *frame_test_calloc(size_t n,size_t s){default_calls++;return calloc(n,s);}
void frame_test_free(void *p){
    if(p){unsigned i;for(i=0;i<3;i++)if(allocated[i]==p)break;
        if(i<3){allocated[i]=NULL;frees++;live--;}
        else {for(i=0;i<8;i++)if(scratch_pointers[i]==p)break;CHECK(i<8);scratch_pointers[i]=NULL;}}free(p);
}
void *heap_caps_calloc(size_t n,size_t s,uint32_t caps){
    caps_calls++;CHECK(n==1&&s==sizeof(tinyrt_frame_t));
    CHECK(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(fail_at==caps_calls)return NULL;
    unsigned i;for(i=0;i<3;i++)if(!allocated[i])break;CHECK(i<3);
    allocated[i]=calloc(n,s);if(allocated[i])live++;return allocated[i];
}
static size_t scratch_free,scratch_largest;
static unsigned scratch_internal_calls,scratch_psram_calls;
static int scratch_internal_fail,scratch_psram_fail;
static size_t scratch_internal_fail_above,scratch_last_size;
size_t heap_caps_get_free_size(uint32_t caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));return scratch_free;}
size_t heap_caps_get_largest_free_block(uint32_t caps){CHECK(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));return scratch_largest;}
size_t heap_caps_get_allocated_size(void *ptr){
 for(unsigned i=0;i<8;i++)if(scratch_pointers[i]==ptr)return scratch_sizes[i];
 CHECK(0);return 0;
}
void *heap_caps_malloc(size_t size,uint32_t caps){
 scratch_last_size=size;void *p;
 if(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)){scratch_internal_calls++;p=(scratch_internal_fail || (scratch_internal_fail_above&&size>scratch_internal_fail_above))?NULL:malloc(size);}
 else {CHECK(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));scratch_psram_calls++;p=scratch_psram_fail?NULL:malloc(size);}
 if(p){unsigned i;for(i=0;i<8;i++)if(!scratch_pointers[i])break;CHECK(i<8);scratch_pointers[i]=p;scratch_sizes[i]=size;}
 return p;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void){mutex_calls++;return fail_mutex?NULL:(void *)1;}
int xSemaphoreTake(SemaphoreHandle_t m,TickType_t ticks){(void)ticks;CHECK(m==(void *)1);return 1;}
int xSemaphoreGive(SemaphoreHandle_t m){CHECK(m==(void *)1);return 1;}
void vSemaphoreDelete(SemaphoreHandle_t m){CHECK(m==(void *)1);}
int main(int argc,char **argv){
    CHECK(argc==2);
    /* Threshold, fragmentation and race failure independently exercise fallbacks. */
    app_frame_scratch_status_t stats;
    app_frame_scratch_status_get(&stats);CHECK(stats.max_rows==16 && stats.active_bytes==0);
    CHECK(app_frame_scratch_max_rows_set(32)==ESP_OK);
    void *scratch;size_t scratch_bytes=466u*32u*2u;
    scratch_free=scratch_bytes+16384u;scratch_largest=scratch_bytes;
    scratch=app_frame_scratch_alloc(scratch_bytes);CHECK(scratch&&scratch_internal_calls==1&&scratch_psram_calls==0);app_frame_scratch_free(scratch);
    scratch_free--;scratch=app_frame_scratch_alloc(scratch_bytes);
    CHECK(scratch&&scratch_internal_calls==1&&scratch_psram_calls==1);app_frame_scratch_free(scratch);
    scratch_free++;scratch_largest--;scratch=app_frame_scratch_alloc(scratch_bytes);
    CHECK(scratch&&scratch_internal_calls==1&&scratch_psram_calls==2);app_frame_scratch_free(scratch);
    scratch_largest++;scratch_internal_fail=1;scratch=app_frame_scratch_alloc(scratch_bytes);
    CHECK(scratch&&scratch_internal_calls==2&&scratch_psram_calls==3);app_frame_scratch_free(scratch);
    scratch_psram_fail=1;CHECK(app_frame_scratch_alloc(scratch_bytes)==NULL);

    uint32_t rows=0;
    scratch_internal_calls=scratch_psram_calls=0;scratch_internal_fail=scratch_psram_fail=0;
    scratch_free=62000;scratch_largest=scratch_bytes;
    scratch=app_frame_scratch_alloc_rows(932,&rows);
    CHECK(scratch&&rows==32&&scratch_last_size==scratch_bytes&&scratch_internal_calls==1);app_frame_scratch_free(scratch);
    /* BLE/font fragmentation can leave room for 16 CPU rows but not 32. */
    scratch_largest=27000;
    scratch=app_frame_scratch_alloc_rows(932,&rows);
    CHECK(scratch&&rows==16&&scratch_last_size==scratch_bytes/2&&scratch_internal_calls==2&&scratch_psram_calls==0);app_frame_scratch_free(scratch);
    scratch_largest=11776;
    scratch=app_frame_scratch_alloc_rows(932,&rows);
    CHECK(scratch&&rows==8&&scratch_last_size==scratch_bytes/4&&scratch_internal_calls==3&&scratch_psram_calls==0);app_frame_scratch_free(scratch);
    scratch_free=scratch_bytes/4+16383;

    scratch=app_frame_scratch_alloc_rows(932,&rows);
    CHECK(scratch&&rows==32&&scratch_last_size==scratch_bytes&&scratch_psram_calls==1);app_frame_scratch_free(scratch);
    /* A failed eligible 32-row allocation still permits a 16-row attempt. */
    scratch_free=62000;scratch_largest=scratch_bytes;scratch_internal_fail_above=scratch_bytes/2;
    scratch=app_frame_scratch_alloc_rows(932,&rows);
    CHECK(scratch&&rows==16&&scratch_last_size==scratch_bytes/2&&scratch_internal_calls==5);app_frame_scratch_free(scratch);
    scratch_internal_fail=1;scratch_psram_fail=1;
    CHECK(app_frame_scratch_alloc_rows(932,&rows)==NULL&&rows==32);
    CHECK(app_frame_scratch_alloc_rows(UINT32_MAX,&rows)==NULL);
    CHECK(app_frame_scratch_alloc_rows(932,NULL)==NULL);

    app_frame_scratch_status_get(&stats);
    CHECK(stats.active_bytes==0 && stats.active_allocations==0 && stats.allocations==stats.frees);
    CHECK(stats.peak_bytes==scratch_bytes && stats.before_free==scratch_free && stats.released_largest==scratch_largest);
    scratch_internal_fail=scratch_psram_fail=0;
    CHECK(app_frame_scratch_max_rows_set(16)==ESP_OK);
    scratch=app_frame_scratch_alloc_rows(932,&rows);CHECK(scratch&&rows==16);
    app_frame_scratch_status_get(&stats);CHECK(stats.active_allocations==1 && stats.active_bytes==932u*16);
    CHECK(app_frame_scratch_max_rows_set(8)==ESP_OK);
    void *second=app_frame_scratch_alloc_rows(932,&rows);CHECK(second&&rows==8);
    app_frame_scratch_status_get(&stats);CHECK(stats.active_allocations==2 && stats.active_bytes==932u*24);
    app_frame_scratch_free(scratch);app_frame_scratch_free(second);app_frame_scratch_free(NULL);
    CHECK(app_frame_scratch_max_rows_set(12)==ESP_ERR_INVALID_ARG);
    app_frame_scratch_status_get(&stats);CHECK(stats.max_rows==8 && stats.active_bytes==0 && stats.allocations==stats.frees);
    scratch_internal_fail=1;
    scratch=app_frame_scratch_alloc_rows(932,&rows);CHECK(scratch&&rows==8&&scratch_last_size==932u*8);app_frame_scratch_free(scratch);
    CHECK(app_frame_scratch_max_rows_set(32)==ESP_OK);

    if(!strcmp(argv[1],"alloc-fail")){
        for(unsigned slot=1;slot<=3;slot++){
            unsigned calls=caps_calls, released=frees;
            fail_at=calls+slot;CHECK(app_frame_init()==ESP_ERR_NO_MEM);
            CHECK(caps_calls==calls+slot&&live==0&&frees==released+slot-1);
            CHECK(mutex_calls==0&&default_calls==0);
        }
        fail_at=0;
    }else if(!strcmp(argv[1],"mutex-fail")){
        fail_mutex=1;CHECK(app_frame_init()==ESP_ERR_NO_MEM);
        CHECK(caps_calls==3&&default_calls==0&&mutex_calls==1&&live==0&&frees==3);
        fail_mutex=0;
    }else CHECK(!strcmp(argv[1],"success"));
    CHECK(app_frame_init()==ESP_OK&&live==3&&default_calls==0);
    for(unsigned j=0;j<3;j++)for(size_t i=0;i<sizeof(tinyrt_frame_t);i++)
        CHECK(((const unsigned char *)allocated[j])[i]==0);
    unsigned previous=caps_calls;CHECK(app_frame_init()==ESP_OK&&caps_calls==previous);
    tinyrt_frame_t input={0},output={0};uint32_t sequence=0;
    input.count=1;input.commands[0].kind=TINYRT_DRAW_CLEAR;input.commands[0].rgb=0x123456;
    app_frame_publish(7,&input);CHECK(app_frame_get(7,0,&output,&sequence)==ESP_OK);
    CHECK(output.count==1&&output.commands[0].rgb==0x123456&&sequence!=0);
    CHECK(app_frame_deinit()==ESP_OK&&live==0);
    printf("FRAME_ALLOC %s checks=%u default_allocations=%u PASS\n",argv[1],checks,default_calls);
    return 0;
}
