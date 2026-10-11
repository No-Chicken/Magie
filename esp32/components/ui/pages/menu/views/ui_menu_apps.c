/* 应用大厅：固定 210 px 不透明封面、横向拖动、不循环、底部删除按钮。
 * All functions run on the LVGL task; service cover pixels remain immutable. */
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "ui_menu_views.h"
#include "svc_apps.h"
#include "lv_lib_pm.h"
#include "ui_notify.h"
#include "ui_modal.h"
#include "app_perf.h"
#include "esp_log.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define EDGE 210
#define STEP 226
#define BG 0x101418
/* 大厅统一灰色：与“添加”卡片、进度轨道同色。 */
#define BUTTON_GRAY 0x33373d
#define BUTTON_GRAY_PRESSED 0x4a4f57

typedef struct {
    lv_obj_t *image;
    svc_apps_cover_t *handle;
    lv_draw_buf_t *pixels;
    lv_image_dsc_t descriptor;
    tinyrt_package_id_t id;
    bool assigned, ready;
} simple_slot_t;
static lv_obj_t *s_parent, *s_title, *s_progress, *s_delete;
static lv_obj_t *s_confirm, *s_confirm_title, *s_confirm_hint, *s_confirm_cancel, *s_confirm_delete;
static tinyrt_package_id_t s_delete_id;
static uint32_t s_delete_request;
static bool s_confirming, s_deleting, s_delete_failed;
static bool s_adding, s_have_catalog;
static simple_slot_t *s_slots[3], *s_progress_slot;
static svc_apps_snapshot_t *s_catalog, *s_pending;
static lv_timer_t *s_timer;
static unsigned s_selected;
static char s_focus[32];
static bool s_round = true, s_pressed, s_sliding;
static int s_offset, s_direction, s_axis;
static lv_point_t s_press;
static unsigned s_wrapped;
#if CONFIG_TINYRT_TEST_CONSOLE
static unsigned s_bench_remaining;
static uint64_t s_bench_start, s_bench_requested, s_cover_wait, s_render_start, s_wait_start;
static uint64_t s_render_us, s_wait_us, s_render_max;
static unsigned s_frames;
#endif

static bool same_id(const tinyrt_package_id_t *a, const tinyrt_package_id_t *b)
{ return !memcmp(a,b,sizeof(*a)); }
void ui_menu_apps_focus(const char *id)
{ snprintf(s_focus,sizeof(s_focus),"%s",id?id:""); }
static void release_slot(simple_slot_t *slot)
{
    lv_image_cache_drop(&slot->descriptor);
    svc_apps_cover_release(slot->handle); slot->handle=NULL;
    if(slot->pixels) lv_draw_buf_destroy(slot->pixels);
    slot->pixels=NULL; slot->ready=false;
}
static void deleted(lv_event_t *e)
{ simple_slot_t *slot=lv_event_get_user_data(e);release_slot(slot);lv_free(slot); }
static void round_pixels(lv_draw_buf_t *buf)
{
    const unsigned radius=44;
    uint16_t bg=lv_color_to_u16(lv_color_hex(BG));
    for(unsigned y=0;y<radius;y++)for(unsigned x=0;x<radius;x++){
        float dx=radius-x-0.5f,dy=radius-y-0.5f;
        float coverage=radius+0.5f-sqrtf(dx*dx+dy*dy);
        if(coverage>=1)continue;
        unsigned a=coverage<=0?0:(unsigned)(coverage*256);
        unsigned xs[]={x,EDGE-1-x},ys[]={y,EDGE-1-y};
        for(unsigned iy=0;iy<2;iy++)for(unsigned ix=0;ix<2;ix++){
            uint16_t *p=(uint16_t *)(buf->data+ys[iy]*buf->header.stride)+xs[ix],v=*p;
            unsigned r=(((v>>11)&31)*a+((bg>>11)&31)*(256-a)+128)>>8;
            unsigned g=(((v>>5)&63)*a+((bg>>5)&63)*(256-a)+128)>>8;
            unsigned b=((v&31)*a+(bg&31)*(256-a)+128)>>8;
            *p=(r<<11)|(g<<5)|b;
        }
    }
}
static void bind(simple_slot_t *slot,const tinyrt_package_id_t *id)
{
    if(id && slot->assigned && same_id(id,&slot->id))return;
    if(!id && !slot->assigned)return;
    lv_image_set_src(slot->image,NULL);
    release_slot(slot);slot->assigned=id!=NULL;
    if(id){slot->id=*id;slot->handle=svc_apps_cover_request(id,EDGE);}
}
static void show_cover(simple_slot_t *slot)
{
    if(slot->ready)return;
    if(!slot->assigned){
        /* Bake the add tile once; animation still draws an opaque RGB565 image. */
        lv_draw_buf_t *buf=lv_draw_buf_create(EDGE,EDGE,LV_COLOR_FORMAT_RGB565,LV_STRIDE_AUTO);
        if(!buf)return;
        uint16_t bg=lv_color_to_u16(lv_color_hex(0x33373d));
        uint16_t fg=lv_color_to_u16(lv_color_hex(0xffffff));
        for(unsigned y=0;y<EDGE;y++){
            uint16_t *row=(uint16_t *)(buf->data+y*buf->header.stride);
            for(unsigned x=0;x<EDGE;x++)row[x]=
                ((x>=100 && x<110 && y>=75 && y<135) ||
                 (y>=100 && y<110 && x>=75 && x<135))?fg:bg;
        }
        if(s_round)round_pixels(buf);
        slot->pixels=buf;
        slot->descriptor=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,
            .cf=LV_COLOR_FORMAT_RGB565,.w=EDGE,.h=EDGE,.stride=buf->header.stride},
            .data_size=buf->data_size,.data=buf->data};
        lv_image_set_src(slot->image,&slot->descriptor);slot->ready=true;return;
    }
    if(!slot->handle){slot->handle=svc_apps_cover_request(&slot->id,EDGE);return;}
    svc_apps_cover_status_t status;
    if(svc_apps_cover_status_get(slot->handle,&status)!=ESP_OK || status.pending)return;
    if(status.result!=TINYRT_OK || !status.pixels || status.width!=EDGE ||
       status.height!=EDGE || status.bytes!=EDGE*EDGE*2u)return;
    /* Both variants use the same allocation and RGB565 copy. Only corner pixels differ. */
    lv_draw_buf_t *buf=lv_draw_buf_create(EDGE,EDGE,LV_COLOR_FORMAT_RGB565,LV_STRIDE_AUTO);
    if(!buf)return;
    for(unsigned y=0;y<EDGE;y++)memcpy(buf->data+y*buf->header.stride,status.pixels+y*EDGE*2u,EDGE*2u);
    if(s_round)round_pixels(buf);
    slot->pixels=buf;
    slot->descriptor=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,
        .cf=LV_COLOR_FORMAT_RGB565,.w=EDGE,.h=EDGE,.stride=buf->header.stride},
        .data_size=buf->data_size,.data=buf->data};
    lv_image_set_src(slot->image,&slot->descriptor);slot->ready=true;
}
static unsigned app_count(void){return s_catalog?s_catalog->count:0;}
static unsigned count(void){return app_count()+1;}
static void bind_index(simple_slot_t *slot,unsigned index)
{ bind(slot,index<app_count()?&s_catalog->apps[index].app.id:NULL); }
static bool can_move(int direction)
{ int target=(int)s_selected+direction;return target>=0 && target<(int)count(); }
static void show_index(simple_slot_t *slot,int index)
{
    if(index<0 || index>=(int)count()){lv_obj_add_flag(slot->image,LV_OBJ_FLAG_HIDDEN);return;}
    bind_index(slot,(unsigned)index);
    lv_obj_remove_flag(slot->image,LV_OBJ_FLAG_HIDDEN);
    show_cover(slot);
}
/* Keep the progress object's bounds below the moving images. A full-size arc
 * intersects their damage rectangle and makes LVGL draw arc masks every frame. */
static void progress_show(unsigned total)
{
    unsigned step=56/total,end=118-s_selected*56/total;
    unsigned start=end-(step>2?step-1:2);
    lv_draw_buf_t *buf=s_progress_slot->pixels;
    uint16_t bg=lv_color_to_u16(lv_color_hex(BG));
    uint16_t track=lv_color_to_u16(lv_color_hex(0x33373d));
    uint16_t active=lv_color_to_u16(lv_color_hex(0x389bff));
    for(unsigned y=0;y<38;y++)for(unsigned x=0;x<228;x++){
        uint16_t *pixel=(uint16_t *)(buf->data+y*buf->header.stride)+x;
        *pixel=bg;
        float dx=(float)x+119.0f-233.0f+0.5f,dy=(float)y+395.0f-215.0f+0.5f;
        float distance2=dx*dx+dy*dy;
        if(distance2<209.5f*209.5f || distance2>214.5f*214.5f)continue;
        float angle=atan2f(dy,dx)*57.2957795f;
        if(angle<62 || angle>118)continue;
        float distance=sqrtf(distance2);
        float coverage=fminf(distance-209.5f,214.5f-distance);
        unsigned a=coverage>=1?256:(unsigned)(coverage*256);
        uint16_t v=angle>=start && angle<=end?active:track;
        unsigned r=(((v>>11)&31)*a+((bg>>11)&31)*(256-a)+128)>>8;
        unsigned g=(((v>>5)&63)*a+((bg>>5)&63)*(256-a)+128)>>8;
        unsigned b=((v&31)*a+(bg&31)*(256-a)+128)>>8;
        *pixel=(r<<11)|(g<<5)|b;
    }
    lv_image_cache_drop(&s_progress_slot->descriptor);
    lv_obj_invalidate(s_progress);
}
static void draw_selection(void)
{
    unsigned total=count();
    if(s_selected>=total)s_selected=total-1;
    bool adding=s_selected==app_count();
    if(s_delete){
        if(adding)lv_obj_add_flag(s_delete,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(s_delete,LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(s_title,adding?_(LV_I18N_APPS_ADD):s_catalog->apps[s_selected].title);
    ui_menu_apps_focus(adding?NULL:s_catalog->apps[s_selected].app.id.app_id);
    progress_show(total);
    /* 列表不循环：第一张左侧、末尾“添加”卡右侧不显示邻居。 */
    for(unsigned i=0;i<3;i++)show_index(s_slots[i],(int)s_selected+(int)i-1);
}
static void offset(void *unused,int32_t value)
{
    (void)unused;s_offset=value;
    for(unsigned i=0;i<3;i++){
        int center=233+((int)i-1)*STEP+value;
        bool wrap=(i==0 && center < -EDGE/2)||(i==2 && center>466+EDGE/2);
        unsigned bit=1u<<i;
        if(count() && wrap!=((s_wrapped&bit)!=0)){
            int neighbor=i==0?(wrap?2:-1):(wrap?-2:1);
            show_index(s_slots[i],(int)s_selected+neighbor);
            if(wrap)s_wrapped|=bit;else s_wrapped&=~bit;
        }
        if(wrap)center+=i==0?3*STEP:-3*STEP;
        lv_obj_set_pos(s_slots[i]->image,center-EDGE/2,116);
    }
}
static void done(lv_anim_t *anim)
{
    (void)anim;
    if(s_direction && count()){
        simple_slot_t *slots[]={s_slots[0],s_slots[1],s_slots[2]};
        unsigned shift=s_direction>0?1:2;
        for(unsigned i=0;i<3;i++)s_slots[i]=slots[(i+shift)%3];
        s_selected=(unsigned)((int)s_selected+s_direction);
    }
    s_sliding=false;s_direction=0;s_wrapped=0;offset(NULL,0);draw_selection();
}
static void snap(int direction)
{
    if(direction && !can_move(direction))direction=0;
    s_sliding=true;s_direction=direction;
    lv_anim_t a;lv_anim_init(&a);lv_anim_set_var(&a,s_parent);
    lv_anim_set_values(&a,s_offset,-direction*STEP);lv_anim_set_duration(&a,180);
    lv_anim_set_path_cb(&a,lv_anim_path_linear);lv_anim_set_exec_cb(&a,offset);
    lv_anim_set_completed_cb(&a,done);lv_anim_start(&a);
}
static void add_deferred(void *unused)
{
    (void)unused;
    if(s_parent && lv_lib_pm_push("app_install")!=ESP_OK)s_adding=false;
}
static void open_clicked(lv_event_t *e)
{
    if(!s_parent || s_adding || s_sliding || s_axis || s_confirming ||
       lv_event_get_target_obj(e)!=s_slots[1]->image)return;
    s_adding=true;
    if(s_selected==app_count())lv_async_call(add_deferred,NULL);
    else if(s_selected<app_count()) {
        uint32_t session;
        if(svc_apps_launch(&s_catalog->apps[s_selected].app.id,&session)!=ESP_OK) {
            s_adding=false;
            lv_label_set_text(s_title,_(LV_I18N_APPS_FAILED));
        }
    } else s_adding=false;
}
static void pointer(lv_event_t *e)
{
#if CONFIG_TINYRT_TEST_CONSOLE
    if(s_bench_remaining)return;
#endif
    if(s_confirming)return;
    lv_event_code_t code=lv_event_get_code(e);
    if(code==LV_EVENT_CANCEL || code==LV_EVENT_INDEV_RESET){
        s_pressed=false;if(s_offset && !s_sliding)snap(0);return;
    }
    if(code!=LV_EVENT_PRESSED && code!=LV_EVENT_PRESSING && code!=LV_EVENT_RELEASED && code!=LV_EVENT_PRESS_LOST)return;
    lv_indev_t *indev=lv_event_get_indev(e);
    if(!indev)return;
    if(code==LV_EVENT_PRESSED){
        if(s_sliding)return;
        lv_indev_get_point(indev,&s_press);s_pressed=true;s_axis=0;
    }else if(code==LV_EVENT_PRESSING && s_pressed && !s_sliding){
        lv_point_t p;lv_indev_get_point(indev,&p);
        int dx=p.x-s_press.x,dy=p.y-s_press.y;
        if(!s_axis && (abs(dx)>=12 || abs(dy)>=12))s_axis=abs(dx)>abs(dy)*2?1:2;
        if(s_axis==1 && count()){
            dx=LV_CLAMP(-STEP,dx,STEP);
            /* 两端没有下一张：只给少量阻尼位移，松手回弹。 */
            if(!can_move(dx>0?-1:1))dx=LV_CLAMP(-40,dx/4,40);
            offset(NULL,dx);
        }
    }else if(code==LV_EVENT_RELEASED || code==LV_EVENT_PRESS_LOST){
        if(s_pressed && s_axis==1 && !s_sliding && count())
            snap(code==LV_EVENT_RELEASED && abs(s_offset)>=42?(s_offset<0?1:-1):0);
        s_pressed=false;
    }
}
void ui_menu_apps_simple_round(bool rounded)
{
    if(s_sliding || s_pressed)return;
    s_round=rounded;
    if(!s_parent)return;
    for(unsigned i=0;i<3;i++){
        simple_slot_t *slot=s_slots[i];
        lv_image_set_src(slot->image,NULL);
        lv_image_cache_drop(&slot->descriptor);
        if(slot->pixels)lv_draw_buf_destroy(slot->pixels);
        slot->pixels=NULL;slot->ready=false;show_cover(slot);
    }
}
#if CONFIG_TINYRT_TEST_CONSOLE
static void perf_event(lv_event_t *e)
{
    if(!s_bench_remaining)return;
    uint64_t now=app_perf_now();
    switch(lv_event_get_code(e)){
    case LV_EVENT_RENDER_START:s_render_start=now;break;
    case LV_EVENT_RENDER_READY:{uint64_t elapsed=now-s_render_start;
        s_render_us+=elapsed;if(elapsed>s_render_max)s_render_max=elapsed;s_frames++;break;}
    case LV_EVENT_FLUSH_WAIT_START:s_wait_start=now;break;
    case LV_EVENT_FLUSH_WAIT_FINISH:s_wait_us+=now-s_wait_start;break;
    default:break;
    }
}
void ui_menu_apps_test_action(bool adding)
{
    if(!s_parent)return;
    if(adding)lv_lib_pm_push("app_install");
    else if(s_selected<app_count()){uint32_t session;svc_apps_launch(&s_catalog->apps[s_selected].app.id,&session);}
}
void ui_menu_apps_test_compare(int action)
{
    if(!s_parent || s_sliding || s_pressed || s_bench_remaining)return;
    ui_menu_apps_simple_round(action==11 || action==13);
    if(action>=13){
        if(!app_count() || !app_perf_now()){
            ESP_LOGW("hall","HALL_BENCH aborted=empty_catalog_or_performance_disabled");return;
        }
        s_bench_remaining=81;s_bench_start=0;s_bench_requested=app_perf_now();s_cover_wait=0;
    }
    ESP_LOGI("hall","HALL mode=%s benchmark=%d",s_round?"round":"square",action>=13);
}
#endif
static void draw_confirmation(void)
{
    lv_i18n_key_t detail=s_deleting?LV_I18N_APPS_DELETING:
        s_delete_failed?LV_I18N_APPS_DELETE_FAILED:LV_I18N_APPS_DELETE_DATA;
    ui_i18n_tag(s_confirm_hint,detail,UI_FONT_ROLE_CAPTION);
    lv_label_set_text(s_confirm_hint,_(detail));
    lv_obj_t *buttons[]={s_confirm_cancel,s_confirm_delete};
    for(unsigned i=0;i<2;i++){
        lv_obj_set_style_opa(buttons[i],s_deleting?LV_OPA_40:LV_OPA_COVER,0);
        if(s_deleting)lv_obj_add_state(buttons[i],LV_STATE_DISABLED);
        else lv_obj_remove_state(buttons[i],LV_STATE_DISABLED);
    }
}
static void close_confirmation(void)
{
    s_confirming=s_deleting=s_delete_failed=false;s_delete_request=0;
    if(s_confirm)lv_obj_add_flag(s_confirm,LV_OBJ_FLAG_HIDDEN);
}
static void request_delete(lv_event_t *e)
{
    (void)e;
    if(!s_parent || s_adding || s_sliding || s_confirming || !s_catalog || s_selected>=app_count())return;
    /* 固定确认时的完整身份，目录刷新不能把目标换成新版或相邻应用。 */
    s_delete_id=s_catalog->apps[s_selected].app.id;
    lv_label_set_text(s_confirm_title,s_catalog->apps[s_selected].title);
    s_confirming=true;s_delete_failed=false;
    draw_confirmation();lv_obj_remove_flag(s_confirm,LV_OBJ_FLAG_HIDDEN);
}
static void cancel_delete(lv_event_t *e){(void)e;if(!s_deleting)close_confirmation();}
static void confirm_delete(lv_event_t *e)
{
    (void)e;
    if(!s_parent || !s_confirming || s_deleting)return;
    if(svc_apps_snapshot_get(s_pending)!=ESP_OK){s_delete_failed=true;draw_confirmation();return;}
    bool found=false;
    for(unsigned i=0;i<s_pending->count && i<TINYRT_STORE_MAX_APPS;i++)
        if(same_id(&s_delete_id,&s_pending->apps[i].app.id)){found=true;break;}
    if(!found){close_confirmation();lv_label_set_text(s_title,_(LV_I18N_APPS_CHANGED));return;}
    uint32_t request;
    if(svc_apps_uninstall(&s_delete_id,&request)!=ESP_OK){s_delete_failed=true;draw_confirmation();return;}
    s_delete_request=request;s_deleting=true;s_delete_failed=false;draw_confirmation();
}
static void refresh(lv_timer_t *timer)
{
    (void)timer;if(!s_parent)return;
    for(unsigned i=0;i<3;i++)show_cover(s_slots[i]);
#if CONFIG_TINYRT_TEST_CONSOLE
    if(s_bench_remaining){
        lv_display_trigger_activity(NULL);
        if(app_perf_now()-s_bench_requested>45000000 ||
           (s_cover_wait && app_perf_now()-s_cover_wait>5000000)){
            s_bench_remaining=0;ESP_LOGW("hall","HALL_BENCH aborted=cover_timeout");
        }
        if(!s_bench_remaining)goto catalog_refresh;
        if(!count())return;
        for(unsigned i=0;i<3;i++)if(!s_slots[i]->ready){
            if(!s_cover_wait)s_cover_wait=app_perf_now();
            return;
        }
        s_cover_wait=0;
        if(s_sliding)return;
        if(!s_bench_start){s_bench_start=app_perf_now();s_frames=0;s_render_us=s_wait_us=s_render_max=0;}
        if(--s_bench_remaining){snap((s_bench_remaining/10)%2?1:-1);return;}
        uint64_t elapsed=app_perf_now()-s_bench_start;
        ESP_LOGI("hall","HALL_BENCH mode=%s elapsed_us=%llu frames=%u render_us=%llu render_max_us=%llu flush_wait_us=%llu",
            s_round?"round":"square",(unsigned long long)elapsed,s_frames,
            (unsigned long long)s_render_us,(unsigned long long)s_render_max,(unsigned long long)s_wait_us);
    }
#endif
#if CONFIG_TINYRT_TEST_CONSOLE
catalog_refresh:
#endif
    if(s_deleting){
        svc_apps_uninstall_status_t status;
        if(svc_apps_uninstall_status_get(&status)==ESP_OK &&
           status.request_id==s_delete_request && !status.pending){
            if(status.result==TINYRT_OK){close_confirmation();s_focus[0]='\0';}
            else{s_deleting=false;s_delete_failed=true;draw_confirmation();}
        }
    }
    if(s_pressed || s_sliding)return;
    if(svc_apps_snapshot_get(s_pending)!=ESP_OK)return;
    if(s_pending->count>TINYRT_STORE_MAX_APPS)s_pending->count=TINYRT_STORE_MAX_APPS;
    if(memcmp(s_catalog,s_pending,sizeof(*s_catalog))){
        bool adding=s_have_catalog && s_selected==app_count() && !s_focus[0];
        *s_catalog=*s_pending;s_have_catalog=true;
        if(adding)s_selected=app_count();
        for(unsigned i=0;i<app_count();i++)if(!strcmp(s_focus,s_catalog->apps[i].app.id.app_id)){s_selected=i;break;}
        draw_selection();
    }
}
static esp_err_t build(lv_obj_t *parent)
{
    s_catalog=svc_apps_snapshot_alloc();s_pending=svc_apps_snapshot_alloc();
    if(!s_catalog || !s_pending){svc_apps_snapshot_free(s_catalog);svc_apps_snapshot_free(s_pending);
        s_catalog=s_pending=NULL;return ESP_ERR_NO_MEM;}
    /* 先为管理控制器预留内存，再创建大厅控件；延迟启动可重试，destroy 统一关闭。 */
    (void)svc_apps_management_open();
    s_parent=parent;s_selected=0;s_have_catalog=false;s_pressed=s_sliding=s_adding=false;s_offset=s_direction=s_axis=0;s_wrapped=0;
    lv_obj_remove_flag(parent,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_SCROLL_CHAIN_HOR|LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_set_scroll_dir(parent,LV_DIR_NONE);lv_obj_scroll_to(parent,0,0,LV_ANIM_OFF);
    lv_obj_add_flag(parent,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_set_style_bg_color(parent,lv_color_hex(BG),0);lv_obj_set_style_bg_opa(parent,LV_OPA_COVER,0);
    lv_obj_add_event_cb(parent,pointer,LV_EVENT_ALL,NULL);
    for(unsigned i=0;i<3;i++){
        simple_slot_t *slot=lv_malloc_zeroed(sizeof(*slot));s_slots[i]=slot;
        if(!slot)return ESP_ERR_NO_MEM;
        slot->image=lv_image_create(parent);lv_obj_set_size(slot->image,EDGE,EDGE);
        lv_obj_remove_flag(slot->image,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_SCROLL_CHAIN_HOR|LV_OBJ_FLAG_SCROLL_CHAIN_VER);
        lv_obj_add_flag(slot->image,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_add_event_cb(slot->image,pointer,LV_EVENT_ALL,NULL);
        lv_obj_add_event_cb(slot->image,open_clicked,LV_EVENT_SHORT_CLICKED,NULL);
        lv_obj_add_event_cb(slot->image,deleted,LV_EVENT_DELETE,slot);
    }
    offset(NULL,0);
    s_title=ui_label(parent,"");ui_apply_font(s_title,UI_FONT_ROLE_MENU_ITEM);
    lv_obj_set_size(s_title,280,40);lv_obj_align(s_title,LV_ALIGN_TOP_MID,0,62);
    lv_obj_set_style_text_align(s_title,LV_TEXT_ALIGN_CENTER,0);
    lv_label_set_long_mode(s_title,LV_LABEL_LONG_MODE_DOTS);
    s_progress_slot=lv_malloc_zeroed(sizeof(*s_progress_slot));
    if(!s_progress_slot)return ESP_ERR_NO_MEM;
    s_progress=s_progress_slot->image=lv_image_create(parent);
    lv_obj_set_pos(s_progress,119,395);lv_obj_set_size(s_progress,228,38);
    lv_obj_remove_flag(s_progress,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_progress,deleted,LV_EVENT_DELETE,s_progress_slot);
    s_progress_slot->pixels=lv_draw_buf_create(228,38,LV_COLOR_FORMAT_RGB565,LV_STRIDE_AUTO);
    if(!s_progress_slot->pixels)return ESP_ERR_NO_MEM;
    lv_draw_buf_t *progress=s_progress_slot->pixels;
    s_progress_slot->descriptor=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,
        .cf=LV_COLOR_FORMAT_RGB565,.w=228,.h=38,.stride=progress->header.stride},
        .data_size=progress->data_size,.data=progress->data};
    lv_image_set_src(s_progress,&s_progress_slot->descriptor);
    progress_show(count());
    s_delete=ui_button(parent,LV_I18N_ASSET_DELETE,request_delete,NULL);
    lv_obj_remove_style_all(s_delete);
    lv_obj_set_size(s_delete,128,48);lv_obj_align(s_delete,LV_ALIGN_TOP_MID,0,338);
    lv_obj_set_style_radius(s_delete,24,0);
    lv_obj_set_style_bg_color(s_delete,lv_color_hex(BUTTON_GRAY),0);
    lv_obj_set_style_bg_color(s_delete,lv_color_hex(BUTTON_GRAY_PRESSED),LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(s_delete,LV_OPA_COVER,0);
    lv_obj_remove_flag(s_delete,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_GESTURE_BUBBLE);
    ui_disable_transition(s_delete,0);
    lv_obj_t *delete_label=lv_obj_get_child(s_delete,0);
    lv_obj_set_style_text_color(delete_label,lv_color_white(),0);
    lv_obj_remove_flag(delete_label,LV_OBJ_FLAG_CLICKABLE);lv_obj_center(delete_label);
    lv_obj_add_flag(s_delete,LV_OBJ_FLAG_HIDDEN);
    ui_modal_t dialog=ui_modal_settings_confirm_create(parent,LV_I18N_APPS_DELETE_CONFIRM,"",
        LV_I18N_APPS_DELETE_DATA,LV_I18N_ASSET_DELETE,confirm_delete,cancel_delete,NULL);
    s_confirm=dialog.root;s_confirm_title=dialog.name;s_confirm_hint=dialog.detail;
    s_confirm_cancel=dialog.cancel;s_confirm_delete=dialog.primary;
    s_confirming=s_deleting=s_delete_failed=false;s_delete_request=0;
    lv_obj_add_flag(s_confirm,LV_OBJ_FLAG_HIDDEN);
#if CONFIG_TINYRT_TEST_CONSOLE
    s_bench_remaining=0;
    lv_display_add_event_cb(lv_display_get_default(),perf_event,LV_EVENT_ALL,NULL);
#endif
    s_timer=lv_timer_create(refresh,33,NULL);refresh(NULL);
    return s_timer?ESP_OK:ESP_ERR_NO_MEM;
}
static void destroy(void)
{
    (void)svc_apps_management_close();
    lv_async_call_cancel(add_deferred,NULL);
    if(s_timer)lv_timer_delete(s_timer);
    s_timer=NULL;
    lv_anim_delete(s_parent,offset);
#if CONFIG_TINYRT_TEST_CONSOLE
    lv_display_remove_event_cb_with_user_data(lv_display_get_default(),perf_event,NULL);s_bench_remaining=0;
#endif
    svc_apps_snapshot_free(s_catalog);svc_apps_snapshot_free(s_pending);s_catalog=s_pending=NULL;
    s_progress_slot=NULL;
    s_parent=s_title=s_progress=s_delete=NULL;s_pressed=s_sliding=s_adding=false;
    s_confirm=s_confirm_title=s_confirm_hint=s_confirm_cancel=s_confirm_delete=NULL;
    s_confirming=s_deleting=s_delete_failed=false;s_delete_request=0;
    for(unsigned i=0;i<3;i++)s_slots[i]=NULL;
}
bool ui_menu_apps_modal_active(void){return s_parent && s_confirming;}
bool ui_menu_apps_back(void)
{
    if(!ui_menu_apps_modal_active())return false;
    if(!s_deleting)close_confirmation();
    return true;
}
static void notify(int id,const void *data)
{
    (void)data;
    if(id!=UI_NOTIFY_LANG_CHANGED || !s_parent)return;
    ui_retranslate(s_parent);draw_selection();
    if(s_confirming)draw_confirmation();
}
const ui_menu_view_t ui_menu_games_view={.build=build,.destroy=destroy,.notify=notify,.downward_back=true};
