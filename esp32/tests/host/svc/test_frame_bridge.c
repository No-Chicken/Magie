/* Links the production frame bridge unchanged; mutex double detects recursive
 * locking and permits deterministic owner/sequence/deep-copy verification. */
#include "app_frame.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned checks;
static int depth;
static void *gfx_alloc(unsigned int size){return malloc(size);}
#define CHECK(c) do{checks++;if(!(c)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c);exit(1);}}while(0)
SemaphoreHandle_t xSemaphoreCreateMutex(void){return (void *)1;}
int xSemaphoreTake(SemaphoreHandle_t mutex,TickType_t ticks){(void)ticks;CHECK(mutex==(void *)1&&depth==0);depth=1;return 1;}
int xSemaphoreGive(SemaphoreHandle_t mutex){CHECK(mutex==(void *)1&&depth==1);depth=0;return 1;}
void vSemaphoreDelete(SemaphoreHandle_t mutex){CHECK(mutex==(void *)1&&depth==0);}
int main(void){
 static tinyrt_frame_t input,output;uint32_t seq=99;
 CHECK(app_frame_get(1,0,&output,&seq)==ESP_ERR_INVALID_ARG);
 CHECK(app_frame_init()==ESP_OK);CHECK(app_frame_init()==ESP_OK);
 CHECK(app_frame_get(1,0,&output,&seq)==ESP_ERR_NOT_FOUND&&seq==99);
 input.count=2;input.commands[0].kind=TINYRT_DRAW_CLEAR;input.commands[0].rgb=0x123456;
 input.commands[1].kind=TINYRT_DRAW_TEXT;memcpy(input.commands[1].text,"owned text",11);
 app_frame_publish(1,&input);memset(&input,0,sizeof(input));
 memset(&output,0xa5,sizeof(output));output.gfx_resources=NULL;
 CHECK(app_frame_get(1,0,&output,&seq)==ESP_OK&&seq!=0);
 CHECK(output.count==2&&output.commands[0].rgb==0x123456&&!strcmp(output.commands[1].text,"owned text"));
 /* Only active commands belong to a snapshot. Unused PSRAM must not be copied. */
 CHECK(output.commands[2].kind==0xa5a5a5a5u && output.pixels[0]==0xa5);
 uint32_t first=seq;output.commands[1].text[0]='X';
 CHECK(app_frame_get(1,0,&output,&seq)==ESP_OK&&!strcmp(output.commands[1].text,"owned text"));
 CHECK(app_frame_get(1,first,&output,&seq)==ESP_ERR_NOT_FOUND&&seq==first);
 CHECK(app_frame_get(2,0,&output,&seq)==ESP_ERR_NOT_FOUND);
 input.count=1;input.commands[0].kind=TINYRT_DRAW_CLEAR;input.commands[0].rgb=0xff00;
 app_frame_publish(2,&input);
 CHECK(app_frame_get(1,0,&output,&seq)==ESP_ERR_NOT_FOUND);
 CHECK(app_frame_get(2,0,&output,&seq)==ESP_OK&&seq!=first&&output.commands[0].rgb==0xff00);
 app_frame_clear();CHECK(app_frame_get(2,0,&output,&seq)==ESP_ERR_NOT_FOUND);
 app_frame_publish(0,&input);CHECK(app_frame_get(2,0,&output,&seq)==ESP_ERR_NOT_FOUND);
 app_frame_publish(3,NULL);CHECK(app_frame_get(3,0,&output,&seq)==ESP_ERR_NOT_FOUND);
 CHECK(app_frame_get(3,0,NULL,&seq)==ESP_ERR_INVALID_ARG);
 CHECK(app_frame_get(3,0,&output,NULL)==ESP_ERR_INVALID_ARG);
 CHECK(app_frame_get(0,0,&output,&seq)==ESP_ERR_INVALID_ARG);
 input.pixel_bytes=4;input.pixels[0]=0xf8;input.pixels[3]=0x1f;
 app_frame_publish(4,&input);memset(input.pixels,0,4);
 CHECK(app_frame_get(4,0,&output,&seq)==ESP_OK&&output.pixel_bytes==4&&output.pixels[0]==0xf8&&output.pixels[3]==0x1f);
 uint32_t pixels_seq=seq;input.pixel_bytes=sizeof(input.pixels)+1;app_frame_publish(4,&input);
 CHECK(app_frame_get(4,pixels_seq,&output,&seq)==ESP_ERR_NOT_FOUND);
 tinyrt_frame_t *producer=app_frame_back();
 CHECK(producer);producer->count=1;producer->pixel_bytes=4;producer->pixels[0]=42;
 producer->commands[0].kind=TINYRT_DRAW_RGB565;
 const tinyrt_frame_t *published=producer;
 CHECK(app_frame_publish_swap(5,&producer)==ESP_OK&&producer!=published);
 app_frame_lease_t lease={0},other={0};
 CHECK(app_frame_acquire(5,0,&lease)==ESP_OK&&lease.frame==published);
 app_frame_lease_t stale=lease;
 CHECK(app_frame_acquire(5,0,&other)==ESP_ERR_INVALID_STATE);
 CHECK(app_frame_deinit()==ESP_ERR_INVALID_STATE);
 CHECK(app_frame_get(5,0,&output,&seq)==ESP_OK&&output.pixels[0]==42);
 /* Slow reader remains immutable while worker replaces every queued frame. */
 for(unsigned i=0;i<1000;i++){
   CHECK(producer!=lease.frame);
   producer->count=1;producer->pixel_bytes=4;producer->pixels[0]=(uint8_t)i;
   CHECK(app_frame_publish_swap(5,&producer)==ESP_OK);
   CHECK(lease.frame->pixels[0]==42);
 }
 CHECK(app_frame_notification_claim());CHECK(!app_frame_notification_claim());
 app_frame_notification_clear();CHECK(app_frame_notification_claim());
 app_frame_clear();CHECK(app_frame_get(5,0,&output,&seq)==ESP_ERR_NOT_FOUND);
 CHECK(lease.frame->pixels[0]==42);
 producer->count=1;producer->pixel_bytes=4;producer->pixels[0]=91;
 CHECK(app_frame_publish_swap(6,&producer)==ESP_OK);
 CHECK(app_frame_release(&lease)==ESP_OK&&!lease.frame);
 CHECK(app_frame_release(&stale)==ESP_ERR_INVALID_STATE);
 CHECK(app_frame_acquire(6,0,&lease)==ESP_OK&&lease.frame->pixels[0]==91);
 CHECK(app_frame_release(&stale)==ESP_ERR_INVALID_STATE);
 CHECK(app_frame_release(&lease)==ESP_OK);
 CHECK(app_frame_release(&lease)==ESP_ERR_INVALID_STATE);
 /* Full-scene supersession preserves pending physical damage. */
 producer->count=1;producer->commands[0].kind=TINYRT_DRAW_RASTER;
 producer->gfx_bytes=4;producer->gfx_flags=TINYRT_GFX_RECONSTRUCTIBLE;
 producer->damage_count=1;producer->damage[0]=(tinyrt_gfx_damage_t){1,2,3,4};
 CHECK(app_frame_publish_swap(6,&producer)==ESP_OK);
 producer->count=1;producer->commands[0].kind=TINYRT_DRAW_RASTER;
 producer->gfx_bytes=4;producer->gfx_flags=TINYRT_GFX_RECONSTRUCTIBLE;
 producer->damage_count=1;producer->damage[0]=(tinyrt_gfx_damage_t){20,30,2,2};
 CHECK(app_frame_publish_swap(6,&producer)==ESP_OK);
 CHECK(app_frame_acquire(6,0,&lease)==ESP_OK);
 CHECK(lease.frame->damage_count>0);
 int covered_a=0,covered_b=0;
 for(uint32_t i=0;i<lease.frame->damage_count;i++) {
   const tinyrt_gfx_damage_t *d=&lease.frame->damage[i];
   if(d->x<=1&&d->y<=2&&d->x+d->w>=4&&d->y+d->h>=6)covered_a=1;
   if(d->x<=20&&d->y<=30&&d->x+d->w>=22&&d->y+d->h>=32)covered_b=1;
 }
 CHECK(covered_a&&covered_b);CHECK(app_frame_release(&lease)==ESP_OK);
 /* Incremental paint cannot drop its undisplayed predecessor. */
 producer->count=1;producer->gfx_bytes=4;producer->gfx_flags=0;
 producer->damage_count=0;
 CHECK(app_frame_publish_swap(6,&producer)==ESP_OK);
 producer->count=1;producer->gfx_bytes=4;producer->gfx_flags=TINYRT_GFX_KEEP_PREVIOUS;
 const tinyrt_frame_t *blocked=producer;
 CHECK(app_frame_publish_swap(6,&producer)==ESP_ERR_INVALID_STATE&&producer==blocked);
 CHECK(app_frame_acquire(6,0,&lease)==ESP_OK);CHECK(app_frame_release(&lease)==ESP_OK);
 CHECK(app_frame_publish_swap(6,&producer)==ESP_OK);
 producer->count=1;producer->gfx_bytes=4;producer->gfx_flags=0;
 CHECK(app_frame_publish_swap(6,&producer)==ESP_ERR_INVALID_STATE);
 CHECK(app_frame_acquire(6,0,&lease)==ESP_OK);CHECK(app_frame_release(&lease)==ESP_OK);
 CHECK(app_frame_publish_swap(6,&producer)==ESP_OK);
 /* Diagnostic publication retains an immutable resource snapshot. */
 tinyrt_gfx_resources_t *resources=tinyrt_gfx_resources_create(gfx_alloc,free);
 CHECK(resources);
 uint16_t palette_color=0xf800;
 CHECK(tinyrt_gfx_palette_upload(&resources,0,1,1,&palette_color)==0);
 memset(&input,0,sizeof(input));input.count=1;input.commands[0].kind=TINYRT_DRAW_RASTER;
 tinyrt_gfx_grid_t grid={TINYRT_GFX_GRID,sizeof(grid)+4,0,0,1,1,1,1,0,0,0};
 memcpy(input.gfx_records,&grid,sizeof(grid));memset(input.gfx_records+sizeof(grid),0,4);input.gfx_records[sizeof(grid)]=1;
 input.gfx_bytes=sizeof(grid)+4;input.gfx_scale=1;input.gfx_resources=resources;
 app_frame_clear();app_frame_publish(6,&input);
 tinyrt_gfx_resources_release(resources);input.gfx_resources=NULL;
 CHECK(app_frame_acquire(6,0,&lease)==ESP_OK);
 uint16_t rendered=0;
 CHECK(tinyrt_gfx_render_strip(lease.frame,&rendered,1,1,1,0,1,NULL,NULL)==0&&rendered==0xf800);
 CHECK(app_frame_release(&lease)==ESP_OK);
 /* A skipped/failed render cannot replace the displayed frame. */
 CHECK(app_frame_get(6,0,&output,&seq)==ESP_OK);uint32_t stable=seq;
 producer->count=0;CHECK(app_frame_publish_swap(6,&producer)==ESP_ERR_INVALID_ARG);
 producer->count=TINYRT_FRAME_MAX_COMMANDS+1;
 CHECK(app_frame_publish_swap(6,&producer)==ESP_ERR_INVALID_ARG);
 CHECK(app_frame_get(6,stable,&output,&seq)==ESP_ERR_NOT_FOUND);
 tinyrt_frame_release(&output);
 CHECK(app_frame_deinit()==ESP_OK);CHECK(!app_frame_back());
 CHECK(app_frame_init()==ESP_OK);CHECK(app_frame_acquire(6,0,&lease)==ESP_ERR_NOT_FOUND);
 CHECK(app_frame_deinit()==ESP_OK);
 CHECK(depth==0);printf("FRAME_BRIDGE_REVIEW %u checks PASS\n",checks);return 0;
}
