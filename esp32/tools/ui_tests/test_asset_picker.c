#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "ui_asset_picker.h"
#include "ui_helpers.h"
#include "gif_player.h"
#include "svc_assets.h"
#include "gif/ui_page_gif.h"
#include "lv_lib_pm.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static asset_store_t directory;
static uint32_t fail_offset;
static int deleted, closed;
static bool changed;
static uint16_t closed_index;
static lv_indev_t *pointer;
static lv_indev_data_t input;
static int live_players, decoded_frames;
static uint32_t last_open_offset;
static bool receiving;
static int underlying_presses;
static void screen_pressed(lv_event_t *e){(void)e;++underlying_presses;}
int64_t esp_timer_get_time(void) { return (int64_t)lv_tick_get()*1000; }
uint32_t gif_bank_loop_ms(const gif_bank_t *bank) { (void)bank; return 40; }
const asset_store_t *asset_store_get(void) { return &directory; }
esp_err_t svc_assets_directory_get(asset_store_t *out) { *out = directory; return ESP_OK; }
esp_err_t svc_assets_status_get(svc_assets_status_t *out)
{ memset(out,0,sizeof(*out));if(receiving)out->state=SVC_ASSETS_STATE_RECEIVING;return ESP_OK; }
uint16_t asset_store_count_of_kind(const asset_store_t *s, asset_kind_t kind)
{ uint16_t n = 0; for (uint16_t i=0;i<s->count;i++) if(s->slots[i].kind==kind)n++; return n; }
const asset_slot_t *asset_store_nth_of_kind(const asset_store_t *s, asset_kind_t kind, uint16_t n)
{ for(uint16_t i=0;i<s->count;i++)if(s->slots[i].kind==kind){if(!n--)return &s->slots[i];}return NULL; }
esp_err_t svc_assets_delete_slot(const asset_slot_t *slot)
{
    if(slot->offset==fail_offset)return ESP_FAIL;
    for(uint16_t i=0;i<directory.count;i++)if(!memcmp(slot,&directory.slots[i],sizeof(*slot))){
        memmove(&directory.slots[i],&directory.slots[i+1],(--directory.count-i)*sizeof(*slot));
        deleted++;return ESP_OK;
    }
    return ESP_ERR_NOT_FOUND;
}
esp_err_t gif_player_open(gif_player_t *p, uint32_t offset)
{
    memset(p,0,sizeof(*p));p->bank.width=8;p->bank.height=8;p->frame_buf=calloc(64,2);
    ++live_players;last_open_offset=offset;
    for(int i=0;i<64;i++)((uint16_t*)p->frame_buf)[i]=(uint16_t)((offset/4096)*0x3200+i*100);
    return ESP_OK;
}
esp_err_t gif_player_decode_next(gif_player_t *p,uint16_t *delay)
{(void)p;++decoded_frames;if(delay)*delay=40;return ESP_OK;}
void gif_player_close(gif_player_t *p) {if(p->frame_buf)--live_players;free(p->frame_buf);p->frame_buf=NULL;}
int app_event_post(int id,const void *data,size_t size){(void)id;(void)data;(void)size;return 0;}
static void on_close(uint16_t index,bool updated) {closed++;changed=updated;closed_index=index;}
static void flush(lv_display_t*d,const lv_area_t*a,uint8_t*b){(void)a;(void)b;lv_display_flush_ready(d);}
static void read_pointer(lv_indev_t*i,lv_indev_data_t*d){(void)i;*d=input;}
static void tick(int ms){for(int i=0;i<ms;i+=10){lv_tick_inc(10);lv_timer_handler();}}
static void touch(int x,int y,bool down)
{
    input.point.x=x;input.point.y=y;input.state=down?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;lv_indev_read(pointer);tick(30);
}
static void swipe_left(void)
{
    touch(320,233,true);
    /* 连续运动一帧一个坐标，不在两次坐标之间注入静止的额外 timer 样本。 */
    for(int x=300;x>=120;x-=20){input.point.x=x;lv_tick_inc(16);lv_indev_read(pointer);}
    touch(120,233,false);tick(100);
}
static void screenshot(const char *path)
{
    lv_draw_buf_t *buf=lv_snapshot_take(lv_screen_active(),LV_COLOR_FORMAT_RGB888);CHECK(buf);
    uint32_t w=buf->header.w,h=buf->header.h,stride=(w*3+3)&~3u,size=54+h*stride;
    uint8_t hdr[54]={'B','M'},zero[3]={0};memcpy(hdr+2,&size,4);hdr[10]=54;hdr[14]=40;
    memcpy(hdr+18,&w,4);memcpy(hdr+22,&h,4);hdr[26]=1;hdr[28]=24;
    FILE*f=fopen(path,"wb");CHECK(f);fwrite(hdr,1,54,f);
    for(int y=(int)h-1;y>=0;y--){fwrite(buf->data+y*buf->header.stride,1,w*3,f);fwrite(zero,1,stride-w*3,f);}
    fclose(f);lv_draw_buf_destroy(buf);
}
static lv_obj_t *overlay(void){return lv_obj_get_child(lv_screen_active(),-1);}
static lv_obj_t *find_label(lv_obj_t *o,const char *text)
{
    if(lv_obj_check_type(o,&lv_label_class)&&!strcmp(lv_label_get_text(o),text))return o;
    for(uint32_t i=0;i<lv_obj_get_child_count(o);i++){lv_obj_t*r=find_label(lv_obj_get_child(o,i),text);if(r)return r;}return NULL;
}
static void click_text(const char *text)
{lv_obj_t *label=find_label(overlay(),text);CHECK(label);lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,NULL);}
static void seed(void)
{
    memset(&directory,0,sizeof(directory));directory.count=3;
    for(uint16_t i=0;i<3;i++){directory.slots[i].kind=ASSET_KIND_IMAGE;directory.slots[i].offset=4096*(i+1);directory.slots[i].length=1024;}
    deleted=closed=0;changed=false;fail_offset=0;
}
static void home_build(lv_obj_t *screen) { (void)screen; }
static const lv_lib_pm_page_t test_home = {.name="home", .build=home_build};
static void test_gif(void)
{
    CHECK(live_players==0);
    seed();for(uint16_t i=0;i<directory.count;i++)directory.slots[i].kind=ASSET_KIND_ANIM;
    lv_lib_pm_init();CHECK(lv_lib_pm_register(&test_home)==ESP_OK);CHECK(lv_lib_pm_register(&ui_page_gif)==ESP_OK);
    CHECK(lv_lib_pm_goto("home")==ESP_OK);tick(300);
    CHECK(lv_lib_pm_push("gif")==ESP_OK);
    ui_page_gif_open_delete();CHECK(!ui_asset_picker_active());
    tick(400);CHECK(live_players==1&&last_open_offset==4096);
    swipe_left();CHECK(last_open_offset==8192&&live_players==1);
    ui_page_gif_open_delete();CHECK(ui_asset_picker_active());
    int frames=decoded_frames;tick(300);CHECK(decoded_frames==frames);
    ui_asset_picker_close();tick(120);CHECK(decoded_frames>frames&&last_open_offset==8192);
    lv_lib_pm_pop();CHECK(live_players==1);tick(400);CHECK(live_players==0);
    CHECK(lv_lib_pm_push("gif")==ESP_OK);tick(400);CHECK(last_open_offset==8192);
    ui_page_gif_open_delete();lv_obj_send_event(lv_obj_get_child(overlay(),1),LV_EVENT_CLICKED,NULL);
    click_text("Delete");CHECK(directory.count==2&&!ui_asset_picker_active());
    CHECK(last_open_offset==12288&&live_players==1);
    lv_lib_pm_pop();tick(400);CHECK(live_players==0);
    puts("PASS GIF swipe, remembered index, delete pause/resume, transition gate and deferred buffer lifetime");
}
int main(void)
{
    lv_init();lv_display_t*d=lv_display_create(466,466);
    static uint8_t buffer[466*32*4];lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
    pointer=lv_indev_create();lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(pointer,read_pointer);
    /* 每个样本由 touch() 主动读取；不要让 timer 在两样本间插入静止帧，重置手势累计。 */
    lv_indev_set_mode(pointer,LV_INDEV_MODE_EVENT);
    seed();ui_asset_picker_open(ASSET_KIND_IMAGE,1,on_close);CHECK(ui_asset_picker_active());
    lv_obj_t *del=lv_obj_get_parent(find_label(overlay(),"Delete"));CHECK(lv_obj_has_state(del,LV_STATE_DISABLED));
    lv_obj_send_event(del,LV_EVENT_CLICKED,NULL);CHECK(deleted==0);
    /* 顶部选择钮只改变当前素材，删除的目标是原来的第二项。 */
    lv_obj_send_event(lv_obj_get_child(overlay(),1),LV_EVENT_CLICKED,NULL);
    CHECK(!lv_obj_has_state(del,LV_STATE_DISABLED));click_text("Delete");
    CHECK(directory.count==2&&directory.slots[1].offset==12288);
    CHECK(closed==1&&changed&&closed_index==1&&!ui_asset_picker_active());
    seed();ui_asset_picker_open(ASSET_KIND_IMAGE,0,on_close);
    tick(50);
    touch(233,74,true);touch(233,74,false);swipe_left();
    CHECK(find_label(overlay(),"2 / 3"));
    touch(233,74,true);touch(233,74,false);tick(200);
    screenshot("build/ui_tests/asset_picker_selected.bmp");
    lv_i18n_init(LV_I18N_LANG_ZH);ui_retranslate(overlay());tick(100);
    screenshot("build/ui_tests/asset_picker_selected_zh.bmp");
    lv_i18n_init(LV_I18N_LANG_EN);ui_retranslate(overlay());
    click_text("Delete");CHECK(deleted==2&&directory.count==1&&directory.slots[0].offset==12288);
    CHECK(closed_index==0);
    seed();ui_asset_picker_open(ASSET_KIND_IMAGE,0,on_close);
    lv_obj_send_event(lv_obj_get_child(overlay(),1),LV_EVENT_CLICKED,NULL);
    fail_offset=4096;click_text("Delete");CHECK(deleted==0&&ui_asset_picker_active());
    CHECK(find_label(overlay(),"Delete failed"));
    CHECK(!lv_obj_has_state(lv_obj_get_parent(find_label(overlay(),"Delete")),LV_STATE_DISABLED));
    ui_asset_picker_close();CHECK(closed==1&&!changed);
    seed();ui_asset_picker_open(ASSET_KIND_IMAGE,0,on_close);
    directory.slots[0].offset=65536;ui_asset_picker_assets_changed();
    CHECK(!ui_asset_picker_active()&&deleted==0&&closed==1&&changed);
    seed();ui_asset_picker_open(ASSET_KIND_IMAGE,0,on_close);
    ui_asset_picker_destroy();CHECK(!ui_asset_picker_active()&&closed==0);
    lv_obj_clean(lv_screen_active());
    seed();receiving=true;ui_asset_picker_open(ASSET_KIND_IMAGE,0,on_close);
    CHECK(!ui_asset_picker_active());receiving=false;
    directory.count=0;ui_asset_picker_open(ASSET_KIND_IMAGE,0,on_close);
    CHECK(find_label(overlay(),"0 / 0")&&find_label(overlay(),"No assets stored"));
    CHECK(lv_obj_has_state(lv_obj_get_parent(find_label(overlay(),"Delete")),LV_STATE_DISABLED));
    ui_asset_picker_close();
    seed();lv_obj_add_flag(lv_screen_active(),LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(lv_screen_active(),screen_pressed,LV_EVENT_PRESSED,NULL);
    ui_asset_picker_open(ASSET_KIND_IMAGE,0,on_close);tick(50);touch(233,233,true);
    ui_asset_picker_close();touch(233,233,true);CHECK(underlying_presses==0);
    touch(233,233,false);touch(233,233,true);CHECK(underlying_presses==1);touch(233,233,false);
    lv_obj_remove_event_cb(lv_screen_active(),screen_pressed);
    puts("PASS picker selection, stable delete target, failure retention, external invalidation and lifecycle");
    test_gif();
    lv_deinit();return 0;
}
