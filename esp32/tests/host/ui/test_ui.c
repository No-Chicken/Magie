#include "test_navigation.h"
#include "ui_internal.h"
#include "fake_ui_events.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _MSC_VER
#include <crtdbg.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include "lvgl.h"
#include "src/misc/lv_text_private.h"
#include "lv_lib_sheet.h"
#include "lv_lib_animation.h"
#include "menu/ui_menu_host.h"
#include "menu/ui_menu_root.h"
#include "menu/views/ui_menu_views.h"
#include "menu/views/ui_transfer_state.h"
#include "ui_icons.h"
#include "ui_notify.h"
#include "ui_language.h"
#include "svc_settings.h"
#include "svc_hwtest.h"
#include "svc_power.h"
#include "home/ui_page_home_panel.h"
#include "svc_power.h"
#include "svc_apps.h"
#include "ui_asset_picker.h"
#include "home/ui_page_home.h"
#include "system/ui_page_charge.h"
#include "common/ui_charge_ring.h"
void test_dispatch_charger(bool usb, bool charging);
void test_dispatch_charger_pending(bool usb, bool charging);
void test_dispatch_button(unsigned kind);
void test_poll_ui(void);
void test_system_pages(void);
void test_font_pixels(void);
void test_charge_navigation(void);
void test_apps_idle_charge(void);
void test_apps_hall(void);
void test_apps_transfer_visuals(void);
void test_ui_debug_privacy(void);
void simulator_apps_catalog_set(unsigned count);
void simulator_apps_receive_set(svc_apps_receive_status_t,svc_apps_connection_t);

/* 标准 assert 在 Windows CRT 失败时可能弹窗；自动回归必须立即返回失败。 */
#undef assert
#define assert(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    exit(1); \
} } while (0)

static lv_indev_t *pointer;
static lv_indev_data_t input;
static lv_obj_t *sheet;
static svc_ota_status_t ota;
static svc_assets_status_t asset;
static int enabled, resets, transfer_status_reads, reboots;
static esp_err_t disable_error;
static int64_t now_us;
static bool mic_requested, mic_blocked, mic_indicator_seen;
static const char *saved_language = "en";
static bool language_save_fails;
const char *svc_settings_language_get(void) { return saved_language; }
static bool reset_save_fails;
static unsigned settings_resets;
esp_err_t svc_settings_reset(void)
{
    if (reset_save_fails) return ESP_FAIL;
    for(int i=0;i<SVC_GESTURE_COUNT;i++) svc_settings_action_set(i,i);
    svc_settings_brightness_set(25); svc_settings_volume_set(50);
    svc_settings_lock_timeout_set(120);
    svc_settings_screen_off_set(false);
    svc_settings_charge_screen_set(true); saved_language="en"; settings_resets++; return ESP_OK;
}
esp_err_t svc_settings_language_set(const char *code)
{
    if (language_save_fails) return ESP_FAIL;
    saved_language = code;
    return ESP_OK;
}
int64_t esp_timer_get_time(void) { return now_us; }
esp_err_t svc_ota_enable(bool firmware) { (void)firmware; enabled++; ota.connected = false; return ESP_OK; }
esp_err_t svc_ota_disable(void) {
    if(disable_error) return disable_error;
    enabled=0; ota=(svc_ota_status_t){0}; asset=(svc_assets_status_t){0}; return ESP_OK;
}
esp_err_t svc_ota_close_idle(void) {
    if(ota.state==SVC_OTA_STATE_RECEIVING || asset.state==SVC_ASSETS_STATE_RECEIVING) return ESP_ERR_INVALID_STATE;
    return svc_ota_disable();
}
esp_err_t svc_ota_status_get(svc_ota_status_t *out) { transfer_status_reads++; *out = ota; return ESP_OK; }
esp_err_t svc_assets_status_get(svc_assets_status_t *out) { *out = asset; return ESP_OK; }
esp_err_t svc_ota_reboot(void) { reboots++; return ESP_OK; }
int app_event_post(int id, const void *data, size_t size)
{
    (void)id; (void)data; (void)size;
    ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
    return 0;
}
static void read_pointer(lv_indev_t *i, lv_indev_data_t *data) { (void)i; *data = input; }
static lv_draw_buf_t *capture_frame;
static void flush(lv_display_t *d, const lv_area_t *area, uint8_t *data)
{
    if(capture_frame) {
        const uint16_t *pixels=(const uint16_t *)data;
        for(int y=area->y1;y<=area->y2;y++)for(int x=area->x1;x<=area->x2;x++) {
            uint16_t color=*pixels++;uint8_t *dst=capture_frame->data+y*capture_frame->header.stride+x*3;
            unsigned b=color&31,g=(color>>5)&63,r=(color>>11)&31;
            dst[0]=(uint8_t)((b<<3)|(b>>2));dst[1]=(uint8_t)((g<<2)|(g>>4));dst[2]=(uint8_t)((r<<3)|(r>>2));
        }
    }
    lv_display_flush_ready(d);
}
static void tick(int ms)
{
    for (int i = 0; i < ms; i += 10) {
        now_us += 10000;
        lv_tick_inc(10);
        lv_timer_handler();
    }
}
static void touch(int x, int y, bool down)
{
    input.point.x = x; input.point.y = y;
    input.state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    lv_indev_read(pointer);
    tick(30);
}
static void count_fade_done(lv_anim_t *a)
{
    int *count=lv_anim_get_user_data(a);
    (*count)++;
}
static void test_fade_isolation(lv_obj_t *parent)
{
    lv_obj_t *a=lv_obj_create(parent), *b=lv_obj_create(parent);
    int a_done=0, b_done=0;
    lv_obj_align(a,LV_ALIGN_TOP_LEFT,0,0);
    lv_anim_t slide;lv_anim_init(&slide);lv_anim_set_var(&slide,a);
    lv_anim_set_values(&slide,-100,0);lv_anim_set_duration(&slide,200);
    lv_anim_set_exec_cb(&slide,(lv_anim_exec_xcb_t)lv_obj_set_x);lv_anim_start(&slide);
    assert(lv_lib_anim_fade_to(a,0,100,count_fade_done,&a_done));
    assert(lv_lib_anim_fade_to(b,0,100,count_fade_done,&b_done));
    tick(40);
    lv_opa_t interrupted=lv_obj_get_style_opa(a,0);
    assert(interrupted>0 && interrupted<255);
    lv_lib_anim_fade_cancel(a);
    lv_lib_anim_fade_cancel(NULL); /* 不能误用 LVGL NULL 通配删除其它对象动画。 */
    tick(250);
    assert(a_done==0 && b_done==1);
    assert(lv_obj_get_style_opa(a,0)==interrupted);
    assert(lv_obj_get_style_opa(b,0)==0);
    assert(lv_obj_get_x(a)==0); /* 取消透明度不取消位移动画。 */
    assert(lv_lib_anim_fade_to(a,255,100,count_fade_done,&a_done));
    assert(lv_obj_get_style_opa(a,0)==interrupted);
    tick(150);
    assert(a_done==1 && lv_obj_get_style_opa(a,0)==255);
    assert(!lv_lib_anim_fade_to(NULL,0,100,NULL,NULL));
    lv_obj_delete(a); lv_obj_delete(b);
    puts("PASS fade callback isolation, cancellation and resume from current opacity");
}
static void tap(int x, int y)
{
    touch(x, y, true);
    tick(100);
    touch(x, y, false);
    tick(750);
}
void test_pointer_tap(int x, int y) { tap(x, y); }
void test_pointer_down(int x,int y) { touch(x,y,true); }
void test_pointer_up(int x,int y) { touch(x,y,false); }
void test_pointer_hold(int x, int y, unsigned ms)
{ touch(x,y,true); tick((int)ms); touch(x,y,false); tick(100); }
void test_pointer_swipe(int from_x, int to_x, int y)
{
    touch(from_x,y,true);
    for(int i=1;i<=10;i++) touch(from_x+(to_x-from_x)*i/10,y,true);
    touch(to_x,y,false);
    tick(300);
}

static void drag_down(void);
static void test_charger_transition_timing(void)
{
    lv_lib_pm_init();
    assert(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    assert(lv_lib_pm_register(&ui_page_charge)==ESP_OK);
    assert(test_goto_without_animation("home")==ESP_OK);
    tick(300);
    test_dispatch_charger(false,false);
    const int delays[] = {0,10,100,240,300};
    for (int i=0;i<30;++i) {
        /* 同一轮只消费最新状态，event payload 已被测试桩覆盖。 */
        test_dispatch_charger_pending(true,true);
        test_dispatch_charger_pending(false,false);
        test_dispatch_charger_pending(true,true);
        assert(!strcmp(lv_lib_pm_current(),"home"));
        /* 静置很久后插线也不跳页：只播环，从插线时刻重新计 15 秒。 */
        tick(16000); test_poll_ui();
        assert(!strcmp(lv_lib_pm_current(),"home") && ui_charge_ring_active());
        lv_obj_t *ring=lv_obj_get_child(lv_layer_top(),-1);
        assert(!lv_obj_has_flag(ring,LV_OBJ_FLAG_CLICKABLE));
        tick(3000); assert(!ui_charge_ring_active());
        tick(12500); test_poll_ui();
        assert(!strcmp(lv_lib_pm_current(),"charge"));
        tick(delays[i%5]);
        bool loading=lv_display_get_screen_loading(NULL)!=NULL;
        test_dispatch_charger(false,false);
        if (loading) assert(!strcmp(lv_lib_pm_current(),"charge"));
        tick(300); test_poll_ui(); tick(300);
        assert(!strcmp(lv_lib_pm_current(),"home"));
        assert(!lv_lib_pm_can_pop());
        /* 没有新插线边沿时，不因残留状态再弹出充电页。 */
        test_poll_ui();
        assert(!strcmp(lv_lib_pm_current(),"home"));
    }
    ui_charge_ring_play_full(); tick(1000); assert(ui_charge_ring_active());
    tick(1600); assert(!ui_charge_ring_active());
    /* 播放中拔线：200 ms 内淡出；快速插拔只留一个环。 */
    test_dispatch_charger(true,true); test_poll_ui(); assert(ui_charge_ring_active());
    test_dispatch_charger(false,false); tick(300); test_poll_ui(); assert(!ui_charge_ring_active());
    uint32_t top=lv_obj_get_child_count(lv_layer_top());
    for(int i=0;i<10;++i){test_dispatch_charger(true,true);test_dispatch_charger(false,false);}
    test_dispatch_charger(true,true); tick(50);
    assert(lv_obj_get_child_count(lv_layer_top())==top+1);
    /* 展示页不被自动锁屏顶掉：变暗、全黑，触摸唤醒。 */
    tick(3000); assert(!ui_charge_ring_active()); tick(13000); test_poll_ui();
    assert(!strcmp(lv_lib_pm_current(),"charge"));
    tick(800); /* 静置很久才进页也不能一进来就是黑的。 */
    assert(!lv_obj_has_flag(lv_obj_get_child(lv_screen_active(),0),LV_OBJ_FLAG_HIDDEN));
    mic_requested=true;
    test_poll_ui();
    assert(mic_indicator_seen);
    tick(700000); test_poll_ui(); tick(600);
    assert(mic_blocked && !mic_requested);
    assert(!strcmp(lv_lib_pm_current(),"charge") && !ui_page_home_is_locked());
    assert(lv_obj_has_flag(lv_obj_get_child(lv_screen_active(),0),LV_OBJ_FLAG_HIDDEN));
    touch(233,233,true); touch(233,233,false); tick(600);
    assert(!mic_blocked);
    assert(!lv_obj_has_flag(lv_obj_get_child(lv_screen_active(),0),LV_OBJ_FLAG_HIDDEN));
    test_dispatch_charger(false,false); tick(300); test_poll_ui(); tick(300);
    assert(!strcmp(lv_lib_pm_current(),"home"));
    ui_page_home.destroy(); lv_obj_clean(lv_screen_active());
    puts("PASS plugging plays the ring without leaving the page; charge page survives auto-lock and sleeps");
}
static void tap_text(const char *text);
static void test_transfer_event_protection(void)
{
    lv_lib_pm_init();
    assert(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    assert(lv_lib_pm_register(&ui_page_charge)==ESP_OK);
    assert(test_goto_without_animation("home")==ESP_OK); tick(300);
    test_dispatch_charger(false,false);
    sheet=lv_obj_get_child(lv_screen_active(),0);
    /* 快捷入口已经点击、抽屉仍在动画时，也不能被插线事件抢走。 */
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_TOP,false); tick(100);
    touch(118,313,true); touch(118,313,false);
    test_dispatch_charger(true,true);
    assert(!strcmp(lv_lib_pm_current(),"home"));
    tick(700); assert(ui_menu_host_active() && enabled==0);
    ui_menu_host_pop();
    test_dispatch_charger(false,false);

    for (int phase=0;phase<5;++phase) {
        ota=(svc_ota_status_t){0}; asset=(svc_assets_status_t){0};
        lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
        assert(ui_menu_host_push(&ui_menu_transfer_view)==ESP_OK);
        if(phase==1) ota.connected=true;
        if(phase==2) ota=(svc_ota_status_t){.started_us=now_us+1,.state=SVC_OTA_STATE_RECEIVING,.received=42,.total=100};
        if(phase==3) ota=(svc_ota_status_t){.started_us=now_us+1,.state=SVC_OTA_STATE_FAILED,.err=ESP_FAIL};
        if(phase==4) asset=(svc_assets_status_t){.started_us=now_us+1,.state=SVC_ASSETS_STATE_RECEIVING,.received=42,.total=100};
        tick(300); lv_obj_t *before=lv_screen_active();
        test_dispatch_charger(true,true); test_dispatch_charger(true,false);
        test_dispatch_charger(false,false); test_dispatch_charger(true,true);
        for(unsigned key=0;key<3;++key) test_dispatch_button(key);
        drag_down();
        tick(16000); test_poll_ui(); tick(300);
        assert(lv_screen_active()==before && !strcmp(lv_lib_pm_current(),"home"));
        assert(ui_menu_host_busy() && enabled==1 && !lv_lib_sheet_is_home(sheet));
        disable_error=ESP_FAIL; tap_text(_(LV_I18N_TRANSFER_CANCEL));
        test_dispatch_charger(false,false); test_dispatch_charger(true,true); test_poll_ui();
        assert(ui_menu_host_busy() && enabled==1 && lv_screen_active()==before);
        disable_error=ESP_OK; tap_text(_(LV_I18N_TRANSFER_CANCEL));
        assert(!ui_menu_host_busy() && enabled==0);
        /* 解锁后恢复正常的15秒空闲充电跳转，拔线可回Home。 */
        tick(16000); test_poll_ui(); tick(300); assert(!strcmp(lv_lib_pm_current(),"charge"));
        test_dispatch_charger(false,false); tick(300); assert(!strcmp(lv_lib_pm_current(),"home"));
        sheet=lv_obj_get_child(lv_screen_active(),0);
    }
    ui_page_home.destroy(); lv_obj_clean(lv_screen_active());
    puts("PASS OTA pending/active blocks charger, idle, keys and gestures; Cancel alone exits; failed stop stays");
}
static int gif_touch_returns;
static void fake_gif_long(lv_event_t *e)
{
    (void)e;
    gif_touch_returns++;
    lv_lib_pm_pop();
}
static void fake_gif_build(lv_obj_t *screen)
{
    lv_obj_remove_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(screen,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen,fake_gif_long,LV_EVENT_LONG_PRESSED,NULL);
}
static const lv_lib_pm_page_t fake_gif={.name="gif",.build=fake_gif_build};
static void test_home_held_touch(void)
{
    lv_lib_pm_init();
    assert(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    assert(lv_lib_pm_register(&fake_gif)==ESP_OK);
    assert(lv_lib_pm_goto("home")==ESP_OK); tick(500);
    touch(233,233,false); tick(100);
    touch(233,233,true); tick(2400);
    assert(strcmp(lv_lib_pm_current(),"gif")==0 && gif_touch_returns==0);
    touch(233,233,false); tick(100);
    touch(233,233,true); tick(600);
    assert(gif_touch_returns==1);
    touch(233,233,false); tick(500);
    ui_page_home.destroy();
    puts("PASS one held Home touch switches once and waits for release on GIF");
}
static void go_home(void) { lv_lib_sheet_set_position(sheet, LV_LIB_SHEET_POS_HOME, true); }
static void state_cb(lv_obj_t *obj, lv_lib_sheet_state_t state)
{
    (void)obj;
    ui_menu_host_set_active(state == LV_LIB_SHEET_SETTLED_BOTTOM);
    if (state == LV_LIB_SHEET_SETTLED_HOME) {
        resets++;
        ui_menu_host_reset();
    }
}
static lv_obj_t *host(void) { return lv_obj_get_child(lv_lib_sheet_get_bottom_content(sheet), 0); }
static lv_obj_t *root(void) { return lv_obj_get_child(host(), 0); }
static lv_obj_t *track(void) { return lv_obj_get_child(root(), 2); }
static lv_obj_t *ball(void) { return lv_obj_get_child(root(), 0); }
static lv_obj_t *find_text(lv_obj_t *parent, const char *text)
{
    if (lv_obj_check_type(parent, &lv_label_class) && !strcmp(lv_label_get_text(parent), text)) return parent;
    for (uint32_t i=0; i<lv_obj_get_child_count(parent); ++i) {
        lv_obj_t *found=find_text(lv_obj_get_child(parent,i),text);
        if(found) return found;
    }
    return NULL;
}
static lv_point_t text_tap_point(const char *text)
{
    lv_obj_t *label=find_text(host(),text); assert(label);
    lv_obj_scroll_to_view(lv_obj_get_parent(label),LV_ANIM_OFF); tick(80);
    lv_obj_update_layout(label);
    lv_area_t a; lv_obj_get_coords(label,&a);
    return (lv_point_t){(a.x1+a.x2)/2,(a.y1+a.y2)/2};
}
static void tap_text(const char *text)
{
    lv_point_t p=text_tap_point(text);
    tap(p.x,p.y);
}
static void swipe_horizontal(int from, int to, int y)
{
    touch(from,y,true);
    for(int step=1;step<=10;++step) touch(from+(to-from)*step/10,y,true);
    touch(to,y,false); tick(400);
}
static const void *visible_wallpaper(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_update_layout(screen);
    for (uint32_t i = 0; i < lv_obj_get_child_count(screen); i++) {
        lv_obj_t *child = lv_obj_get_child(screen, i);
        if (lv_obj_check_type(child, &lv_image_class) &&
            lv_obj_get_x_aligned(child) == 0) return lv_image_get_src(child);
    }
    return NULL;
}
static void test_wallpaper_restore(void)
{
    extern uint16_t test_wallpaper_count;
    extern const lv_image_dsc_t *test_wallpapers[3];
    static const uint16_t pixels[] = {0xf800, 0x07e0, 0x001f};
    lv_image_dsc_t images[3];
    for (unsigned i = 0; i < 3; i++) {
        images[i] = (lv_image_dsc_t){
            .header = {.magic=LV_IMAGE_HEADER_MAGIC, .cf=LV_COLOR_FORMAT_RGB565, .w=1, .h=1, .stride=2},
            .data_size = 2, .data = (const uint8_t *)&pixels[i]
        };
        test_wallpapers[i] = &images[i];
    }
    test_wallpaper_count = 3;
    lv_lib_pm_init();
    assert(lv_lib_pm_register(&ui_page_home) == ESP_OK);
    assert(lv_lib_pm_register(&fake_gif) == ESP_OK);
    assert(test_goto_without_animation("home") == ESP_OK);
    assert(visible_wallpaper() == &images[0]);
    swipe_horizontal(100, 380, 233);
    assert(visible_wallpaper() == &images[2]);
    assert(test_goto_without_animation("gif") == ESP_OK);
    assert(test_goto_without_animation("home") == ESP_OK);
    assert(visible_wallpaper() == &images[2]);
    test_wallpaper_count = 2;
    ui_page_home.on_notify(UI_NOTIFY_ASSETS_CHANGED, NULL);
    assert(visible_wallpaper() == &images[1]);
    test_wallpapers[0] = NULL;
    swipe_horizontal(380, 100, 233);
    assert(visible_wallpaper() == &images[1]);
    assert(test_goto_without_animation("gif") == ESP_OK);
    test_wallpapers[0] = &images[0];
    test_wallpaper_count = 3;
    assert(test_goto_without_animation("home") == ESP_OK);
    assert(visible_wallpaper() == &images[1]);
    assert(test_goto_without_animation("gif") == ESP_OK);
    test_wallpaper_count = 0;
    puts("PASS wallpaper swipe, page rebuild, catalog shrink and failed decode");
}
static void firmware_tap(int x, int y)
{
    touch(x, y, true);
    touch(x, y, false);
}

static void test_hidden_hardware_page(void)
{
    extern bool test_hwtest_pogo_low;
    extern esp_err_t test_hwtest_pogo_begin_error;
    extern unsigned test_hwtest_imu_reads;
    const char *title = _(LV_I18N_HWTEST_TITLE);
    lv_obj_t *firmware = find_text(host(), _(LV_I18N_VERSION_FIRMWARE));
    assert(firmware && !find_text(host(), title));
    lv_obj_t *row = lv_obj_get_parent(firmware);
    lv_obj_t *tinyrt = find_text(host(), _(LV_I18N_VERSION_TINYRT));
    assert(tinyrt && !lv_obj_has_flag(lv_obj_get_parent(tinyrt), LV_OBJ_FLAG_CLICKABLE));
    lv_obj_scroll_to_view(row, LV_ANIM_OFF);
    tick(100);
    lv_area_t area;
    lv_obj_get_coords(row, &area);
    int x = (area.x1 + area.x2) / 2;
    int y = (area.y1 + area.y2) / 2;
    uint32_t base_color = lv_color_to_u32(lv_obj_get_style_bg_color(row, LV_PART_MAIN));
    touch(x, y, true);
    assert(lv_obj_has_state(row, LV_STATE_PRESSED));
    assert(lv_color_to_u32(lv_obj_get_style_bg_color(row, LV_PART_MAIN)) == base_color);
    touch(x, y, false);
    for (int i = 0; i < 8; ++i) firmware_tap(x, y);
    assert(!find_text(host(), title));
    test_pointer_hold(x, y, 600);
    assert(!find_text(host(), title));

    tick(1510);
    for (int i = 0; i < 9; ++i) firmware_tap(x, y);
    assert(!find_text(host(), title));
    /* 上次松手和下次按下各推进 30 ms，两次松手间隔正好 1500 ms。 */
    tick(1440);
    firmware_tap(x, y);
    assert(find_text(host(), title));
    tap_text(_(LV_I18N_HWTEST_MIC));
    assert(svc_hwtest_mic_running() && find_text(host(), "Level 37%"));

    lv_obj_t *pogo = find_text(host(), _(LV_I18N_HWTEST_POGO));
    assert(pogo);
    row = lv_obj_get_parent(pogo);
    lv_obj_t *list = lv_obj_get_parent(row);
    lv_obj_scroll_to_y(list, 200, LV_ANIM_OFF);
    tick(100);
    lv_obj_get_coords(row, &area);
    x = (area.x1 + area.x2) / 2;
    y = (area.y1 + area.y2) / 2;
    touch(x, y, true);
    tick(100);
    assert(test_hwtest_pogo_low && find_text(host(), "TX LOW  RX low"));
    touch(x, y, false);
    assert(!test_hwtest_pogo_low);

    touch(x, y, true);
    assert(test_hwtest_pogo_low);
    touch(x, y + 24, true);
    assert(lv_obj_get_scroll_y(list) < 200 && !test_hwtest_pogo_low);
    touch(x, y + 24, false);

    lv_obj_scroll_to_y(list, 200, LV_ANIM_OFF);
    tick(140);
    touch(x, y, true);
    assert(test_hwtest_pogo_low);
    lv_indev_reset(pointer, NULL);
    assert(!test_hwtest_pogo_low);
    touch(x, y, false);
    touch(x, y, true);
    assert(test_hwtest_pogo_low);
    ui_menu_host_pop();
    assert(!test_hwtest_pogo_low && !svc_hwtest_mic_running());
    touch(x, y, false);
    unsigned reads_after_exit = test_hwtest_imu_reads;
    tick(250);
    assert(test_hwtest_imu_reads == reads_after_exit);
    assert(!find_text(host(), title) && find_text(host(), _(LV_I18N_VERSION_FIRMWARE)));

    /* 重新进入版本页要重新累计十次。Pogo 打开失败时其他测试可用。 */
    firmware = find_text(host(), _(LV_I18N_VERSION_FIRMWARE));
    lv_obj_get_coords(lv_obj_get_parent(firmware), &area);
    x = (area.x1 + area.x2) / 2;
    y = (area.y1 + area.y2) / 2;
    for (int i = 0; i < 9; ++i) firmware_tap(x, y);
    assert(!find_text(host(), title));
    test_hwtest_pogo_begin_error = ESP_FAIL;
    firmware_tap(x, y);
    assert(find_text(host(), title) && find_text(host(), "TX ERR  RX --"));
    tap_text(_(LV_I18N_HWTEST_POGO));
    assert(!test_hwtest_pogo_low);
    tap_text(_(LV_I18N_HWTEST_MIC));
    assert(svc_hwtest_mic_running());
    swipe_horizontal(440, 100, 240);
    assert(!svc_hwtest_mic_running() && find_text(host(), _(LV_I18N_VERSION_FIRMWARE)));
    test_hwtest_pogo_begin_error = ESP_OK;
    puts("PASS hidden hardware tests, Pogo hold/scroll/reset and exit cleanup");
}
static lv_obj_t *transfer_widget(int index) { return lv_obj_get_child(lv_obj_get_child(host(), 1), index); }
static const char *action_text(void) { return lv_label_get_text(lv_obj_get_child(transfer_widget(5), 0)); }
static void assert_cancel_color(void)
{
    assert((lv_color_to_u32(lv_obj_get_style_bg_color(transfer_widget(5),0)) & 0xffffff)==0x70362c);
}
static void drag_down(void)
{
    touch(233,25,true);
    for(int y=45;y<=345;y+=20) touch(233,y,true);
    touch(233,345,false); tick(750);
}
static uint32_t icon_color(int index)
{
    lv_obj_t *label=lv_obj_get_child(lv_obj_get_child(track(),index),0);
    return lv_color_to_u32(lv_obj_get_style_text_color(label,0)) & 0xffffff;
}
static void snapshot(const char *path)
{
    lv_draw_buf_t *buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    assert(buf);
    unsigned w = buf->header.w, h = buf->header.h;
    unsigned stride = (w * 3 + 3) & ~3u;
    uint8_t hdr[54] = { 'B','M' };
    uint32_t size = 54 + h * stride;
    memcpy(hdr + 2, &size, 4);
    hdr[10] = 54; hdr[14] = 40;
    memcpy(hdr + 18, &w, 4); memcpy(hdr + 22, &h, 4);
    hdr[26] = 1; hdr[28] = 24;
    FILE *f = fopen(path, "wb");
    assert(f);
    fwrite(hdr, 1, 54, f);
    uint8_t zero[3] = {0};
    for (int y = (int)h - 1; y >= 0; --y) {
        fwrite(buf->data + y * buf->header.stride, 1, w * 3, f);
        fwrite(zero, 1, stride - w * 3, f);
    }
    fclose(f);
    lv_draw_buf_destroy(buf);
}
static void round_snapshot(const char *path,bool include_top)
{
    /* The production frame is rendered before applying the physical panel's
     * circular aperture. No guest coordinates or controls are repositioned. */
    lv_draw_buf_t *buf=lv_snapshot_take(lv_screen_active(),LV_COLOR_FORMAT_RGB888);
    assert(buf && buf->header.w==466 && buf->header.h==466);
    if(include_top) {
        capture_frame=buf;lv_obj_invalidate(lv_screen_active());lv_obj_invalidate(lv_layer_top());
        lv_refr_now(NULL);capture_frame=NULL;
    }
    unsigned stride=(466*3+3)&~3u, size=54+466*stride, w=466,h=466;
    uint8_t hdr[54]={'B','M'};
    memcpy(hdr+2,&size,4);hdr[10]=54;hdr[14]=40;
    memcpy(hdr+18,&w,4);memcpy(hdr+22,&h,4);hdr[26]=1;hdr[28]=24;
    for(int y=0;y<466;y++) for(int x=0;x<466;x++) {
        int dx=2*x-465,dy=2*y-465;
        if(dx*dx+dy*dy>465*465) {
            uint8_t *p=buf->data+y*buf->header.stride+x*3;
            p[0]=p[1]=p[2]=0x18;
        }
    }
    FILE *f=fopen(path,"wb");assert(f);fwrite(hdr,1,54,f);
    uint8_t zero[3]={0};
    for(int y=465;y>=0;y--){fwrite(buf->data+y*buf->header.stride,1,1398,f);fwrite(zero,1,stride-1398,f);}
    fclose(f);lv_draw_buf_destroy(buf);
}

void test_round_snapshot(const char *path){round_snapshot(path,false);}
void test_overlay_snapshot(const char *path){round_snapshot(path,true);}

static void pull_up_and_swipe(int distance)
{
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_HOME,false); tick(100);
    /* 上拉松手后立刻横滑，第二次按下时抽屉仍在吸附。 */
    touch(233,430,true);
    for (int y=390;y>=30;y-=40) touch(233,y,true);
    touch(233,30,false);
    assert(!ui_menu_host_active());
    touch(233,265,true);
    for (int i=1;i<=5;++i) touch(233-distance*i/5,265,true);
}

static void test_menu_early_swipe(int selected)
{
    const lv_i18n_key_t page_text[UI_MENU_COUNT]={
        [UI_MENU_SETTINGS]=LV_I18N_SETTINGS_CHARGE_SCREEN, [UI_MENU_FIRMWARE]=LV_I18N_WAIT_FIRMWARE,
        [UI_MENU_IMAGES]=LV_I18N_WAIT_IMAGES, [UI_MENU_GAMES]=LV_I18N_ASSET_DELETE,
    };
    for (int dir=1; dir>=-1; dir-=2) {
        for (int i=0; i<UI_MENU_COUNT; ++i) {
            pull_up_and_swipe(dir*150);
            int next=UI_MENU_COUNT+selected+dir;
            assert(lv_obj_get_scroll_x(track())==next*150);
            assert(icon_color(next)==0 && icon_color(next-dir)==0xffffff);
            touch(233-dir*150,265,false); tick(500);
            selected=(selected+dir+UI_MENU_COUNT)%UI_MENU_COUNT;
            int center=UI_MENU_COUNT+selected;
            assert(ui_menu_host_active() && !lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
            assert(lv_obj_get_scroll_x(track())==center*150);
            assert(icon_color(center-1)==0xffffff && icon_color(center)==0 && icon_color(center+1)==0xffffff);
            assert(find_text(root(),_(ui_menu_items[selected].title)));
            assert(lv_color_eq(lv_obj_get_style_bg_color(lv_obj_get_child(root(),3+selected),0),lv_color_white()));
            if (dir==1 && selected==UI_MENU_IMAGES)
                round_snapshot("build/ui_tests/menu_early.bmp",false);
            tap(233,233);
            assert(lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
            assert(find_text(lv_obj_get_child(host(),1),_(page_text[selected])));
            ui_menu_host_pop();
        }
    }
    /* 短拖后停住再松手，吸附应回到原项。 */
    pull_up_and_swipe(50);
    tick(200);
    touch(183,265,false); tick(600);
    assert(lv_obj_get_scroll_x(track())==(UI_MENU_COUNT+selected)*150);
    assert(icon_color(UI_MENU_COUNT+selected)==0 && find_text(root(),_(ui_menu_items[selected].title)));
    puts("PASS immediate swipes during sheet snap in both directions, wrap, icons, title and activation");
}

static void assert_search_monochrome(void)
{
    lv_draw_buf_t *buf=lv_snapshot_take(lv_screen_active(),LV_COLOR_FORMAT_RGB888);
    assert(buf);
    /* 顶部搜索区域只能有黑/白/抗锯齿灰；用实际像素检测蓝色尾迹残留。 */
    for(unsigned y=50;y<205;y++) {
        for(unsigned x=100;x<366;x++) {
            const uint8_t *pixel=buf->data+y*buf->header.stride+x*3;
            assert(abs((int)pixel[0]-pixel[1])<10 && abs((int)pixel[2]-pixel[1])<10);
        }
    }
    lv_draw_buf_destroy(buf);
}
static void test_transfer_model(void)
{
    svc_ota_status_t fw = {.started_us=90, .state=SVC_OTA_STATE_SUCCESS};
    svc_assets_status_t as = {.started_us=95, .state=SVC_ASSETS_STATE_SUCCESS};
    assert(ui_transfer_select(100, 0, &fw, &as).state == UI_TRANSFER_WAITING);
    as.started_us=110; as.state=SVC_ASSETS_STATE_SUCCESS; as.total=10; as.received=10;
    ui_transfer_status_t st=ui_transfer_select(100, 0, &fw, &as);
    assert(st.state==UI_TRANSFER_SUCCESS && !st.firmware);
    fw.started_us=120; fw.state=SVC_OTA_STATE_FAILED; fw.err=ESP_FAIL;
    st=ui_transfer_select(100, 0, &fw, &as);
    assert(st.state==UI_TRANSFER_FAILED && st.firmware && st.err==ESP_FAIL);
    as.started_us=130; as.state=SVC_ASSETS_STATE_RECEIVING;
    st=ui_transfer_select(100, 0, &fw, &as);
    assert(st.state==UI_TRANSFER_RECEIVING && !st.firmware);
    assert(ui_transfer_select(100, ESP_ERR_NO_MEM, &fw, &as).state==UI_TRANSFER_FAILED);
    puts("PASS transfer session / short completion / failure / alternating targets");
}

static void test_font_coverage(void)
{
    /* 验证 CSV 翻译经过实际 role/script 选择后不落到缺字占位符。 */
    for (int lang=0;lang<LV_I18N_LANG_COUNT;lang++) {
        lv_i18n_init((lv_i18n_lang_t)lang);
        for (int role=0;role<UI_FONT_ROLE_COUNT;role++) {
            const lv_font_t *font=ui_font_get((ui_font_role_t)role)->font;
            for (int key=0;key<LV_I18N_KEY_COUNT;key++) {
                const char *str=_((lv_i18n_key_t)key);
                uint32_t offset=0;
                while (str[offset]) {
                    uint32_t cp=lv_text_encoded_next(str,&offset);
                    if (cp<32) continue;
                    lv_font_glyph_dsc_t glyph;
                    if (!lv_font_get_glyph_dsc(font,&glyph,cp,0))
                        fprintf(stderr,"Missing glyph lang=%d role=%d key=%d U+%04X\n",lang,role,key,(unsigned)cp);
                    assert(lv_font_get_glyph_dsc(font,&glyph,cp,0));
                    assert(!glyph.is_placeholder);
                }
            }
        }
    }
    const uint32_t icons[]={0xe603,0xe60e,0xe60f,0xe610,0xe611,0xe612,0xe613,0xe614,0xe615,0xe61e,0xe625};
    for (unsigned i=0;i<sizeof(icons)/sizeof(icons[0]);i++) {
        lv_font_glyph_dsc_t glyph;
        assert(lv_font_get_glyph_dsc(&ui_font_iconfont96,&glyph,icons[i],0));
        assert(!glyph.is_placeholder);
    }
    puts("PASS all translations across four font roles and all menu/transfer icons");
}

static void open_search(void)
{
    ota=(svc_ota_status_t){0}; asset=(svc_assets_status_t){0};
    assert(ui_menu_host_push(&ui_menu_transfer_view)==ESP_OK);
}

static void test_receive_wait(void)
{
    lv_obj_t *screen=lv_screen_active();
    lv_i18n_set_lang(LV_I18N_LANG_ZH);
    ui_page_home.build(screen);sheet=lv_obj_get_child(screen,0);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false);tick(100);
    open_search();tick(180000);
    assert(enabled==1 && ui_menu_host_busy());
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    assert(!strcmp(action_text(),_(LV_I18N_TRANSFER_CANCEL)));
    disable_error=ESP_FAIL;tap(155,378);assert(enabled==1);
    disable_error=ESP_OK;tap(155,378);assert(enabled==0);
    ui_page_home.destroy();lv_obj_clean(screen);tick(100);
    puts("PASS receive waits indefinitely and stop failure retains the page");
}

static void test_ota_pairing_display(void)
{
    lv_obj_t *screen=lv_screen_active();
    lv_i18n_set_lang(LV_I18N_LANG_ZH);
    ui_page_home.build(screen); sheet=lv_obj_get_child(screen,0);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    open_search(); ota.pairing_open=true;
    tick(40000); /* 首次配对允许完整 120 秒，不能被原 30 秒搜索超时打断。 */
    assert(enabled==1 && ui_menu_host_busy());
    assert(!strcmp(action_text(),_(LV_I18N_TRANSFER_CANCEL)));
    ota.connected=true;ota.passkey_visible=true;ota.passkey=1234;
    tick(200);
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_APPS_PAIR_CODE)));
    assert(!strcmp(lv_label_get_text(transfer_widget(3)),"001234"));
    assert(!lv_obj_has_flag(transfer_widget(3),LV_OBJ_FLAG_HIDDEN));
    assert(!strcmp(lv_label_get_text(transfer_widget(4)),_(LV_I18N_APPS_CODE_HINT)));
    snapshot("build/ui_tests/ota_pairing.bmp");
    ota.passkey=987654;tick(200);
    assert(!strcmp(lv_label_get_text(transfer_widget(3)),"987654"));
    ota.pairing_open=ota.passkey_visible=false;tick(200);
    assert(lv_obj_has_flag(transfer_widget(3),LV_OBJ_FLAG_HIDDEN));
    assert(strstr(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    tap_text(_(LV_I18N_TRANSFER_CANCEL));
    open_search();ota.pairing_open=true;tick(119800);
    assert(enabled==1 && !strstr(action_text(),"(5s)"));
    ota.pairing_open=false;tick(400);
    assert(!strstr(action_text(),"(5s)"));
    tap_text(_(LV_I18N_TRANSFER_CANCEL));
    ui_page_home.destroy();lv_obj_clean(screen);
    puts("PASS OTA first-pair window, six-digit PIN refresh, authentication and indefinite receive wait");
}

static void test_interaction_controls(void)
{
    extern bool test_action_save_fails;
    lv_lib_pm_init();
    assert(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    assert(lv_lib_pm_register(&fake_gif)==ESP_OK);
    assert(test_goto_without_animation("home")==ESP_OK); tick(300);
    const lv_i18n_lang_t langs[]={LV_I18N_LANG_ZH,LV_I18N_LANG_EN,LV_I18N_LANG_JA,LV_I18N_LANG_KO};
    const char *names[]={"zh","en","ja","ko"};
    for(unsigned i=0;i<4;i++) {
        lv_i18n_set_lang(langs[i]);
        sheet=lv_obj_get_child(lv_screen_active(),0);
        lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false);tick(100);
        assert(ui_menu_host_push(&ui_menu_settings_view)==ESP_OK);tick(100);
        char path[128];
        snprintf(path,sizeof(path),"build/ui_tests/settings_controls_%s.bmp",names[i]);test_round_snapshot(path);
        tap_text(_(LV_I18N_SETTINGS_INTERACTION));
        snprintf(path,sizeof(path),"build/ui_tests/interaction_%s.bmp",names[i]);test_round_snapshot(path);
        tap_text(_(LV_I18N_INTERACTION_DOUBLE));
        lv_obj_t *gif_row=lv_obj_get_parent(find_text(host(),_(LV_I18N_INTERACTION_GIF)));
        lv_obj_t *occupied=find_text(gif_row,_(LV_I18N_INTERACTION_OCCUPIED));
        assert(occupied && !lv_obj_has_flag(occupied,LV_OBJ_FLAG_HIDDEN));
        assert((lv_color_to_u32(lv_obj_get_style_text_color(occupied,0)) & 0xffffff)==0xEF9B9B);
        test_action_save_fails=true;
        tap_text(_(LV_I18N_INTERACTION_GIF));
        assert(svc_settings_action_get(SVC_GESTURE_KEY_DOUBLE)==SVC_ACTION_DELETE_IMAGE);
        assert(find_text(host(),_(LV_I18N_SETTINGS_SAVE_FAILED)));
        test_action_save_fails=false;
        tap_text(_(LV_I18N_INTERACTION_LOCK));
        assert(svc_settings_action_get(SVC_GESTURE_KEY_DOUBLE)==SVC_ACTION_LOCK_SCREEN);
        snprintf(path,sizeof(path),"build/ui_tests/interaction_action_%s.bmp",names[i]);test_round_snapshot(path);
        swipe_horizontal(440,100,240);
        assert(find_text(host(),_(LV_I18N_INTERACTION_LOCK)));
        assert(svc_settings_action_get(SVC_GESTURE_KEY_LONG)==SVC_ACTION_NONE);
        assert(find_text(host(),_(LV_I18N_INTERACTION_NONE)));
        snprintf(path,sizeof(path),"build/ui_tests/interaction_conflict_%s.bmp",names[i]);test_round_snapshot(path);
        tap_text(_(LV_I18N_INTERACTION_CLEAR));
        snprintf(path,sizeof(path),"build/ui_tests/interaction_clear_%s.bmp",names[i]);test_round_snapshot(path);
        tap(155,345); /* 取消不改变映射。 */
        assert(svc_settings_action_get(SVC_GESTURE_KEY_DOUBLE)==SVC_ACTION_LOCK_SCREEN);
        tap_text(_(LV_I18N_INTERACTION_CLEAR));
        test_action_save_fails=true; tap(311,345);
        assert(find_text(host(),_(LV_I18N_SETTINGS_SAVE_FAILED)));
        assert(svc_settings_action_get(SVC_GESTURE_KEY_DOUBLE)==SVC_ACTION_LOCK_SCREEN);
        test_action_save_fails=false; tap(311,345);
        for(int gesture=0;gesture<SVC_GESTURE_COUNT;gesture++)
            assert(svc_settings_action_get(gesture)==SVC_ACTION_NONE);
        assert(find_text(host(),_(LV_I18N_SETTINGS_INTERACTION)));
        tap_text(_(LV_I18N_INTERACTION_DOUBLE));
        lv_obj_t *free_row=lv_obj_get_parent(find_text(host(),_(LV_I18N_INTERACTION_GIF)));
        assert(lv_obj_has_flag(lv_obj_get_child(free_row,1),LV_OBJ_FLAG_HIDDEN));
        drag_down();assert(lv_lib_sheet_is_home(sheet));
        for(int gesture=0;gesture<SVC_GESTURE_COUNT;gesture++) svc_settings_action_set(gesture,gesture);
    }
    /* 逐一执行三种输入的全部动作，验证重映射真正改变主页行为。 */
    for(int gesture=0;gesture<SVC_GESTURE_COUNT;gesture++) for(int action=0;action<SVC_ACTION_COUNT;action++) {
        assert(svc_settings_action_set(gesture,action)==ESP_OK);
        if(gesture==SVC_GESTURE_HOME_HOLD) {
            touch(233,233,true);
            for(unsigned t=0;t<750;t+=30) touch(233,233,true);
            touch(233,233,false);tick(300);
        } else { ui_page_home.on_notify(gesture==SVC_GESTURE_KEY_DOUBLE?UI_NOTIFY_KEY_DOUBLE:UI_NOTIFY_KEY_LONG,NULL);tick(300); }
        if(action==SVC_ACTION_LOCK_SCREEN) {
            assert(ui_page_home_is_locked());
            ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL);tick(800);
            assert(!ui_page_home_is_locked());
        } else if(action==SVC_ACTION_DELETE_IMAGE) {
            assert(ui_asset_picker_active());
            ui_page_home.on_notify(UI_NOTIFY_KEY_SHORT,NULL);tick(100);assert(!ui_asset_picker_active());
        } else if(action==SVC_ACTION_NONE) {
            assert(!ui_asset_picker_active() && !ui_page_home_is_locked());
            assert(!strcmp(lv_lib_pm_current(),"home"));
        } else {
            assert(!strcmp(lv_lib_pm_current(),"gif"));
            lv_lib_pm_pop();tick(400);
        }
    }
    for(int i=0;i<SVC_GESTURE_COUNT;i++) svc_settings_action_set(i,i);
    ui_page_home.destroy();lv_obj_clean(lv_screen_active());tick(100);
    puts("PASS interaction selection/save failure, twelve Home mappings and conflict clearing, fixed unlock, Back and four-language screenshots");
}

/* 下键只由电源芯片管开关机，单击不改变界面，锁屏时也不会亮屏。 */
static void test_power_key(void)
{
    lv_lib_pm_init();
    assert(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    assert(test_goto_without_animation("home")==ESP_OK); tick(100);
    fake_event_post(APP_EVT_BUTTON_POWER,NULL); tick(100); assert(!ui_page_home_is_locked());
    assert(svc_settings_screen_off_set(true)==ESP_OK);
    ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL); tick(900);
    assert(ui_page_home_is_locked() && ui_page_home_is_dark());
    fake_event_post(APP_EVT_BUTTON_POWER,NULL); tick(100);
    assert(ui_page_home_is_locked() && ui_page_home_is_dark());
    ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL); tick(900); assert(!ui_page_home_is_locked() && !ui_page_home_is_dark());
    assert(svc_settings_screen_off_set(false)==ESP_OK);
    ui_page_home.destroy(); lv_obj_clean(lv_screen_active()); tick(100);
    puts("PASS power key changes nothing on screen, upper key locks and unlocks");
}

static void test_ota_transfer_visuals(void)
{
    const lv_i18n_lang_t langs[]={LV_I18N_LANG_ZH,LV_I18N_LANG_EN};
    const char *names[]={"zh","en"};
    for(unsigned language=0;language<2;language++) {
      for(unsigned channel_index=0;channel_index<2;channel_index++) {
        svc_transfer_channel_t channel=channel_index?SVC_TRANSFER_USB:SVC_TRANSFER_BLE;
        ota=(svc_ota_status_t){0};
        ota.transport=channel;
        lv_i18n_set_lang(langs[language]);
        lv_obj_t *screen=lv_screen_active();ui_page_home.build(screen);
        sheet=lv_obj_get_child(screen,0);lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false);tick(100);
        open_search();tick(400);
        char path[128];
#define CAPTURE(state) do {snprintf(path,sizeof(path),"build/ui_tests/%s_%s_%s.bmp",channel_index?"usb":"ble",state,names[language]);test_round_snapshot(path);} while(0)
        assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_SEARCH));
        int waiting_x=lv_obj_get_x(transfer_widget(0)),waiting_y=lv_obj_get_y(transfer_widget(0));
        tick(160);
        assert(waiting_x!=lv_obj_get_x(transfer_widget(0)) || waiting_y!=lv_obj_get_y(transfer_widget(0)));
        assert(strlen(lv_label_get_text(transfer_widget(4)))>0);
        CAPTURE("ota_search");
        ota.connected=true;tick(400);
        assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_SEARCH));
        assert(strstr(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
        CAPTURE("ota_connected");
        if(channel==SVC_TRANSFER_BLE) {
        ota.connected=true;ota.pairing_open=true;ota.passkey_visible=true;ota.passkey=123456;tick(400);
        assert(!strcmp(lv_label_get_text(transfer_widget(3)),"123456"));
        CAPTURE("ota_pairing");
        }
        ota=(svc_ota_status_t){.transport=channel,.started_us=now_us+1,.state=SVC_OTA_STATE_RECEIVING,.total=100,.received=66};tick(500);
        CAPTURE("ota_firmware_receiving");
        ota.state=SVC_OTA_STATE_FAILED;ota.received=100;ota.err=ESP_FAIL;tick(500);
        assert(lv_obj_has_flag(transfer_widget(2),LV_OBJ_FLAG_HIDDEN));
        assert(lv_obj_has_flag(transfer_widget(3),LV_OBJ_FLAG_HIDDEN));CAPTURE("ota_failure");
        ota.state=SVC_OTA_STATE_SUCCESS;ota.err=ESP_OK;tick(500);CAPTURE("ota_success");
        ui_page_home.destroy();lv_obj_clean(screen);tick(100);
#undef CAPTURE
      }
    }
    ota=(svc_ota_status_t){0};
    puts("PASS BLE/USB identical icons, waiting motion, connection, receive, failure and success zh/en");
}

static void show_language(lv_i18n_lang_t lang)
{
    lv_i18n_set_lang(lang);
    ui_retranslate(lv_screen_active());
    ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED,NULL);
}
/* 休眠息屏下面的小字说明按键唤醒。标题和小字在四种语言下都各占一行，不被开关挡住。 */
static void test_screen_off_row(void)
{
    extern bool test_action_save_fails;
    for(int lang=0;lang<LV_I18N_LANG_COUNT;lang++) {
        show_language((lv_i18n_lang_t)lang); tick(60);
        lv_obj_t *hint=find_text(host(),_(LV_I18N_SCREEN_OFF_HINT));
        lv_obj_t *row=lv_obj_get_parent(hint), *labels[]={find_text(row,_(LV_I18N_SETTINGS_SCREEN_OFF)),hint};
        for(unsigned i=0;i<2;i++) {
            const lv_font_t *font=lv_obj_get_style_text_font(labels[i],0);
            lv_point_t size;
            lv_text_get_size(&size,lv_label_get_text(labels[i]),font,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
            assert(size.x<=212 && lv_obj_get_height(labels[i])<=lv_font_get_line_height(font));
        }
        lv_obj_scroll_to_view(row,LV_ANIM_OFF); tick(60);
        char path[64]; snprintf(path,sizeof(path),"build/ui_tests/sleep-row-%d.bmp",lang); snapshot(path);
    }
    show_language(LV_I18N_LANG_ZH);
    bool enabled=svc_settings_screen_off_get();
    test_action_save_fails=true; tap_text(_(LV_I18N_SETTINGS_SCREEN_OFF)); test_action_save_fails=false;
    assert(svc_settings_screen_off_get()==enabled && find_text(host(),_(LV_I18N_SETTINGS_SAVE_FAILED)));
    assert(!find_text(host(),_(LV_I18N_SCREEN_OFF_HINT)));
    tap_text(_(LV_I18N_SETTINGS_SCREEN_OFF));
    assert(svc_settings_screen_off_get()!=enabled && find_text(host(),_(LV_I18N_SCREEN_OFF_HINT)));
    if(!svc_settings_screen_off_get()) tap_text(_(LV_I18N_SETTINGS_SCREEN_OFF));
}

static void test_auto_lock(void)
{
    lv_lib_pm_init();
    assert(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    assert(lv_lib_pm_register(&fake_gif)==ESP_OK);
    assert(lv_lib_pm_register(&ui_page_charge)==ESP_OK);
    ota=(svc_ota_status_t){0}; asset=(svc_assets_status_t){0};
    simulator_apps_receive_set((svc_apps_receive_status_t){0},(svc_apps_connection_t){0});
    svc_apps_stop(0);
    svc_settings_charge_screen_set(false);
    assert(svc_settings_lock_timeout_set(30)==ESP_OK);
    assert(test_goto_without_animation("home")==ESP_OK);
    tick(100);
    lv_i18n_set_lang(LV_I18N_LANG_ZH);
    sheet=lv_obj_get_child(lv_screen_active(),0);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false);
    tick(100);
    assert(ui_menu_host_push(&ui_menu_settings_view)==ESP_OK);
    tick(100); tap_text(_(LV_I18N_SETTINGS_LOCK_TIMEOUT)); tick(100);
    const lv_i18n_key_t names[]={LV_I18N_LOCK_TIME_30S,LV_I18N_LOCK_TIME_1M,LV_I18N_LOCK_TIME_2M,LV_I18N_LOCK_TIME_NEVER,LV_I18N_LOCK_TIME_5M};
    const int seconds[]={30,60,120,0,300};
    for(unsigned i=0;i<5;i++) {
        tap_text(_(names[i]));
        assert(svc_settings_lock_timeout_get()==seconds[i]);
    }
    extern bool test_action_save_fails;
    test_action_save_fails=true; tap_text(_(LV_I18N_LOCK_TIME_30S));
    assert(svc_settings_lock_timeout_get()==300);
    assert(find_text(host(),_(LV_I18N_SETTINGS_SAVE_FAILED)));
    test_action_save_fails=false; tap_text(_(LV_I18N_LOCK_TIME_2M));
    snapshot("build/ui_tests/lock-time-zh.bmp");
    ui_menu_host_pop(); tick(100);
    test_screen_off_row();
    ui_menu_host_reset();
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_HOME,false);
    assert(svc_settings_lock_timeout_set(30)==ESP_OK);
    /* 从不锁屏。改回 30 秒后按已经空闲的时间算。 */
    assert(svc_settings_lock_timeout_set(0)==ESP_OK);
    lv_display_trigger_activity(NULL);
    tick(29900); test_poll_ui(); assert(!ui_page_home_is_locked());
    tick(600000); test_poll_ui(); assert(!ui_page_home_is_locked());
    assert(svc_settings_lock_timeout_set(30)==ESP_OK);
    lv_display_trigger_activity(NULL);
    tick(29900); test_poll_ui(); assert(!ui_page_home_is_locked());
    mic_requested=true;
    test_poll_ui();
    assert(mic_indicator_seen);
    tick(200); test_poll_ui();
    assert(ui_page_home_is_locked() && svc_power_low_power_get() && mic_blocked && !mic_requested);
    extern bool test_power_sleep_ready, test_power_touch_pending, test_power_screen_off;
    assert(!test_power_sleep_ready && !test_power_screen_off);
    tick(700); test_poll_ui();
    assert(test_power_sleep_ready && test_power_screen_off);
    lv_obj_t *lock_layer = lv_obj_get_child(lv_screen_active(),-1);
    assert(lv_obj_get_style_bg_opa(lock_layer,0)==LV_OPA_COVER);
    assert(lv_color_to_u32(lv_obj_get_style_bg_color(lock_layer,0))==lv_color_to_u32(lv_color_black()));
    fake_event_post(APP_EVT_BUTTON_SHORT,NULL);
    tick(100);
    assert(ui_page_home_is_locked() && mic_blocked && !mic_requested);
    assert(lv_obj_get_style_bg_opa(lock_layer,0)==LV_OPA_TRANSP);
    assert(!lv_obj_has_flag(find_text(lock_layer,_(LV_I18N_UNLOCK_HINT)),LV_OBJ_FLAG_HIDDEN));
    /* 唤醒后亮 5 秒，提示一直在，之后才重新全黑。 */
    tick(4800); test_poll_ui();
    assert(lv_obj_get_style_bg_opa(lock_layer,0)==LV_OPA_TRANSP && !test_power_sleep_ready);
    assert(!lv_obj_has_flag(find_text(lock_layer,_(LV_I18N_UNLOCK_HINT)),LV_OBJ_FLAG_HIDDEN));
    tick(300);
    assert(lv_obj_get_style_bg_opa(lock_layer,0)==LV_OPA_COVER);
    assert(lv_obj_has_flag(find_text(lock_layer,_(LV_I18N_UNLOCK_HINT)),LV_OBJ_FLAG_HIDDEN));
    ota.connected=true; test_poll_ui(); assert(!test_power_sleep_ready && !test_power_screen_off);
    ota.connected=false; test_poll_ui(); assert(test_power_sleep_ready && test_power_screen_off);
    /* 全黑时只认按键，触摸不亮屏，也不打断休眠。 */
    test_power_touch_pending=true; test_poll_ui();
    touch(233,233,true); tick(100); test_poll_ui();
    assert(test_power_sleep_ready && test_power_screen_off);
    touch(233,233,false); tick(100); test_poll_ui();
    assert(test_power_sleep_ready && test_power_screen_off);
    assert(lv_obj_get_style_bg_opa(lock_layer,0)==LV_OPA_COVER);
    /* 不息屏时，手指已释放的极短触摸仍须在恢复后显示锁提示。 */
    assert(svc_settings_screen_off_set(false)==ESP_OK);
    ui_page_home.on_notify(UI_NOTIFY_KEY_SHORT,NULL); tick(5100); test_poll_ui();
    assert(test_power_sleep_ready && !test_power_screen_off);
    test_power_touch_pending=true; test_poll_ui();
    lv_obj_t *lock_icon=find_text(lv_screen_active(),UI_ICON_LOCK);
    assert(lock_icon && !lv_obj_has_flag(lv_obj_get_parent(lock_icon),LV_OBJ_FLAG_HIDDEN));
    assert(!test_power_sleep_ready && ui_page_home_is_locked());
    assert(lv_obj_get_style_bg_opa(lock_layer,0)==LV_OPA_TRANSP);
    tick(700); test_poll_ui();
    assert(test_power_sleep_ready);
    touch(233,233,true); tick(100); test_poll_ui();
    assert(!test_power_sleep_ready);
    touch(233,233,false); tick(700); test_poll_ui();
    assert(test_power_sleep_ready);
    assert(svc_settings_screen_off_set(true)==ESP_OK);
    test_dispatch_charger(true,true);
    assert(!strcmp(lv_lib_pm_current(),"home") && ui_page_home_is_locked());
    extern esp_err_t test_power_mode_error;
    test_power_mode_error=ESP_FAIL;
    test_dispatch_button(2); tick(100);
    assert(ui_page_home_is_locked() && svc_power_low_power_get());
    test_power_mode_error=ESP_OK;
    test_dispatch_button(2); tick(100);
    assert(!ui_page_home_is_locked() && !svc_power_low_power_get());
    test_poll_ui(); assert(!ui_page_home_is_locked());
    assert(lv_obj_get_style_bg_opa(lock_layer,0)==LV_OPA_TRANSP);
    assert(svc_settings_screen_off_set(false)==ESP_OK);
    /* 自动回首页不能保留旧页返回栈；GIF 同样参与超时。 */
    assert(lv_lib_pm_push("gif")==ESP_OK); tick(300);
    lv_display_trigger_activity(NULL); tick(30100); test_poll_ui();
    assert(!strcmp(lv_lib_pm_current(),"home") && ui_page_home_is_locked());
    assert(!lv_lib_pm_can_pop());
    test_dispatch_button(2); tick(100);
    const svc_ota_state_t phases[]={SVC_OTA_STATE_WAITING,SVC_OTA_STATE_RECEIVING,SVC_OTA_STATE_SUCCESS};
    for(unsigned i=0;i<3;i++) {
        ota.state=phases[i]; tick(31000); test_poll_ui();
        assert(!ui_page_home_is_locked());
    }
    ota.state=SVC_OTA_STATE_IDLE;
    asset.state=SVC_ASSETS_STATE_RECEIVING;
    tick(31000); test_poll_ui(); assert(!ui_page_home_is_locked());
    asset.state=SVC_ASSETS_STATE_IDLE;
    simulator_apps_receive_set((svc_apps_receive_status_t){.listening=true,.state=SVC_APPS_RECEIVE_VERIFYING},(svc_apps_connection_t){0});
    tick(31000); test_poll_ui(); assert(!ui_page_home_is_locked());
    simulator_apps_receive_set((svc_apps_receive_status_t){0},(svc_apps_connection_t){0});
    tick(29900); test_poll_ui(); assert(!ui_page_home_is_locked());
    tick(200); test_poll_ui(); assert(ui_page_home_is_locked());
    test_dispatch_button(2); tick(100);
    uint32_t session;
    tinyrt_package_id_t id={0};
    assert(svc_apps_launch(&id,&session)==ESP_OK);
    tick(31000); test_poll_ui(); assert(!ui_page_home_is_locked());
    svc_apps_stop(session);
    tick(29900); test_poll_ui(); assert(!ui_page_home_is_locked());
    tick(200); test_poll_ui(); assert(ui_page_home_is_locked());
    test_power_mode_error=ESP_FAIL;
    ui_page_home.destroy(); lv_obj_clean(lv_screen_active());
    assert(svc_power_low_power_get() && !ui_page_home_is_locked());
    test_power_mode_error=ESP_OK;
    test_poll_ui();
    assert(!svc_power_low_power_get());
    svc_settings_lock_timeout_set(120); svc_settings_charge_screen_set(true);
    test_dispatch_charger(false,false);
    puts("PASS auto-lock deadline, wake, GIF return, charger lock, all transfers and game exemptions");
}

static void test_battery_panel_initialization(void)
{
    extern svc_battery_t test_battery_snapshot;
    const int values[] = {-1, 23, 78};
    const char *labels[] = {"--", "23%", "78%"};
    const char *icons[] = {UI_ICON_BAT_LOW, UI_ICON_BAT_LOW, UI_ICON_BAT_FULL};
    for (unsigned i=0; i<3; ++i) {
        test_battery_snapshot=(svc_battery_t){.percent=values[i],.battery_present=values[i]>=0};
        /* 电量先于控件到达；重建控件时读数与缓存完全相同。 */
        ui_page_home_panel_set_battery(values[i]);
        for (unsigned rebuild=0; rebuild<2; ++rebuild) {
            lv_obj_t *parent=lv_obj_create(lv_screen_active());
            lv_obj_t *panel=ui_page_home_panel_create(parent,NULL);
            assert(find_text(panel,labels[i]));
            assert(find_text(panel,icons[i]));
            if (i==0 && rebuild==0) {
                const int volumes[]={0,1,50,51,100};
                const char *glyphs[]={UI_ICON_VOLUME_MUTE,UI_ICON_VOLUME_LOW,UI_ICON_VOLUME_LOW,UI_ICON_VOLUME,UI_ICON_VOLUME};
                for (unsigned v=0;v<5;v++) {
                    svc_settings_volume_set(volumes[v]);
                    ui_page_home_panel_sync_settings();
                    lv_obj_t *symbol=find_text(panel,glyphs[v]);
                    assert(symbol);
                    lv_font_glyph_dsc_t glyph;
                    uint32_t offset=0, cp=lv_text_encoded_next(glyphs[v],&offset);
                    assert(lv_font_get_glyph_dsc(&ui_font_volume48,&glyph,cp,0) && !glyph.is_placeholder);
                    lv_obj_t *slider=lv_obj_get_parent(symbol);
                    lv_slider_set_value(slider,0,LV_ANIM_OFF);
                    lv_obj_send_event(slider,LV_EVENT_VALUE_CHANGED,NULL);
                    assert(find_text(panel,UI_ICON_VOLUME_MUTE) && svc_settings_volume_get()==0);
                }
                svc_settings_volume_set(50);
            }
            if (values[i]>=0) {
                ui_page_home_panel_set_charging(true); tick(300);
                ui_page_home_panel_set_charging(false); tick(600);
                lv_obj_t *icon=find_text(panel,icons[i]);
                assert(icon);
                uint32_t color=values[i]<25 ? 0xFF3B30 : 0xFFFFFF;
                assert(lv_color_to_u32(lv_obj_get_style_text_color(icon,0))==lv_color_to_u32(lv_color_hex(color)));
                assert(find_text(panel,labels[i]));
            }
            ui_page_home_panel_reset();
            lv_obj_delete(parent);
        }
    }
    test_battery_snapshot=(svc_battery_t){.percent=-1,.usb_present=true,.stage="USB"};
    puts("PASS battery panel cached cold/rebuild values, unknown icon, charge/unplug static state");
}

static void test_update_battery_gate(void)
{
    extern svc_battery_t test_battery_snapshot;
    const int values[]={0,14,15,100,-1};
    for(unsigned i=0;i<sizeof(values)/sizeof(values[0]);i++) {
        test_battery_snapshot=(svc_battery_t){.percent=values[i],.battery_present=values[i]>=0,.usb_present=true,.charging=true};
        lv_i18n_set_lang(LV_I18N_LANG_EN);
        lv_obj_t *screen=lv_screen_active();ui_page_home.build(screen);
        sheet=lv_obj_get_child(screen,0);lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false);tick(100);
        int before=enabled;open_search();tick(300);
        if(values[i]>=0 && values[i]<15) {
            assert(enabled==before && find_text(host(),"Low battery"));
            ui_menu_host_notify(UI_NOTIFY_KEY_SHORT,NULL);
            ui_menu_host_notify(UI_NOTIFY_KEY_DOUBLE,NULL);
            ui_menu_host_notify(UI_NOTIFY_KEY_LONG,NULL);tick(100);
            test_pointer_swipe(450,200,233);test_pointer_swipe(16,260,233);
            drag_down();tick(100);
            ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED,NULL);
            ui_retranslate(screen);
            assert(find_text(host(),"Charge to at least 15% to update"));
            assert(find_text(host(),"Low battery") && ui_menu_host_busy());
            test_battery_snapshot.percent=50;tick(500);
            assert(enabled==before && find_text(host(),"Low battery"));
            tap_text("Back");tick(100);assert(!ui_menu_host_busy() && enabled==before);
            test_battery_snapshot.percent=values[i];
            assert(ui_menu_host_push(&ui_menu_images_view)==ESP_OK);tick(100);
            assert(enabled==before+1 && !find_text(host(),"Low battery"));
        } else assert(enabled==before+1 && !find_text(host(),"Low battery"));
        ui_page_home.destroy();lv_obj_clean(screen);tick(100);
    }
    test_battery_snapshot=(svc_battery_t){.percent=-1,.usb_present=true,.stage="USB"};
    puts("PASS OTA 0/14 blocked before receiver start, 15/100/unknown allowed, charging cannot bypass, button-only exit, images unaffected");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
#ifdef _MSC_VER
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    /* 断言失败写 stderr，不弹出阻塞自动测试的 Windows 对话框。 */
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    test_transfer_model();
    lv_init();
    fake_ui_events_reset();
    ui_events_register();
    saved_language="zh"; ui_language_init(); assert(lv_i18n_get_lang()==LV_I18N_LANG_ZH);
    saved_language="ja"; ui_language_init(); assert(lv_i18n_get_lang()==LV_I18N_LANG_JA);
    saved_language="ko"; ui_language_init(); assert(lv_i18n_get_lang()==LV_I18N_LANG_KO);
    saved_language="en"; ui_language_init(); assert(lv_i18n_get_lang()==LV_I18N_LANG_EN);
    saved_language="invalid"; ui_language_init(); assert(lv_i18n_get_lang()==LV_I18N_LANG_EN);
    saved_language="en";
    assert(ui_language_set((lv_i18n_lang_t)-1)==ESP_ERR_INVALID_ARG);
    const char *test_filter=getenv("MAGIE_UI_TEST");
    bool apps_only=test_filter && !strcmp(test_filter,"apps");
    bool mobile_only=test_filter && !strcmp(test_filter,"mobile");
    bool transfer_only=test_filter && !strcmp(test_filter,"transfer");
    if (test_filter && !strcmp(test_filter,"fonts")) { test_font_coverage(); test_font_pixels(); return 0; }
    lv_display_t *display = lv_display_create(466, 466);
    static uint8_t pixels[466 * 32 * 2];
    lv_display_set_buffers(display, pixels, NULL, sizeof(pixels), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    test_fade_isolation(lv_screen_active());
    test_battery_panel_initialization();
    pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, read_pointer);
    lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT);
    if (test_filter && !strcmp(test_filter,"wallpaper")) { test_wallpaper_restore(); return 0; }
    if (test_filter && !strcmp(test_filter,"low-battery")) {test_update_battery_gate();return 0;}
    if (test_filter && !strcmp(test_filter,"eedb-privacy")) { test_ui_debug_privacy(); return 0; }
    if (mobile_only) { extern void test_apps_mobile_dialog(void); test_apps_mobile_dialog(); return 0; }
    if (test_filter && !strcmp(test_filter,"hall-carousel")) { extern void test_apps_hall_carousel(void); test_apps_hall_carousel(); return 0; }
    if (test_filter && !strcmp(test_filter,"hall-initial-catalog")) { extern void test_apps_hall_initial_catalog(void); test_apps_hall_initial_catalog(); return 0; }
    if (apps_only) { test_apps_hall(); return 0; }
    if (test_filter && !strcmp(test_filter,"app-session")) { test_apps_idle_charge(); return 0; }
    if (transfer_only) { test_ota_pairing_display(); test_ota_transfer_visuals(); test_apps_transfer_visuals(); return 0; }
    test_update_battery_gate();
    lv_i18n_init(LV_I18N_LANG_ZH);
    lv_obj_t *screen = lv_screen_active();
    ui_style_screen(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    sheet = lv_lib_sheet_create(screen, 466);
    assert(sheet);
    assert(ui_menu_host_create(lv_lib_sheet_get_bottom_content(sheet), go_home)==ESP_OK);
    lv_lib_sheet_set_state_cb(sheet, state_cb);
    lv_lib_sheet_set_position(sheet, LV_LIB_SHEET_POS_BOTTOM, false);
    tick(100);
    assert(ui_menu_host_active());
    assert(UI_MENU_COUNT==4);
    lv_area_t bounds;
    lv_obj_get_coords(lv_obj_get_child(track(), UI_MENU_COUNT), &bounds);
    printf("center item x=%d..%d scroll=%d\n", bounds.x1, bounds.x2, (int)lv_obj_get_scroll_x(track()));
    assert(abs((bounds.x1+bounds.x2)/2-233)<=1);
    assert(lv_obj_get_width(ball())==144);
    snapshot("build/ui_tests/menu.bmp");

    touch(233,233,true); tick(150);
    assert(lv_obj_get_width(ball())==144*85/100);
    assert(icon_color(UI_MENU_COUNT-1)==0xffffff && icon_color(UI_MENU_COUNT+1)==0xffffff);
    assert(icon_color(UI_MENU_COUNT)==0);
    snapshot("build/ui_tests/menu_pressed.bmp");
    touch(233,233,false);
    /* 取消中心点击的延迟动作，模拟纵向关闭接管。 */
    ui_menu_root_set_active(false);
    tick(400);
    assert(!lv_lib_sheet_is_home(sheet));
    ui_menu_host_set_active(true);
    puts("PASS ball press 85% and cancelled pending action");

    touch(233,233,true);
    lv_obj_scroll_to_x(track(),UI_MENU_COUNT*150+75,LV_ANIM_OFF); tick(30);
    assert(icon_color(UI_MENU_COUNT)>0 && icon_color(UI_MENU_COUNT)<0xffffff);
    assert(icon_color(UI_MENU_COUNT)==icon_color(UI_MENU_COUNT+1));
    assert(icon_color(UI_MENU_COUNT-1)==0xffffff && icon_color(UI_MENU_COUNT+2)==0xffffff);
    snapshot("build/ui_tests/menu_gradient.bmp");
    lv_obj_scroll_to_x(track(),UI_MENU_COUNT*150-75,LV_ANIM_OFF); tick(30);
    assert(icon_color(UI_MENU_COUNT-1)==icon_color(UI_MENU_COUNT) && icon_color(UI_MENU_COUNT+1)==0xffffff);
    lv_obj_scroll_to_x(track(),UI_MENU_COUNT*150,LV_ANIM_OFF);
    touch(233,233,false); ui_menu_root_set_active(false); tick(400);
    ui_menu_host_set_active(true);
    puts("PASS only center-adjacent pair interpolates in either scroll direction");

    /* 右侧点击只走一步，遍历一圈之后回到主图；每次物理索引归位中间组。 */
    for (int i=1;i<=UI_MENU_COUNT;++i) {
        tap(383,233);
        printf("step %d scroll=%d\n",i,(int)lv_obj_get_scroll_x(track()));
        assert(lv_obj_get_scroll_x(track())==(UI_MENU_COUNT+i%UI_MENU_COUNT)*150);
        assert(lv_obj_get_width(ball())==144);
    }
    tap(83,233);
    assert(lv_obj_get_scroll_x(track())==(UI_MENU_COUNT*2-1)*150);
    puts("PASS all-item forward/backward wrap and ball recovery");

    ui_menu_host_reset(); ui_menu_root_reset(); ui_menu_host_set_active(true);
    touch(233,233,true);
    for (int x=213;x>=73;x-=20) touch(x,233,true);
    touch(73,233,false); tick(750);
    assert(lv_obj_get_scroll_x(track())==(UI_MENU_COUNT+1)*150);
    assert(!lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    puts("PASS pointer drag selects next item without opening it");

    test_menu_early_swipe(UI_MENU_FIRMWARE);

    ui_menu_host_reset(); ui_menu_root_reset(); ui_menu_host_set_active(true);
    tap(233,233);
    assert(lv_obj_has_flag(root(), LV_OBJ_FLAG_HIDDEN));
    snapshot("build/ui_tests/settings.bmp");
    assert(find_text(host(),"充电屏保"));
    lv_obj_t *charge_row=lv_obj_get_parent(find_text(host(),"充电屏保"));
    lv_obj_t *charge_switch=lv_obj_get_child(charge_row,3);
    assert(lv_obj_has_state(charge_switch,LV_STATE_CHECKED));
    lv_obj_remove_state(charge_switch,LV_STATE_CHECKED);
    lv_obj_send_event(charge_switch,LV_EVENT_VALUE_CHANGED,NULL);
    assert(!svc_settings_charge_screen_get());
    lv_obj_scroll_to_view(charge_row,LV_ANIM_OFF); tick(100);
    snapshot("build/ui_tests/settings_charge_off.bmp");
    lv_obj_add_state(charge_switch,LV_STATE_CHECKED);
    lv_obj_send_event(charge_switch,LV_EVENT_VALUE_CHANGED,NULL);
    assert(svc_settings_charge_screen_get());
    tick(250);
    snapshot("build/ui_tests/settings_charge_on.bmp");
    lv_obj_scroll_to_y(lv_obj_get_parent(charge_row),0,LV_ANIM_OFF); tick(100);
    assert(!find_text(host(),"传输通道"));
    assert(find_text(host(),"配对"));
    tap_text("配对");tick(200);
    assert(find_text(host(),"开始配对"));
    tap_text("返回");tick(200);
    assert(find_text(host(),"版本信息"));
    assert(!find_text(host(),"返回"));
    tap_text("版本信息");
    assert(find_text(host(),"固件") && find_text(host(),"TinyRT") && find_text(host(),"SDK"));
    assert(!find_text(host(),"ESP-IDF") && !find_text(host(),"LVGL"));
    test_round_snapshot("build/ui_tests/version-info.bmp");
    lv_obj_scroll_to_view(lv_obj_get_parent(find_text(host(),"SDK")),LV_ANIM_OFF); tick(100);
    test_round_snapshot("build/ui_tests/version-info-scrolled.bmp");
    test_hidden_hardware_page();
    swipe_horizontal(440,100,240);
    assert(find_text(host(),"语言设置"));
    assert(lv_i18n_get_lang()==LV_I18N_LANG_ZH);
    assert(!strcmp(saved_language,"en"));
    tap_text("语言设置");
    assert(find_text(host(),"English") && find_text(host(),"简体中文"));
    assert(find_text(host(),"日本語") && find_text(host(),"한국어"));
    tap_text("日本語");
    assert(!strcmp(saved_language,"ja"));
    language_save_fails=true;
    tap_text("English");
    assert(lv_i18n_get_lang()==LV_I18N_LANG_JA);
    language_save_fails=false;
    tap_text("简体中文");
    touch(30,233,true); touch(110,233,true); tick(100);
    assert(find_text(host(),"English")); /* 过阈值但未松手，不应导航。 */
    test_round_snapshot("build/ui_tests/back-elastic-left.bmp");
    touch(36,233,true); touch(36,233,false); tick(500);
    assert(find_text(host(),"English")); /* 拖回后取消。 */
    touch(436,233,true); touch(350,233,true); tick(100);
    test_round_snapshot("build/ui_tests/back-elastic-right.bmp");
    touch(350,233,false); tick(500);
    assert(find_text(host(),"版本信息"));
    tap_text("语言设置");
    swipe_horizontal(440,100,240);
    assert(find_text(host(),"版本信息"));
    lv_obj_t *settings_list=lv_obj_get_parent(lv_obj_get_parent(find_text(host(),"版本信息")));
    touch(260,370,true);
    for(int y=350;y>=190;y-=20) touch(260,y,true);
    touch(360,190,true); /* 已经锁定竖轴后，横向偏移不得变成 Back。 */
    touch(360,190,false); tick(600);
    assert(!find_text(host(),"TODO"));
    assert(lv_obj_get_scroll_y(settings_list)>0);
    assert(find_text(host(),"恢复出厂设置"));
    assert(lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    lv_obj_scroll_to_y(settings_list,0,LV_ANIM_OFF); tick(100);
    tap_text("恢复出厂设置");
    reset_save_fails=true;
    tap_text("确认恢复");
    assert(settings_resets==0 && find_text(host(),"恢复失败，请重试"));
    assert(lv_i18n_get_lang()==LV_I18N_LANG_ZH);
    reset_save_fails=false;
    tap_text("取消");
    assert(settings_resets==0 && find_text(host(),"版本信息"));
    tap_text("恢复出厂设置");
    tap_text("确认恢复");
    assert(settings_resets==1 && lv_lib_sheet_is_home(sheet));
    assert(lv_i18n_get_lang()==LV_I18N_LANG_EN);
    lv_i18n_set_lang(LV_I18N_LANG_ZH);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    assert(ui_menu_host_push(&ui_menu_settings_view)==ESP_OK); tick(100);
    swipe_horizontal(26,360,240);
    assert(!lv_obj_has_flag(root(), LV_OBJ_FLAG_HIDDEN));
    puts("PASS settings module versions, BLE/USB preference, four languages, scroll axis lock, local Back and reset confirmation/failure/Home");

    for (int i=0;i<4;i++) assert(ui_menu_host_push(i%2 ? &ui_menu_settings_view : &ui_menu_games_view)==ESP_OK);
    assert(ui_menu_host_push(&ui_menu_settings_view)==ESP_ERR_NO_MEM);
    for (int i=0;i<3;i++) { ui_menu_host_pop(); assert(lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN)); }
    ui_menu_host_pop(); assert(!lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    puts("PASS nested local views and stack overflow preserves active view");

    assert(ui_menu_host_push(&ui_menu_games_view)==ESP_OK);
    simulator_apps_catalog_set(2);tick(300);
    assert(find_text(host(),"Flappy Bird"));
    swipe_horizontal(285,160,235);
    assert(find_text(host(),"Test App 02") && lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    swipe_horizontal(160,285,235);
    assert(find_text(host(),"Flappy Bird") && lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    puts("PASS embedded App Hall horizontal swipe selects apps without leaving menu child");
    touch(220,220,true);touch(280,280,true);touch(280,280,false);tick(300);
    assert(find_text(host(),"Flappy Bird") && lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    touch(233,220,true);touch(233,290,true);touch(233,290,false);tick(300);
    assert(lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    touch(80,330,true);touch(80,400,true);touch(80,400,false);tick(300);
    assert(lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    swipe_horizontal(440,100,233);
    assert(!lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    assert(ui_menu_host_push(&ui_menu_games_view)==ESP_OK);tick(300);
    swipe_horizontal(26,360,233);
    assert(!lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    assert(ui_menu_host_push(&ui_menu_games_view)==ESP_OK);tick(300);
    puts("PASS Hall middle down/diagonal stays local; either edge returns");
    int before=resets;
    touch(233,25,true);
    lv_obj_scroll_to_y(sheet,466,LV_ANIM_OFF);
    tick(100);
    assert(resets==before);
    lv_obj_scroll_to_y(sheet,932,LV_ANIM_OFF);
    touch(233,25,false); tick(100);
    assert(lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    assert(resets==before);
    puts("PASS passing HOME while pressed does not reset child");

    /* 实际 pointer 下拉固定横线热区，必须能穿过 Host 把滚动交给 Sheet。 */
    touch(233,25,true);
    for (int y=45;y<=345;y+=20) touch(233,y,true);
    touch(233,345,false); tick(600);
    assert(resets==before+1);
    assert(!lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    lv_i18n_set_lang(LV_I18N_LANG_ZH);
    assert(ui_menu_host_push(&ui_menu_transfer_view)==ESP_OK);
    assert(enabled==1 && ui_menu_host_busy());
    assert_cancel_color();
    tick(100); assert_search_monochrome(); snapshot("build/ui_tests/search.bmp");
    lv_point_t search_pos = {lv_obj_get_x(transfer_widget(0)),lv_obj_get_y(transfer_widget(0))};
    tick(200);
    assert(search_pos.x!=lv_obj_get_x(transfer_widget(0)) || search_pos.y!=lv_obj_get_y(transfer_widget(0)));
    /* 同一个白色放大镜连接时直接归位，不经过半透明帧。 */
    ota.connected=true;
    ui_menu_transfer_view.notify(UI_NOTIFY_LANG_CHANGED,NULL);
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    lv_obj_update_layout(transfer_widget(0));
    assert(lv_obj_get_style_opa(transfer_widget(0),0)==LV_OPA_COVER);
    assert(lv_obj_get_y(transfer_widget(0))==86);
    assert(lv_obj_get_x(transfer_widget(0))==
        (lv_obj_get_content_width(lv_obj_get_parent(transfer_widget(0)))-lv_obj_get_width(transfer_widget(0)))/2);
    search_pos=(lv_point_t){lv_obj_get_x(transfer_widget(0)),lv_obj_get_y(transfer_widget(0))};
    tick(40);
    assert(search_pos.x==lv_obj_get_x(transfer_widget(0)) && search_pos.y==lv_obj_get_y(transfer_widget(0)));
    assert(lv_obj_get_style_opa(transfer_widget(0),0)==LV_OPA_COVER);
    tick(300);
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    assert(lv_obj_get_style_opa(transfer_widget(0),0)==255);
    assert(lv_obj_get_y(transfer_widget(0))==86);
    assert(lv_obj_get_x(transfer_widget(0))==
        (lv_obj_get_content_width(lv_obj_get_parent(transfer_widget(0)))-lv_obj_get_width(transfer_widget(0)))/2);
    search_pos=(lv_point_t){lv_obj_get_x(transfer_widget(0)),lv_obj_get_y(transfer_widget(0))};
    tick(200);
    assert(search_pos.x==lv_obj_get_x(transfer_widget(0)) && search_pos.y==lv_obj_get_y(transfer_widget(0)));
    /* 连接后仍以待发送内容为标题，轮询不改变图标位置。 */
    tick(200);
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    tick(600);
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    tick(600);
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    assert(search_pos.x==lv_obj_get_x(transfer_widget(0)) && search_pos.y==lv_obj_get_y(transfer_widget(0)));
    assert(lv_obj_get_style_opa(transfer_widget(0),0)==255);
    ota.connected=false; tick(250);
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    assert(lv_obj_get_style_opa(transfer_widget(0),0)==LV_OPA_COVER);
    ota.connected=true; tick(250);
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    assert(lv_obj_get_style_opa(transfer_widget(0),0)==LV_OPA_COVER);
    puts("PASS connected waiting title, stationary icon and reconnect reset");
    /* 快速状态更新合并到最新目标，进度/语言刷新不重启动画。 */
    ota=(svc_ota_status_t){.started_us=now_us+1,.state=SVC_OTA_STATE_RECEIVING,.total=100,.received=10};
    ui_menu_transfer_view.notify(UI_NOTIFY_LANG_CHANGED,NULL);
    tick(40);
    assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_SEARCH));
    assert(lv_bar_get_value(transfer_widget(2))==10);
    ota.state=SVC_OTA_STATE_FAILED; ota.err=ESP_FAIL;
    ui_menu_transfer_view.notify(UI_NOTIFY_LANG_CHANGED,NULL);
    tick(100);
    assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_FAILURE));
    assert(lv_obj_get_style_opa(transfer_widget(0),0)<255);
    ota=(svc_ota_status_t){.started_us=now_us+1,.state=SVC_OTA_STATE_RECEIVING,.total=100,.received=20};
    ui_menu_transfer_view.notify(UI_NOTIFY_LANG_CHANGED,NULL);
    assert(lv_obj_get_style_opa(transfer_widget(0),0)<255);
    for(int i=0;i<8;i++) {
        ota.received++;
        ui_menu_transfer_view.notify(UI_NOTIFY_LANG_CHANGED,NULL);
        tick(40);
    }
    assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_UPGRADE));
    assert(lv_obj_get_style_opa(transfer_widget(0),0)==255);
    assert(lv_bar_get_value(transfer_widget(2))==28);
    ota=(svc_ota_status_t){.connected=true}; asset=(svc_assets_status_t){0};
    ui_menu_transfer_view.notify(UI_NOTIFY_LANG_CHANGED,NULL); tick(350);
    puts("PASS transfer fade phases, latest state wins and progress does not restart fade");
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    assert(lv_obj_has_flag(transfer_widget(2),LV_OBJ_FLAG_HIDDEN));
    ui_menu_host_pop();
    assert(ui_menu_host_push(&ui_menu_images_view)==ESP_OK);
    asset=(svc_assets_status_t){.started_us=now_us+1,.state=SVC_ASSETS_STATE_RECEIVING};
    tick(250);
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_TRANSFER_ASSET)));
    assert(!strcmp(lv_label_get_text(transfer_widget(3)),_(LV_I18N_TRANSFER_UNKNOWN)));
    asset.total=100; tick(250);
    assert(!strcmp(lv_label_get_text(transfer_widget(3)),"0%"));
    asset=(svc_assets_status_t){.started_us=now_us+1,.state=SVC_ASSETS_STATE_RECEIVING,.total=100,.received=37};
    tick(250); snapshot("build/ui_tests/asset_receiving.bmp");
    assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_TRANSFER));
    assert(lv_bar_get_value(transfer_widget(2))==37);
    asset.state=SVC_ASSETS_STATE_SUCCESS; asset.received=100;
    tick(500); snapshot("build/ui_tests/success.bmp");
    assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_SUCCESS));
    assert(lv_bar_get_value(transfer_widget(2))==100);
    assert(lv_color_to_u32(lv_obj_get_style_bg_color(transfer_widget(2),LV_PART_INDICATOR))==lv_color_to_u32(lv_color_hex(0x00A870)));
    ui_menu_host_pop();
    assert(ui_menu_host_push(&ui_menu_transfer_view)==ESP_OK);
    ota=(svc_ota_status_t){.started_us=now_us+1,.state=SVC_OTA_STATE_FAILED,.err=ESP_FAIL,.total=100,.received=42};
    tick(500); snapshot("build/ui_tests/failure.bmp");
    assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_FAILURE));
    assert(lv_obj_has_flag(transfer_widget(2),LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_has_flag(transfer_widget(3),LV_OBJ_FLAG_HIDDEN));
    ota.started_us=now_us+1; ota.state=SVC_OTA_STATE_RECEIVING; ota.received=66;
    tick(500); snapshot("build/ui_tests/firmware_receiving.bmp");
    assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_UPGRADE));
    assert(lv_bar_get_value(transfer_widget(2))==66);
    ui_menu_host_pop(); assert(enabled==0 && !ui_menu_host_busy());
    assert(ui_menu_host_push(&ui_menu_transfer_view)==ESP_OK); tick(100);
    snapshot("build/ui_tests/reopened_waiting.bmp");
    assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_SEARCH));
    ota.connected=true;
    ui_menu_transfer_view.notify(UI_NOTIFY_LANG_CHANGED,NULL); tick(40);
    lv_obj_t *retired_icon=transfer_widget(0);
    lv_obj_t *retired_state=transfer_widget(1);
    char retired_text[128];
    snprintf(retired_text,sizeof(retired_text),"%s",lv_label_get_text(retired_state));
    lv_opa_t retired_opa=lv_obj_get_style_opa(retired_icon,0);
    lv_lib_sheet_set_state_cb(sheet,NULL);
    ui_menu_host_destroy();
    assert(enabled==0);
    tick(1200); /* 全局 destroy 后旧 screen 尚在退场，不能继续改旧图标或点号。 */
    assert(lv_obj_get_style_opa(retired_icon,0)==retired_opa);
    assert(!strcmp(lv_label_get_text(retired_state),retired_text));
    lv_obj_delete(sheet);
    tick(500);
    puts("PASS transfer views, cancellation, reentry, global destroy with live timers");
    for(int i=0;i<30;i++) {
        sheet=lv_lib_sheet_create(screen,466);
        assert(ui_menu_host_create(lv_lib_sheet_get_bottom_content(sheet),go_home)==ESP_OK);
        lv_lib_sheet_set_state_cb(sheet,state_cb);
        lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(50);
        assert(ui_menu_host_push(&ui_menu_games_view)==ESP_OK);
        ui_menu_host_pop();
        lv_lib_sheet_set_state_cb(sheet,NULL);
        ui_menu_host_destroy(); lv_obj_delete(sheet); tick(50);
    }
    puts("PASS 30 repeated create/push/pop/destroy cycles");

    /* 使用生产 Home/Panel 回调验证快捷入口与 settled 清理，不复制 state_cb。 */
    ui_page_home.build(screen);
    sheet=lv_obj_get_child(screen,0);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_TOP,false); tick(100);
    touch(118,313,true); touch(118,313,false);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_HOME,false); tick(100);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    assert(!ui_menu_host_busy() && enabled==0);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_TOP,false); tick(100);
    assert(find_text(lv_lib_sheet_get_top_content(sheet),UI_ICON_BLUETOOTH));
    tap(118,313); tick(500);
    assert(lv_screen_active()==screen);
    assert(ui_menu_host_busy() && enabled==0);
    assert(!find_text(host(),_(LV_I18N_SETTINGS_VERSION)));
    tap_text(_(LV_I18N_PAIR_BEGIN));
    assert(find_text(host(),_(LV_I18N_PAIR_WAIT)));
    lv_obj_t *begin=find_text(host(),_(LV_I18N_PAIR_BEGIN));
    assert(!begin || !lv_obj_is_visible(begin));
    tap_text(_(LV_I18N_BACK));
    assert(!ui_menu_host_busy());
    assert(find_text(host(),_(LV_I18N_SETTINGS_VERSION)));
    lv_point_t pair_row=text_tap_point(_(LV_I18N_PAIR_TITLE));
    firmware_tap(pair_row.x,pair_row.y);
    /* 第二次进页后，下一次 200 ms 状态轮询之前即可再次开始配对。 */
    begin=find_text(host(),_(LV_I18N_PAIR_BEGIN));
    assert(begin && lv_obj_is_visible(begin));
    lv_area_t begin_area;lv_obj_get_coords(begin,&begin_area);
    firmware_tap((begin_area.x1+begin_area.x2)/2,(begin_area.y1+begin_area.y2)/2);
    assert(find_text(host(),_(LV_I18N_PAIR_WAIT)));
    simulator_apps_receive_set((svc_apps_receive_status_t){0},
        (svc_apps_connection_t){.bonded=true,.connected=true,.authenticated=true});
    tick(200);
    assert(find_text(host(),_(LV_I18N_PAIR_SUCCESS)));
    tap_text(_(LV_I18N_BACK));
    tap_text(_(LV_I18N_PAIR_TITLE));
    assert(find_text(host(),_(LV_I18N_PAIR_BOUND)));
    lv_obj_t *forget=find_text(host(),_(LV_I18N_PAIR_FORGET));
    assert(forget && lv_obj_is_visible(forget));
    tap_text(_(LV_I18N_BACK));
    /* 另一个服务持有已绑定连接时，打开配对页失败；点返回和页面销毁都不能断开它。 */
    extern esp_err_t sim_pairing_open_error;
    simulator_apps_receive_set((svc_apps_receive_status_t){0},
        (svc_apps_connection_t){.bonded=true,.connected=true,.authenticated=true});
    sim_pairing_open_error=ESP_ERR_INVALID_STATE;
    for(unsigned attempt=0;attempt<2;attempt++) {
        tap_text(_(LV_I18N_PAIR_TITLE));
        assert(find_text(host(),_(LV_I18N_MENU_UNAVAILABLE)));
        begin=find_text(host(),_(LV_I18N_PAIR_BEGIN));
        forget=find_text(host(),_(LV_I18N_PAIR_FORGET));
        assert((!begin || !lv_obj_is_visible(begin)) && (!forget || !lv_obj_is_visible(forget)));
        firmware_tap(350,374); /* 旧“解除配对”区域，位于居中返回按钮之外。 */
        assert(!find_text(host(),_(LV_I18N_PAIR_FORGET_CONFIRM)));
        if(attempt==0) tap_text(_(LV_I18N_BACK));
        else ui_menu_host_pop();
        svc_apps_connection_t owner;
        assert(svc_apps_connection_get(&owner)==ESP_OK && owner.bonded && owner.connected && owner.authenticated);
        assert(find_text(host(),_(LV_I18N_SETTINGS_VERSION)));
    }
    sim_pairing_open_error=ESP_OK;
    simulator_apps_receive_set((svc_apps_receive_status_t){0},(svc_apps_connection_t){0});
    puts("PASS pairing start, Back, immediate restart and retained bond after reopening");
    ui_menu_host_pop();
    assert(ui_menu_host_push(&ui_menu_transfer_view)==ESP_OK);
    assert(!strcmp(lv_label_get_text(transfer_widget(0)),UI_ICON_SEARCH));
    ota=(svc_ota_status_t){.connected=true}; asset=(svc_assets_status_t){0};
    ui_page_home.on_notify(UI_NOTIFY_LANG_CHANGED,NULL);
    tick(1400);
    for(int lang=0;lang<LV_I18N_LANG_COUNT;lang++) {
        lv_i18n_set_lang((lv_i18n_lang_t)lang);
        ui_page_home.on_notify(UI_NOTIFY_LANG_CHANGED,NULL);
        char expected[128];
        snprintf(expected,sizeof(expected),"%s",_(LV_I18N_WAIT_FIRMWARE));
        assert(!strcmp(lv_label_get_text(transfer_widget(1)),expected));
    }
    lv_i18n_set_lang(LV_I18N_LANG_ZH);
    ui_page_home.on_notify(UI_NOTIFY_LANG_CHANGED,NULL);
    tick(600);
    assert(!strcmp(lv_label_get_text(transfer_widget(1)),_(LV_I18N_WAIT_FIRMWARE)));
    ota.connected=false; tick(250);
    puts("PASS waiting title survives Home retranslation");
    touch(233,25,true);
    for(int y=45;y<=125;y+=20) touch(233,y,true);
    assert(enabled==1);
    lv_obj_scroll_to_y(sheet,932,LV_ANIM_OFF);
    touch(233,25,false); tick(300);
    assert(enabled==1 && ui_menu_host_busy());
    touch(233,25,true);
    for(int y=45;y<=345;y+=20) touch(233,y,true);
    touch(233,345,false); tick(750);
    assert(!lv_lib_sheet_is_home(sheet));
    assert(lv_obj_get_scroll_y(sheet)==932 && enabled==1 && ui_menu_host_busy());
    tap_text(_(LV_I18N_TRANSFER_CANCEL));
    assert(enabled==0 && !ui_menu_host_busy() && !lv_lib_sheet_is_home(sheet));
    int stopped_reads=transfer_status_reads;
    tick(1000); assert(enabled==0 && transfer_status_reads==stopped_reads);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    assert(!lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    /* 搜索、接收、失败、成功均禁止下拉；按钮取消仍只回 Menu。 */
    for(int firmware=0;firmware<2;firmware++) {
        lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
        assert(ui_menu_host_push(firmware?&ui_menu_transfer_view:&ui_menu_images_view)==ESP_OK);tick(500);
        if(firmware)
            ota=(svc_ota_status_t){.started_us=now_us+1,.state=SVC_OTA_STATE_RECEIVING,.received=42,.total=100};
        else
            asset=(svc_assets_status_t){.started_us=now_us+1,.state=SVC_ASSETS_STATE_RECEIVING,.received=42,.total=100};
        tick(250); assert(lv_bar_get_value(transfer_widget(2))==42);
        drag_down(); assert(enabled==1 && lv_obj_get_scroll_y(sheet)==932);
        tap_text(_(LV_I18N_TRANSFER_CANCEL));
        assert(enabled==0 && !ui_menu_host_busy());
        stopped_reads=transfer_status_reads;
        tick(500); assert(transfer_status_reads==stopped_reads);
    }
    assert(ui_menu_host_push(&ui_menu_transfer_view)==ESP_OK);
    ota=(svc_ota_status_t){.started_us=now_us+1,.state=SVC_OTA_STATE_FAILED,.err=ESP_FAIL};
    tick(250); drag_down(); assert(enabled==1 && lv_obj_get_scroll_y(sheet)==932);
    assert_cancel_color(); tap_text(_(LV_I18N_TRANSFER_CANCEL));
    drag_down(); assert(lv_lib_sheet_is_home(sheet)); /* 退出后恢复 Menu 下拉。 */

    /* 100% 接收不是成功；成功倒计时不因语言刷新重置，且只执行一次。 */
    for(int firmware=0;firmware<2;firmware++) {
        lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
        assert(ui_menu_host_push(firmware?&ui_menu_transfer_view:&ui_menu_images_view)==ESP_OK);
        if(firmware)
            ota=(svc_ota_status_t){.started_us=now_us+1,.state=SVC_OTA_STATE_RECEIVING,.received=100,.total=100};
        else
            asset=(svc_assets_status_t){.started_us=now_us+1,.state=SVC_ASSETS_STATE_RECEIVING,.received=100,.total=100};
        tick(5500); assert(enabled==1); assert_cancel_color();
        int prior_reboots=reboots;
        if(firmware) ota.state=SVC_OTA_STATE_SUCCESS;
        else asset.state=SVC_ASSETS_STATE_SUCCESS;
        tick(200);
        assert(strstr(action_text(),"(5s)"));
        assert((lv_color_to_u32(lv_obj_get_style_bg_color(transfer_widget(5),0)) & 0xffffff)!=0x70362c);
        tick(300); /* 截稳定态图标；按钮倒计时仍从业务 SUCCESS 开始。 */
        snapshot(firmware ? "build/ui_tests/firmware_success.bmp" : "build/ui_tests/asset_success.bmp");
        drag_down(); assert(enabled==1 && lv_obj_get_scroll_y(sheet)==932);
        tick(1400);
        ui_page_home.on_notify(UI_NOTIFY_LANG_CHANGED,NULL);
        assert(strstr(action_text(),"s)"));
        assert(!strstr(action_text(),"(5s)"));
        assert(reboots==prior_reboots && enabled==1);
        tick(2500);
        if(firmware) {
            assert(reboots==prior_reboots+1);
            tick(2000); assert(reboots==prior_reboots+1);
            ui_menu_host_pop();
        } else assert(enabled==0 && lv_lib_sheet_is_home(sheet));
    }
    /* 手动成功按钮立即执行；新传输取代旧成功时取消旧倒计时。 */
    for(int firmware=0;firmware<2;firmware++) {
        lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
        assert(ui_menu_host_push(firmware?&ui_menu_transfer_view:&ui_menu_images_view)==ESP_OK);
        if(firmware) ota=(svc_ota_status_t){.started_us=now_us+1,.state=SVC_OTA_STATE_SUCCESS};
        else asset=(svc_assets_status_t){.started_us=now_us+1,.state=SVC_ASSETS_STATE_SUCCESS};
        tick(200); int prior_reboots=reboots;
        tap(233,378);
        if(firmware) {
            assert(reboots==prior_reboots+1);
            tick(5500); assert(reboots==prior_reboots+1);
            ui_menu_host_pop();
        } else assert(lv_lib_sheet_is_home(sheet) && enabled==0);
    }
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    assert(ui_menu_host_push(&ui_menu_images_view)==ESP_OK);
    asset=(svc_assets_status_t){.started_us=now_us+1,.state=SVC_ASSETS_STATE_SUCCESS}; tick(2200);
    asset.started_us=now_us+1; asset.state=SVC_ASSETS_STATE_RECEIVING; tick(5500);
    assert(enabled==1 && ui_menu_host_busy()); assert_cancel_color();
    asset.state=SVC_ASSETS_STATE_SUCCESS; tick(200); assert(strstr(action_text(),"(5s)"));
    ui_page_home.destroy(); lv_obj_clean(screen); tick(100);
    int prior_reboots=reboots; tick(5500); assert(reboots==prior_reboots && enabled==0);
    /* 用户选择必须跨 Sheet 收放、子页退出及 Home 重建保留。 */
    ui_page_home.build(screen); sheet=lv_obj_get_child(screen,0);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    ui_menu_root_reset(); ui_menu_host_set_active(true);
    tap(383,233); tap(383,233); tap(383,233); /* 应用大厅，逻辑 index=3 */
    assert(lv_obj_get_scroll_x(track())==(UI_MENU_COUNT+UI_MENU_GAMES)*150);
    drag_down(); assert(lv_lib_sheet_is_home(sheet));
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    assert(lv_obj_get_scroll_x(track())==(UI_MENU_COUNT+UI_MENU_GAMES)*150);
    tap(233,233); assert(lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    drag_down(); assert(lv_lib_sheet_is_home(sheet));
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    tap(233,233); assert(lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    swipe_horizontal(440,100,233);
    assert(!lv_lib_sheet_is_home(sheet) && !lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_get_scroll_x(track())==(UI_MENU_COUNT+UI_MENU_GAMES)*150);
    ui_page_home.destroy(); lv_obj_clean(screen); tick(100);
    ui_page_home.build(screen); sheet=lv_obj_get_child(screen,0);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    assert(lv_obj_get_scroll_x(track())==(UI_MENU_COUNT+UI_MENU_GAMES)*150);
    ui_page_home.destroy(); lv_obj_clean(screen); tick(100);
    puts("PASS Menu selection survives close/reopen, child exit and Home recreation");
    test_system_pages();
    ui_page_home.build(screen); sheet=lv_obj_get_child(screen,0); tick(100);
    unsigned home_children=lv_obj_get_child_count(screen);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL);
    assert(lv_obj_get_child_count(screen)==home_children); /* 菜单不能锁屏。 */
    assert(ui_menu_host_push(&ui_menu_settings_view)==ESP_OK);
    ui_page_home.on_notify(UI_NOTIFY_KEY_SHORT,NULL); tick(100);
    assert(!lv_lib_sheet_is_home(sheet)); /* 第一下仅返回菜单根。 */
    assert(!lv_obj_has_flag(root(),LV_OBJ_FLAG_HIDDEN));
    assert(ui_menu_host_push(&ui_menu_transfer_view)==ESP_OK);
    int key_reboots=reboots;
    ui_page_home.on_notify(UI_NOTIFY_KEY_SHORT,NULL); tick(100);
    assert(enabled==1 && ui_menu_host_busy() && reboots==key_reboots);
    ui_page_home.on_notify(UI_NOTIFY_KEY_DOUBLE,NULL);
    ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL);
    assert(enabled==1 && ui_menu_host_busy());
    disable_error=ESP_FAIL;
    tap_text(_(LV_I18N_TRANSFER_CANCEL));
    assert(enabled==1 && ui_menu_host_busy()); /* 停服务失败时不能离页。 */
    disable_error=ESP_OK;
    tap_text(_(LV_I18N_TRANSFER_CANCEL));
    assert(enabled==0 && !ui_menu_host_busy());
    assert(!lv_lib_sheet_is_home(sheet));
    ui_page_home.on_notify(UI_NOTIFY_KEY_SHORT,NULL); tick(500);
    assert(lv_lib_sheet_is_home(sheet));
    ui_page_home.on_notify(UI_NOTIFY_KEY_DOUBLE,NULL);
    ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL);
    assert(lv_obj_get_child_count(screen)==home_children); /* 删除模式不能锁屏。 */
    ui_page_home.on_notify(UI_NOTIFY_KEY_SHORT,NULL);
    lv_obj_set_style_bg_color(screen,lv_color_white(),0);
    lv_obj_set_style_bg_opa(screen,LV_OPA_COVER,0);
    ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL); tick(100);
    assert(lv_obj_get_child_count(screen)==home_children+1); /* 锁层拦截所有触摸。 */
    lv_obj_t *lock_badge=lv_obj_get_child(lv_obj_get_child(screen,-1),0);
    assert(lv_obj_get_width(lock_badge)==56 && lv_obj_get_height(lock_badge)==56);
    assert(lv_obj_get_style_radius(lock_badge,0)==LV_RADIUS_CIRCLE);
    assert(lv_obj_get_style_bg_opa(lock_badge,0)==192);
    assert(!strcmp(lv_label_get_text(lv_obj_get_child(lock_badge,0)),UI_ICON_LOCK));
    lv_area_t lock_icon_area;
    lv_obj_get_coords(lv_obj_get_child(lock_badge,0),&lock_icon_area);
    assert(lock_icon_area.y1==26);
    drag_down(); assert(lv_lib_sheet_is_home(sheet));
    ui_page_home.on_notify(UI_NOTIFY_KEY_SHORT,NULL); tick(100);
    assert(lv_obj_get_child_count(screen)==home_children+1);
    for(int lang=0;lang<LV_I18N_LANG_COUNT;lang++) {
        lv_i18n_set_lang((lv_i18n_lang_t)lang); ui_retranslate(screen);
        ui_page_home_touch_wake(); tick(100);
        /* 提示文字两端须留在圆屏内。 */
        lv_area_t hint;
        lv_obj_get_coords(lv_obj_get_child(lv_obj_get_child(screen,-1),1),&hint);
        int dy=233-hint.y1, half=lv_area_get_width(&hint)/2;
        assert(half>40 && half*half+dy*dy<226*226);
        char path[64]; snprintf(path,sizeof(path),"build/ui_tests/home_locked_%d.bmp",lang); snapshot(path);
        tick(700);
    }
    lv_i18n_set_lang(LV_I18N_LANG_EN); ui_retranslate(screen);
    ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL); tick(100);
    assert(!ui_page_home_is_locked());
    assert(lv_obj_get_child_count(screen)==home_children+1); /* 已解锁，但提示仍短暂可见。 */
    lv_obj_t *unlock_layer=lv_obj_get_child(screen,-1);
    assert(!lv_obj_has_flag(unlock_layer,LV_OBJ_FLAG_CLICKABLE));
    lock_badge=lv_obj_get_child(unlock_layer,0);
    assert(!strcmp(lv_label_get_text(lv_obj_get_child(lock_badge,0)),"\xEE\x98\x97"));
    lv_obj_get_coords(lv_obj_get_child(lock_badge,0),&lock_icon_area);
    assert(lock_icon_area.y1==26);
    assert(lv_obj_get_style_bg_opa(lock_badge,0)==192);
    lv_font_glyph_dsc_t unlocked_glyph;
    assert(lv_font_get_glyph_dsc(&ui_font_iconfont36,&unlocked_glyph,0xe617,0));
    snapshot("build/ui_tests/home_unlocked.bmp");
    /* 提示还在时恢复下拉，证明灰圆和图标没有挡住触摸。 */
    drag_down(); assert(!lv_lib_sheet_is_home(sheet));
    tick(800);
    assert(lv_obj_get_child_count(screen)==home_children);
    ui_page_home.on_notify(UI_NOTIFY_KEY_SHORT,NULL); tick(500);
    /* 快速锁/解锁/再锁：旧提示结束不能删掉新锁层。 */
    ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL); tick(50);
    ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL); tick(50);
    ui_page_home.on_notify(UI_NOTIFY_KEY_LONG,NULL); tick(1000);
    assert(ui_page_home_is_locked());
    assert(lv_obj_get_child_count(screen)==home_children+1);
    assert(lv_obj_get_style_bg_opa(lv_obj_get_child(screen,-1),0)==LV_OPA_TRANSP);
    ui_page_home.destroy(); lv_obj_clean(screen); tick(100);
    puts("PASS home-only key lock, touch interception, unlock and key back");
    puts("PASS transfer swipe lock, Cancel to Menu, success actions/countdowns and lifecycle cleanup");
    /* 同一个 Home 内恢复设置，再打开快捷栏必须与服务值一致。 */
    svc_settings_brightness_set(37); svc_settings_volume_set(64);
    lv_i18n_set_lang(LV_I18N_LANG_ZH);
    ui_page_home.build(screen); sheet=lv_obj_get_child(screen,0); tick(100);
    lv_obj_t *brightness_slider=lv_obj_get_parent(find_text(screen,UI_ICON_BRIGHTNESS));
    lv_obj_t *volume_slider=lv_obj_get_parent(find_text(screen,UI_ICON_VOLUME));
    assert(lv_slider_get_value(brightness_slider)==37 && lv_slider_get_value(volume_slider)==64);
    lv_lib_sheet_set_position(sheet,LV_LIB_SHEET_POS_BOTTOM,false); tick(100);
    assert(ui_menu_host_push(&ui_menu_settings_view)==ESP_OK); tick(100);
    tap_text("恢复出厂设置"); tap_text("确认恢复"); tick(600);
    assert(lv_lib_sheet_is_home(sheet));
    drag_down();
    ui_page_home_panel_sync_settings();
    assert(lv_slider_get_value(brightness_slider)==25 && lv_slider_get_value(volume_slider)==50);
    assert(find_text(lv_lib_sheet_get_top_content(sheet),UI_ICON_BLUETOOTH));
    ui_page_home.destroy(); lv_obj_clean(screen); tick(100);
    puts("PASS factory reset refreshes existing quick-panel brightness and volume sliders");
    test_receive_wait();
    test_ota_pairing_display();
    test_interaction_controls();
    test_power_key();
    test_home_held_touch();
    test_charge_navigation();
    test_transfer_event_protection();
    test_charger_transition_timing();
    test_apps_hall();
    test_apps_idle_charge();
    test_auto_lock();
    puts("ALL UI TESTS PASSED");
    return 0;
}

void svc_apps_brightness_poll(void) {}
bool svc_apps_mic_requested(void) { return mic_requested; }
void svc_apps_mic_force_close(void) { mic_requested=mic_indicator_seen=false; }
void svc_apps_mic_indicator_visible(void) {
    lv_obj_t *dot=lv_obj_get_child(lv_layer_sys(),-1);
    assert(mic_requested && dot && lv_obj_get_width(dot)==12);
    assert((lv_color_to_u32(lv_obj_get_style_bg_color(dot,0)) & 0xffffff)==0xff302d);
    mic_indicator_seen=true;
}
void svc_apps_mic_screen_block(bool blocked) {
    mic_blocked=blocked;
    if (blocked) svc_apps_mic_force_close();
}
bool svc_apps_screen_idle_allowed(int battery_pct,bool powered) {(void)battery_pct;(void)powered;return false;}
