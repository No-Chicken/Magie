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
#include "ui_language.h"
#include "ui_app_title.h"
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
static lv_obj_t *s_incompatible;
static bool s_adding, s_have_catalog;
static unsigned s_management_retries;
static uint32_t s_management_attempt;
static simple_slot_t *s_slots[3], *s_progress_slot;
static svc_apps_snapshot_t *s_catalog, *s_pending;
static lv_timer_t *s_timer;
static unsigned s_selected;
static char s_focus[32];
static bool s_pressed, s_sliding;
static int s_offset, s_direction, s_axis;
static lv_point_t s_press;
static unsigned s_wrapped;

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
    if(slot->ready || lv_obj_has_flag(slot->image,LV_OBJ_FLAG_HIDDEN))return;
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
        round_pixels(buf);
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
    lv_draw_buf_t *buf=lv_draw_buf_create(EDGE,EDGE,LV_COLOR_FORMAT_RGB565,LV_STRIDE_AUTO);
    if(!buf)return;
    for(unsigned y=0;y<EDGE;y++)memcpy(buf->data+y*buf->header.stride,status.pixels+y*EDGE*2u,EDGE*2u);
    round_pixels(buf);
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
static const char *app_title(const tinyrt_package_metadata_t *app)
{
    return ui_language_app_title(app->title, app->localized_titles);
}

static void set_modal_app_title(lv_obj_t *label, const tinyrt_package_metadata_t *app)
{
    ui_app_title_set(label, &app->app.id, app_title(app), app->title, NULL, UI_FONT_ROLE_MENU_ITEM);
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
    if (adding) {
        ui_app_title_set(s_title, NULL, _(LV_I18N_APPS_ADD), NULL, NULL, UI_FONT_ROLE_MENU_ITEM);
    } else {
        const tinyrt_package_metadata_t *app = &s_catalog->apps[s_selected];
        const char *suffix = NULL;
#if CONFIG_TINYRT_REQUIRE_AOT
        if (app->execution_kind != TINYRT_PACKAGE_EXEC_AOT) suffix = _(LV_I18N_APPS_UPDATE_REQUIRED);
#endif
        ui_app_title_set(s_title, &app->app.id, app_title(app), app->title, suffix, UI_FONT_ROLE_MENU_ITEM);
    }
    if(s_have_catalog)ui_menu_apps_focus(adding?NULL:s_catalog->apps[s_selected].app.id.app_id);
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
static void close_incompatible(lv_event_t *e)
{
    (void)e;
    if (s_incompatible) lv_obj_delete(s_incompatible);
    s_incompatible=NULL;
}

#if CONFIG_TINYRT_REQUIRE_AOT
static void show_incompatible(const tinyrt_package_metadata_t *app)
{
    ui_modal_t modal=ui_modal_settings_confirm_create(s_parent,LV_I18N_APPS_UPDATE_REQUIRED,
        app->title,LV_I18N_APPS_PACKAGE_REQUIREMENTS,LV_I18N_BACK,close_incompatible,NULL,NULL);
    s_incompatible=modal.root;
    set_modal_app_title(modal.name,app);
    const char *reason = app->aot_size ? _(LV_I18N_APPS_AOT_INCOMPATIBLE) : _(LV_I18N_APPS_AOT_MISSING);
    lv_label_set_text_fmt(modal.detail,_(LV_I18N_APPS_PACKAGE_REQUIREMENTS),reason,
                          (unsigned)app->policy.min_api_level,(unsigned)TINYRT_HOST_API_LEVEL);
    lv_obj_add_flag(modal.cancel,LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(modal.primary,LV_ALIGN_TOP_MID,0,316);
}
#endif

static void open_clicked(lv_event_t *e)
{
    if(!s_parent || s_adding || s_sliding || s_axis || s_confirming || s_incompatible ||
       lv_event_get_target_obj(e)!=s_slots[1]->image)return;
    s_adding=true;
    if(s_selected==app_count())lv_async_call(add_deferred,NULL);
    else if(s_selected<app_count()) {
#if CONFIG_TINYRT_REQUIRE_AOT
        if(s_catalog->apps[s_selected].execution_kind!=TINYRT_PACKAGE_EXEC_AOT) {
            show_incompatible(&s_catalog->apps[s_selected]);
            s_adding=false;
            return;
        }
#endif
        uint32_t session;
        if(svc_apps_launch(&s_catalog->apps[s_selected].app.id,&session)!=ESP_OK) {
            s_adding=false;
            ui_app_title_set(s_title,NULL,_(LV_I18N_APPS_FAILED),NULL,NULL,UI_FONT_ROLE_MENU_ITEM);
        }
    } else s_adding=false;
}
static void pointer(lv_event_t *e)
{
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
        lv_indev_get_point(indev,&s_press);
        s_pressed=ui_menu_host_back_edge(&s_press)==0;s_axis=0;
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
static void draw_confirmation(void)
{
    /* 只刷新当前确认对象，目录更新时不能把弹窗改成另一个应用。 */
    for (unsigned i = 0; i < app_count(); ++i) {
        if (same_id(&s_delete_id, &s_catalog->apps[i].app.id)) {
            set_modal_app_title(s_confirm_title, &s_catalog->apps[i]);
            break;
        }
    }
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
    if(s_confirm){
        lv_obj_add_flag(s_confirm,LV_OBJ_FLAG_HIDDEN);
        ui_app_title_set(s_confirm_title,NULL,"",NULL,NULL,UI_FONT_ROLE_MENU_ITEM);
    }
}
static void request_delete(lv_event_t *e)
{
    (void)e;
    if(!s_parent || s_adding || s_sliding || s_confirming || !s_catalog || s_selected>=app_count())return;
    /* 固定确认时的完整身份，目录刷新不能把目标换成新版或相邻应用。 */
    s_delete_id=s_catalog->apps[s_selected].app.id;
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
    if(!found){close_confirmation();ui_app_title_set(s_title,NULL,_(LV_I18N_APPS_CHANGED),NULL,NULL,UI_FONT_ROLE_MENU_ITEM);return;}
    uint32_t request;
    if(svc_apps_uninstall(&s_delete_id,&request)!=ESP_OK){s_delete_failed=true;draw_confirmation();return;}
    s_delete_request=request;s_deleting=true;s_delete_failed=false;draw_confirmation();
}
static void refresh(lv_timer_t *timer)
{
    (void)timer;if(!s_parent)return;
    if(s_management_retries && !s_adding && lv_tick_elaps(s_management_attempt)>=1000) {
        s_management_attempt=lv_tick_get();
        --s_management_retries;
        if(svc_apps_management_open()==ESP_OK)s_management_retries=0;
    }
    for(unsigned i=0;i<3;i++)show_cover(s_slots[i]);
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
    s_management_attempt=lv_tick_get();
    s_management_retries=svc_apps_management_open()==ESP_OK ? 0 : 3;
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
    /* 首次目录可能尚不可用，先按空目录显示中央添加卡。 */
    draw_selection();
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
    svc_apps_snapshot_free(s_catalog);svc_apps_snapshot_free(s_pending);s_catalog=s_pending=NULL;
    s_progress_slot=NULL;
    s_incompatible=NULL;
    s_parent=s_title=s_progress=s_delete=NULL;s_pressed=s_sliding=s_adding=false;
    s_confirm=s_confirm_title=s_confirm_hint=s_confirm_cancel=s_confirm_delete=NULL;
    s_confirming=s_deleting=s_delete_failed=false;s_delete_request=0;
    for(unsigned i=0;i<3;i++)s_slots[i]=NULL;
}
bool ui_menu_apps_modal_active(void){return s_parent && (s_confirming || s_incompatible);}
bool ui_menu_apps_back(void)
{
    if(!ui_menu_apps_modal_active())return false;
    if(s_incompatible)close_incompatible(NULL);
    else if(!s_deleting)close_confirmation();
    return true;
}
static void notify(int id,const void *data)
{
    (void)data;
    if(id!=UI_NOTIFY_LANG_CHANGED || !s_parent)return;
    ui_retranslate(s_parent);draw_selection();
    if(s_confirming)draw_confirmation();
}
const ui_menu_view_t ui_menu_games_view={.build=build,.destroy=destroy,.notify=notify,.horizontal_back=true};
