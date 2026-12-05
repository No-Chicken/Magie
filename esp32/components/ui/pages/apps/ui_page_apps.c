#include "ui_page_apps.h"
#include "ui_app_draw.h"
#include "ui_app_present.h"
#include "svc_apps.h"
#include "app_frame.h"
#include "app_perf.h"
#ifdef ESP_PLATFORM
#include "bsp_display.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif
#include "ui_helpers.h"
#include "ui_notify.h"
#include "menu/views/ui_menu_views.h"
#include "home/ui_page_home.h"
#include <string.h>
#include <stdlib.h>

typedef struct {
    uint32_t session, sequence, failed_at;
    lv_draw_buf_t *buffer;
    lv_obj_t *canvas, *message, *compatibility;
    tinyrt_draw_command_t *commands;
    uint32_t command_count, command_capacity;
    int32_t width, height;
    int32_t pointer_x,pointer_y;
    bool pointer_down, native_valid, direct, edge_claimed;
    int edge;
    lv_point_t press;
    uint32_t press_tick;
} app_view_t;
static app_view_t *s_view;
static lv_timer_t *s_timer;
#ifdef ESP_PLATFORM
static TaskHandle_t s_lvgl_task;
#endif
static uint32_t s_pending, s_last_seen;

void ui_page_apps_init_fonts(void)
{
    app_font_set_measure(ui_app_font_measure);
}

static void buffer_deleted(lv_event_t *e)
{
    app_view_t *view = lv_event_get_user_data(e);
    ui_app_present_stop(view->canvas);
    /* Canvas may remain visible during the screen exit animation. */
    lv_draw_buf_destroy(view->buffer);
    free(view->commands);
    lv_free(view);
}
static void return_to_list(void)
{
    if (lv_lib_pm_can_pop()) lv_lib_pm_pop();
    else lv_lib_pm_goto("apps");
}
static void draw_frame(app_view_t *v,const tinyrt_frame_t *frame,const app_font_t *font)
{
    if (!frame->count || frame->count > TINYRT_FRAME_MAX_COMMANDS) return;
    /* LVGL thread only; 16 faces stay off the task stack. */
    static ui_app_fonts_t fonts;
    ui_app_fonts_init(&fonts, font);
    if(ui_app_present_frame(v->canvas,frame,v->width,v->height,!v->direct,&fonts)) {
        v->direct=true;v->native_valid=false;return;
    }
    if(v->direct) {ui_app_present_stop(v->canvas);v->native_valid=false;v->direct=false;}
    if (frame->gfx_bytes) {
        v->native_valid = ui_app_draw_native_frame(v->canvas,frame,v->width,v->height,!v->native_valid,&fonts);
        return;
    }
    v->native_valid = false;
    size_t size = frame->count * sizeof(frame->commands[0]);
    lv_area_t region;
    bool bitmap_only = false;
    /* 只缓存命令，不再复制 120 KiB 图像。命令完全相同时，图像是唯一
     * 可变内容；文字、控件或位置有变化则恢复完整重绘。 */
    if (v->command_count == frame->count && !memcmp(v->commands, frame->commands, size)) {
        for (uint32_t i = 0; i < frame->count; i++) {
            const tinyrt_draw_command_t *c = &frame->commands[i];
            bool scaled=c->kind==TINYRT_DRAW_RGB565_SCALED;
            if (c->kind != TINYRT_DRAW_RGB565 && !scaled) continue;
            int32_t sw=scaled?c->source_w:c->w,sh=scaled?c->source_h:c->h;
            if (bitmap_only || sw < 1 || sw > 256 || sh < 1 || sh > 240 || c->w<1 || c->h<1 ||
                c->x < 0 || c->y < 0 || c->x > v->width-c->w || c->y > v->height-c->h ||
                frame->pixel_bytes != (uint32_t)sw*(uint32_t)sh*2u) {
                bitmap_only = false;
                break;
            }
            region = (lv_area_t){c->x, c->y, c->x+c->w-1, c->y+c->h-1};
            bitmap_only = true;
        }
    }
    ui_app_draw_frame_region(v->canvas, frame, v->width, v->height, bitmap_only ? &region : NULL, &fonts);
    if (v->command_capacity < frame->count) {
        tinyrt_draw_command_t *commands = realloc(v->commands, size);
        if (!commands) { v->command_count = 0; return; }
        v->commands = commands;
        v->command_capacity = frame->count;
    }
    int64_t copy_started=app_perf_now();
    memcpy(v->commands, frame->commands, size);
    app_perf_sample(APP_PERF_CACHE_COPY,copy_started,(uint32_t)size);
    v->command_count = frame->count;
}
static void frame_tick(lv_timer_t *timer)
{
    (void)timer;
    app_view_t *v = s_view;
    if (!v) return;
#ifdef ESP_PLATFORM
    /* 关闭直通失败时，静止 Guest 也要在下一轮重试，不能等待新帧。 */
    if(!v->direct && bsp_display_direct_active_get()) {
        ui_app_present_stop(NULL);v->native_valid=false;v->sequence=0;
        if(bsp_display_direct_active_get())return;
    }
#endif
    if(lv_display_get_screen_loading(NULL)) {
        ui_app_present_stop(v->canvas);v->direct=false;v->native_valid=false;return;
    }
    if (!v->session) { return_to_list(); return; }
#ifdef ESP_PLATFORM
    /* Capture only from the LVGL timer callback, never the event-loop task. */
    s_lvgl_task = xTaskGetCurrentTaskHandle();
#endif
    svc_apps_status_t state;
    if (svc_apps_status_get(&state) != ESP_OK) return;
    if (state.exited_session == v->session) { return_to_list(); return; }
    bool compatibility = state.session == v->session && state.state == SVC_APPS_RUNNING &&
                         state.fallback_reason != TINYRT_PACKAGE_FALLBACK_NONE;
    if (compatibility) lv_obj_remove_flag(v->compatibility, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(v->compatibility, LV_OBJ_FLAG_HIDDEN);
    if (state.session != v->session || (state.state != SVC_APPS_RUNNING && state.state != SVC_APPS_STARTING)) {
        ui_app_present_stop(v->canvas);v->direct=false;v->native_valid=false;
        if (!v->failed_at) {
            v->failed_at = lv_tick_get() ? lv_tick_get() : 1;
            const char *notice = state.session == v->session && state.notice == SVC_APPS_NOTICE_QUARANTINED
                ? "This version is disabled.\nUpdate or delete the app." : NULL;
            lv_label_set_text(v->message, notice ? notice :
                _(state.state == SVC_APPS_FAILED ? LV_I18N_APPS_FAILED : LV_I18N_APPS_STOPPED));
            lv_obj_remove_flag(v->message, LV_OBJ_FLAG_HIDDEN);
        } else if (lv_tick_elaps(v->failed_at) >= 1600) return_to_list();
        return;
    }
    /* 静止应用也要及时将弹窗送回系统合成；重新获取最近帧恢复底图。 */
    if(v->direct) {
#ifdef ESP_PLATFORM
        if(!bsp_display_direct_enabled_get()) {
            ui_app_present_stop(v->canvas);v->direct=false;v->native_valid=false;v->sequence=0;
        }
#endif
        lv_obj_t *layers[]={lv_layer_top(),lv_layer_sys()};
        for(unsigned l=0;l<2;l++)for(uint32_t i=0;i<lv_obj_get_child_count(layers[l]);i++)
            if(!lv_obj_has_flag(lv_obj_get_child(layers[l],(int32_t)i),LV_OBJ_FLAG_HIDDEN)) {
                ui_app_present_stop(v->canvas);v->direct=false;v->native_valid=false;v->sequence=0;
            }
        lv_obj_t *screen=lv_obj_get_parent(v->canvas);
        for(uint32_t i=0;i<lv_obj_get_child_count(screen);i++) {
            lv_obj_t *child=lv_obj_get_child(screen,(int32_t)i);
            if(child!=v->canvas && !lv_obj_has_flag(child,LV_OBJ_FLAG_HIDDEN)) {
                ui_app_present_stop(v->canvas);v->direct=false;v->native_valid=false;v->sequence=0;
            }
        }
    }
    lv_obj_add_flag(v->message,LV_OBJ_FLAG_HIDDEN);
    svc_apps_frame_lease_t lease = {0};
    if (svc_apps_frame_acquire(v->session, v->sequence, &lease) == ESP_OK) {
        int64_t draw_started=app_perf_now();
        draw_frame(v,lease.frame,lease.font);
        app_perf_sample(APP_PERF_DRAW,draw_started,0);
        v->sequence = lease.sequence;
        (void)svc_apps_frame_release(&lease);
        lv_obj_add_flag(v->message, LV_OBJ_FLAG_HIDDEN);
    }
}
static void touched(lv_event_t *e)
{
    if (!s_view || !s_view->session || lv_display_get_screen_loading(NULL)) return;
    if(lv_event_get_target(e)!=s_view->canvas)return;
    lv_event_code_t code=lv_event_get_code(e);
    if(code==LV_EVENT_PRESS_LOST){
        if(s_view->pointer_down)(void)svc_apps_input(s_view->session,5,0,0);
        s_view->pointer_down=false;s_view->edge=0;s_view->edge_claimed=false;return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    lv_area_t area;
    lv_obj_get_coords(s_view->canvas, &area);
    int32_t x=point.x-area.x1, y=point.y-area.y1;
    bool inside=x>=0&&y>=0&&x<s_view->width&&y<s_view->height;
    if(!inside){
        if(s_view->pointer_down)(void)svc_apps_input(s_view->session,5,0,0);
        s_view->pointer_down=false;s_view->edge=0;s_view->edge_claimed=false;return;
    }
    /* 边缘首触先保留，确认不是返回后才交给 Guest，避免游戏先误触。 */
    if(code==LV_EVENT_PRESSED) {
        s_view->press=point;s_view->press_tick=lv_tick_get();
        s_view->edge=svc_apps_edge_owned(s_view->session) ? 0 : ui_back_edge(s_view->canvas,&point);
        s_view->edge_claimed=false;
        if(s_view->edge)return;
    } else if(s_view->edge) {
        int dx=point.x-s_view->press.x,dy=point.y-s_view->press.y;
        int inward=dx*s_view->edge;
        if(inward>=12 && LV_ABS(dx)>LV_ABS(dy)*2)s_view->edge_claimed=true;
        if(code==LV_EVENT_RELEASED) {
            bool back=s_view->edge_claimed && inward>=64 && LV_ABS(dx)>LV_ABS(dy)*2;
            bool claimed=s_view->edge_claimed;
            s_view->edge=0;s_view->edge_claimed=false;
            if(back){return_to_list();return;}
            if(claimed)return;
        } else if(s_view->edge_claimed)return;
        else if(LV_ABS(dx)<12 && LV_ABS(dy)<12 && lv_tick_elaps(s_view->press_tick)<120)return;
        /* 普通边缘点击、纵向拖动或静止按住 120 ms 后补交按下。
         * 一旦交给 Guest，本次触摸不再参与返回，长按也能继续计时。 */
        s_view->edge=0;
        if(svc_apps_input(s_view->session,3,s_view->press.x-area.x1,s_view->press.y-area.y1)!=ESP_OK)return;
        s_view->pointer_down=true;
        s_view->pointer_x=s_view->press.x-area.x1;s_view->pointer_y=s_view->press.y-area.y1;
    }
    int32_t kind;
    if(code==LV_EVENT_PRESSED){s_view->pointer_down=true;kind=3;}
    else if(code==LV_EVENT_PRESSING){
        if(!s_view->pointer_down||(x==s_view->pointer_x&&y==s_view->pointer_y))return;
        kind=4;
    } else if(code==LV_EVENT_RELEASED){
        if(!s_view->pointer_down)return;
        s_view->pointer_down=false;kind=1;
    } else return;
    s_view->pointer_x=x;s_view->pointer_y=y;
    if(svc_apps_input(s_view->session,kind,x,y)!=ESP_OK)s_view->pointer_down=false;
}
static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);
    uint32_t session = s_pending;
    s_pending = 0; /* One-shot token; pop after charger never restarts the app. */
    app_view_t *v = lv_malloc(sizeof(*v));
    if (!v) { if (session) svc_apps_stop(session); return; }
    memset(v,0,sizeof(*v));
    v->width = lv_display_get_horizontal_resolution(NULL);
    v->height = lv_display_get_vertical_resolution(NULL);
    v->buffer = lv_draw_buf_create((uint32_t)v->width,(uint32_t)v->height,LV_COLOR_FORMAT_RGB565,LV_STRIDE_AUTO);
    if (!v->buffer) { lv_free(v); if (session) svc_apps_stop(session); return; }
    v->session = session;
    v->canvas = lv_canvas_create(screen);
    lv_canvas_set_draw_buf(v->canvas,v->buffer);
    lv_obj_center(v->canvas);
    lv_obj_add_flag(v->canvas,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(v->canvas,LV_OBJ_FLAG_SCROLLABLE);
    lv_canvas_fill_bg(v->canvas,lv_color_black(),LV_OPA_COVER);
    lv_obj_add_event_cb(v->canvas,buffer_deleted,LV_EVENT_DELETE,v);
    lv_obj_add_event_cb(v->canvas,touched,LV_EVENT_RELEASED,NULL);
    lv_obj_add_event_cb(v->canvas,touched,LV_EVENT_PRESSED,NULL);
    lv_obj_add_event_cb(v->canvas,touched,LV_EVENT_PRESSING,NULL);
    lv_obj_add_event_cb(v->canvas,touched,LV_EVENT_PRESS_LOST,NULL);
    v->message=ui_i18n_label(screen,session?LV_I18N_APPS_STARTING:LV_I18N_APPS_STOPPED);
    lv_obj_set_width(v->message,v->width-100);
    lv_obj_set_style_text_align(v->message,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_center(v->message);
    lv_obj_remove_flag(v->message,LV_OBJ_FLAG_CLICKABLE);
    v->compatibility=ui_label(screen,"Compatibility mode - lower speed");
    ui_apply_font(v->compatibility,UI_FONT_ROLE_CAPTION);
    lv_obj_set_style_text_color(v->compatibility,lv_color_hex(0xffcc55),0);
    lv_obj_align(v->compatibility,LV_ALIGN_TOP_MID,0,76);
    lv_obj_remove_flag(v->compatibility,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(v->compatibility,LV_OBJ_FLAG_HIDDEN);
    s_view=v;
    /* Ready events drive normal frames; bounded fallback also handles status
     * changes and a full event queue after the last produced frame. */
    s_timer=lv_timer_create(frame_tick,50,NULL);
    if (!s_timer && session) svc_apps_stop(session);
}
static void destroy(void)
{
    if(s_view)ui_app_present_stop(s_view->canvas);
    if (s_view && s_view->session) svc_apps_stop(s_view->session);
    if (s_timer) lv_timer_delete(s_timer);
    s_timer=NULL;
#ifdef ESP_PLATFORM
    s_lvgl_task=NULL;
#endif
    s_view=NULL; /* Buffer belongs to retiring canvas until LV_EVENT_DELETE. */
}
void ui_page_apps_frame_ready(void)
{
    app_frame_notification_clear();
    if (s_timer) {
        lv_timer_ready(s_timer);
#ifdef ESP_PLATFORM
        if (s_view && s_view->session && s_lvgl_task) xTaskNotifyGive(s_lvgl_task);
#endif
    }
}
static void list_build(lv_obj_t *screen)
{
    /* Reuse Home's vertical drawer, not a standalone horizontal page return. */
    ui_page_home.build(screen);
    ui_page_home_open_app_hall();
}
static void list_destroy(void) { ui_page_home.destroy(); }
static void list_notify(int id,const void *data) { ui_page_home.on_notify(id,data); }
const lv_lib_pm_page_t ui_page_apps={.name="app",.build=build,.destroy=destroy};
const lv_lib_pm_page_t ui_page_apps_list={.name="apps",.build=list_build,.destroy=list_destroy,.on_notify=list_notify};

void ui_page_apps_show_session(uint32_t session)
{
    if (!session || session==s_last_seen || ui_menu_host_busy() || ui_page_apps_busy()) return;
    const char *current=lv_lib_pm_current();
    if (!current || !strcmp(current,"startup") || !strcmp(current,"shutdown") || lv_display_get_screen_loading(NULL)) return;
    s_last_seen=session;
    if (s_view && !strcmp(current,"app")) {
        /* The service already stopped the old guest. Keep Canvas ownership,
         * reset sequence, and accept only the new generation from now on. */
        svc_apps_stop(s_view->session);
        s_view->session=session;s_view->sequence=0;s_view->failed_at=0;
        s_view->pointer_down=false;s_view->edge=0;s_view->edge_claimed=false;
        s_view->command_count=0;
        lv_canvas_fill_bg(s_view->canvas,lv_color_black(),LV_OPA_COVER);
        s_view->native_valid=false;
        return;
    }
    s_pending=session;
    /* 返回大厅只记入历史；不能先构建一个冷封面的大厅再进入游戏。 */
    if (lv_lib_pm_push_with_return("app","apps") != ESP_OK) {
        s_pending=0;s_last_seen=0;
    }
}
void ui_page_apps_poll(void)
{
    if (lv_display_get_screen_loading(NULL)) return;
    svc_apps_status_t state;
    if (svc_apps_status_get(&state)==ESP_OK && (state.state==SVC_APPS_STARTING || state.state==SVC_APPS_RUNNING))
        ui_page_apps_show_session(state.session);
}
