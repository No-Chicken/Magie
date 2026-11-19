/* Windows 和无窗口截图共用生产 ui_init；此文件不参与固件构建。 */
#include <Windows.h>
#include <DbgHelp.h>
#pragma comment(lib, "Dbghelp.lib")
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "lvgl.h"
#include "simulator_round_display.h"
#include "simulator_stubs.h"
extern "C" {
#include "ui.h"
#include "ui_input.h"
#include "ui_notify.h"
#include "ui_icons.h"
#include "lv_lib_pm.h"
#include "lv_lib_sheet.h"
#include "menu/ui_menu_host.h"
#include "menu/views/ui_menu_views.h"
#include "svc_settings.h"
#include "svc_device_info.h"
#include "svc_ota.h"
#include "lv_i18n.h"
#include "ui_apps_mobile_dialog.h"
#include "svc_apps.h"
#include "system/ui_page_charge.h"
void simulator_apps_mobile_set(svc_apps_mobile_request_t);
}

static lv_indev_data_t input;
static bool headless;
static uint32_t ticks;
/* 调用者持 lv_lock；只比较指针，窗口关闭后不解引用旧 display。 */
static bool display_alive(lv_display_t *display)
{
    for(lv_display_t *current=lv_display_get_next(nullptr); current; current=lv_display_get_next(current))
        if(current==display) return true;
    return false;
}
static LONG WINAPI crash_report(EXCEPTION_POINTERS *exception)
{
    SymInitialize(GetCurrentProcess(),nullptr,TRUE);
    char storage[sizeof(SYMBOL_INFO)+256]={};
    SYMBOL_INFO *symbol=reinterpret_cast<SYMBOL_INFO *>(storage);
    symbol->SizeOfStruct=sizeof(SYMBOL_INFO); symbol->MaxNameLen=255;
    DWORD64 offset=0, address=reinterpret_cast<DWORD64>(exception->ExceptionRecord->ExceptionAddress);
    if(SymFromAddr(GetCurrentProcess(),address,&offset,symbol))
        std::fprintf(stderr,"Crash 0x%08lx at %s + 0x%llx\n",exception->ExceptionRecord->ExceptionCode,symbol->Name,offset);
    else std::fprintf(stderr,"Crash 0x%08lx at %p\n",exception->ExceptionRecord->ExceptionCode,exception->ExceptionRecord->ExceptionAddress);
    return EXCEPTION_EXECUTE_HANDLER;
}
static void read_pointer(lv_indev_t *, lv_indev_data_t *out) { *out = input; }
static uint32_t simulated_tick() { return ticks; }
static lv_draw_buf_t *capture_frame;
static void flush(lv_display_t *d, const lv_area_t *area, uint8_t *pixels)
{
    if(capture_frame) {
        unsigned width=(unsigned)(area->x2-area->x1+1);
        for(int y=area->y1;y<=area->y2;y++)
            std::memcpy(capture_frame->data+y*capture_frame->header.stride+area->x1*4,
                        pixels+(y-area->y1)*width*4,width*4);
    }
    lv_display_flush_ready(d);
}
static void advance(unsigned ms)
{
    for (unsigned elapsed=0; elapsed<ms; elapsed+=10) {
        if (headless) ticks += 10; else Sleep(10);
        lv_timer_handler();
    }
}
static void swipe(int from, int to)
{
    input.point.x=233; input.point.y=from; input.state=LV_INDEV_STATE_PRESSED; advance(80);
    for (int i=1; i<=20; ++i) { input.point.y=from+(to-from)*i/20; advance(16); }
    input.state=LV_INDEV_STATE_RELEASED; advance(700);
}
static void horizontal_swipe(int from, int to)
{
    input.point.x=from; input.point.y=240; input.state=LV_INDEV_STATE_PRESSED; advance(80);
    for (int i=1; i<=20; ++i) { input.point.x=from+(to-from)*i/20; advance(16); }
    input.state=LV_INDEV_STATE_RELEASED; advance(700);
}
static bool capture(const char *path)
{
    lv_obj_update_layout(lv_screen_active());
    lv_obj_t *target=lv_screen_active();
    if(headless && ui_apps_mobile_dialog_active()) {
        lv_obj_update_layout(lv_layer_top());
        lv_obj_t *dialog=lv_obj_get_child(lv_layer_top(),-1);
        /* An opaque full-screen modal can be captured directly; partial
         * refresh strips need not be composited over the underlying hall. */
        if(dialog && lv_obj_get_width(dialog)==466 && lv_obj_get_height(dialog)==466 &&
           lv_obj_get_style_bg_opa(dialog,LV_PART_MAIN)==LV_OPA_COVER)target=dialog;
    }
    lv_draw_buf_t *buf=lv_snapshot_take(target, LV_COLOR_FORMAT_XRGB8888);
    if (!buf) { std::fprintf(stderr,"Snapshot failed\n"); return false; }
    if(headless && ui_apps_mobile_dialog_active() && target==lv_screen_active()) {
        capture_frame=buf;lv_obj_invalidate(lv_screen_active());lv_obj_invalidate(lv_layer_top());
        lv_refr_now(nullptr);capture_frame=nullptr;
    }
    simulator_round_display_mask_snapshot(buf);
    const int width=buf->header.w, height=buf->header.h;
    BITMAPFILEHEADER file={}; BITMAPINFOHEADER info={};
    file.bfType=0x4d42; file.bfOffBits=sizeof(file)+sizeof(info); file.bfSize=file.bfOffBits+width*height*4;
    info.biSize=sizeof(info); info.biWidth=width; info.biHeight=-height;
    info.biPlanes=1; info.biBitCount=32; info.biCompression=BI_RGB; info.biSizeImage=width*height*4;
    FILE *out=std::fopen(path,"wb");
    bool ok=out && std::fwrite(&file,sizeof(file),1,out)==1 && std::fwrite(&info,sizeof(info),1,out)==1;
    if (ok) for (int y=0; y<height; ++y) {
        if (std::fwrite(buf->data+y*buf->header.stride,width*4,1,out)!=1) { ok=false; break; }
    }
    if(out && std::fclose(out)!=0) ok=false;
    lv_draw_buf_destroy(buf);
    if(ok) std::printf("Captured %s (%dx%d)\n",path,width,height);
    return ok;
}
static lv_obj_t *find_label(lv_obj_t *root, const char *text)
{
    if(lv_obj_check_type(root,&lv_label_class) && !std::strcmp(lv_label_get_text(root),text)) return root;
    for(uint32_t i=0;i<lv_obj_get_child_count(root);++i) {
        lv_obj_t *found=find_label(lv_obj_get_child(root,i),text);
        if(found) return found;
    }
    return nullptr;
}
static bool capture_connected(const char *dir)
{
    simulator_set_bluetooth_connected(true);advance(400);
    if(!find_label(lv_screen_active(),_(LV_I18N_WAIT_FIRMWARE)))return false;
    return capture((std::string(dir)+"/connected-waiting.bmp").c_str());
}
static bool capture_receive_wait(const char *dir)
{
    ui_menu_host_pop();advance(400);
    if(ui_menu_host_push(&ui_menu_transfer_view)!=ESP_OK)return false;
    advance(180000);
    return ui_menu_host_busy() && find_label(lv_screen_active(),_(LV_I18N_WAIT_FIRMWARE)) &&
        capture((std::string(dir)+"/receive-waiting.bmp").c_str());
}
static bool capture_ota_states(const char *dir,svc_transfer_channel_t channel)
{
    const char *prefix=channel==SVC_TRANSFER_USB?"usb":"ble";
    auto save=[dir,prefix](const char *name) {
        return capture((std::string(dir)+"/"+prefix+"-"+name+".bmp").c_str());
    };
    ui_menu_host_go_home();advance(500);
    if(std::strcmp(lv_lib_pm_current(),"home")) {
        if(lv_lib_pm_goto_dir("home",LV_LIB_PM_DIR_NONE)!=ESP_OK)return false;
        advance(500);
    }
    swipe(400,40);
    if(!ui_menu_host_active() || ui_menu_host_push(&ui_menu_transfer_view)!=ESP_OK)return false;
    simulator_set_ota_channel(channel);
    simulator_set_bluetooth_connected(false);
    advance(400);
    lv_obj_t *icon=find_label(lv_screen_active(),UI_ICON_SEARCH);
    if(!icon || !save("waiting"))return false;
    const int x=lv_obj_get_x(icon),y=lv_obj_get_y(icon);
    bool moved=false;
    for(unsigned frame=0;frame<15;frame++) {
        char name[48];std::snprintf(name,sizeof(name),"waiting-motion-%02u",frame);
        if(!save(name))return false;advance(80);
        moved=moved || lv_obj_get_x(icon)!=x || lv_obj_get_y(icon)!=y;
    }
    if(!moved)return false;
    simulator_set_bluetooth_connected(true);
    ui_menu_transfer_view.notify(UI_NOTIFY_LANG_CHANGED,nullptr);
    for(unsigned frame=0;frame<4;frame++) {
        char name[48];std::snprintf(name,sizeof(name),"connected-%u",frame);
        if(!save(name))return false;advance(600);
    }
    for(unsigned percent : {0u,37u,100u}) {
        simulator_set_ota_status(SVC_OTA_STATE_RECEIVING,percent,100,ESP_OK);
        advance(400);char name[48];std::snprintf(name,sizeof(name),"receiving-%u",percent);
        if(!save(name))return false;
    }
    simulator_set_ota_status(SVC_OTA_STATE_FAILED,37,100,ESP_FAIL);
    advance(400);if(!save("failed"))return false;
    simulator_set_ota_status(SVC_OTA_STATE_SUCCESS,100,100,ESP_OK);
    advance(400);if(!save("success"))return false;
    ui_menu_host_pop();advance(400);
    if(ui_menu_host_push(&ui_menu_transfer_view)!=ESP_OK)return false;
    advance(180000);
    if(!ui_menu_host_busy() || !find_label(lv_screen_active(),_(LV_I18N_WAIT_FIRMWARE)) || !save("long-wait"))return false;
    ui_menu_host_pop();advance(400);
    return true;
}
static lv_obj_t *find_last_label(lv_obj_t *root, const char *text)
{
    if(lv_obj_has_flag(root,LV_OBJ_FLAG_HIDDEN))return nullptr;
    for(int32_t i=(int32_t)lv_obj_get_child_count(root)-1;i>=0;--i) {
        lv_obj_t *found=find_last_label(lv_obj_get_child(root,i),text);
        if(found) return found;
    }
    return lv_obj_check_type(root,&lv_label_class) && !std::strcmp(lv_label_get_text(root),text) ? root : nullptr;
}
/* 点最上层（最后创建）的同名按钮：确认页主按钮与页面按钮可以同名。 */
static bool click_text(const char *text)
{
    lv_obj_t *label=find_last_label(lv_screen_active(),text);
    if(!label || !lv_obj_has_flag(lv_obj_get_parent(label),LV_OBJ_FLAG_CLICKABLE))return false;
    lv_obj_send_event(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);advance(400);
    return true;
}
/* 设置 → 配对：未配对、等待、配对码、成功、已配对、解除确认及确认后的状态。 */
static bool capture_pairing(const char *dir)
{
    auto save=[dir](const char *name) { return capture((std::string(dir)+"/"+name+".bmp").c_str()); };
    auto save_pair=[&save](const char *name, lv_i18n_key_t state) {
        if(!find_last_label(lv_screen_active(),_(state))) {
            std::fprintf(stderr,"Pairing screen state check failed: %s\n",name);
            return false;
        }
        return save(name);
    };
    ui_menu_host_go_home();advance(500);
    swipe(400,40);
    simulator_set_pairing(false,false,false,false);
    if(!ui_menu_host_active() || ui_menu_host_push(&ui_menu_settings_view)!=ESP_OK)return false;
    advance(300);
    if(ui_menu_host_push(&ui_menu_pairing_view)!=ESP_OK)return false;
    advance(400);
    if(!save_pair("pair-unbound",LV_I18N_PAIR_UNBOUND))return false;
    if(!click_text(_(LV_I18N_PAIR_BEGIN)) || !save_pair("pair-waiting",LV_I18N_PAIR_WAIT))return false;
    simulator_set_pairing(false,true,true,false);advance(400);
    if(!save_pair("pair-code",LV_I18N_APPS_PAIR_CODE))return false;
    simulator_set_pairing(true,false,false,true);advance(400);
    if(find_last_label(lv_screen_active(),_(LV_I18N_PAIR_FORGET)) ||
       !save_pair("pair-success",LV_I18N_PAIR_SUCCESS))return false;
    simulator_set_pairing(true,false,false,false);advance(400);
    if(!save_pair("pair-bound",LV_I18N_PAIR_BOUND))return false;
    if(!click_text(_(LV_I18N_PAIR_FORGET)) ||
       !save_pair("pair-confirm",LV_I18N_PAIR_FORGET_CONFIRM))return false;
    if(!click_text(_(LV_I18N_PAIR_FORGET)) || !find_last_label(lv_screen_active(),_(LV_I18N_PAIR_BEGIN)) ||
       !save_pair("pair-confirmed",LV_I18N_PAIR_UNBOUND))return false;
    ui_menu_host_pop();advance(400);
    ui_menu_host_go_home();advance(500);
    /* 已配对但手机未连接时的固件等待页。 */
    swipe(400,40);
    simulator_set_pairing(true,false,false,false);
    if(!ui_menu_host_active() || ui_menu_host_push(&ui_menu_transfer_view)!=ESP_OK)return false;
    advance(400);if(!save("ble-waiting-bound"))return false;
    ui_menu_host_pop();advance(400);
    ui_menu_host_go_home();advance(500);
    /* 应用接收页的三种连接状态。 */
    const struct {bool bonded,connected;const char *name;} installs[]={
        {false,false,"app-install-unbound"},{true,false,"app-install-bound"},{true,true,"app-install-connected"}};
    for(const auto &state : installs) {
        simulator_set_pairing(state.bonded,false,false,state.connected);
        if(lv_lib_pm_push("app_install")!=ESP_OK)return false;
        advance(500);if(!save(state.name))return false;
        lv_lib_pm_pop();advance(500);
    }
    simulator_set_pairing(false,false,false,false);
    return true;
}
static bool capture_hwtest(const char *dir)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_t *firmware = find_label(screen, _(LV_I18N_VERSION_FIRMWARE));
    if (!firmware) return false;
    lv_area_t area;
    lv_obj_get_coords(firmware, &area);
    input.point.x = (area.x1 + area.x2) / 2;
    input.point.y = (area.y1 + area.y2) / 2;
    for (int tap = 1; tap <= 10; ++tap) {
        input.state = LV_INDEV_STATE_PRESSED;
        advance(70);
        input.state = LV_INDEV_STATE_RELEASED;
        advance(70);
        bool opened = find_label(screen, _(LV_I18N_HWTEST_TITLE)) != nullptr;
        if (opened != (tap == 10)) {
            std::fprintf(stderr, "Hardware test entry mismatch at firmware tap %d\n", tap);
            return false;
        }
    }
    if (!capture((std::string(dir) + "/hardware-test.bmp").c_str())) return false;
    swipe(390, 190);
    lv_obj_t *pogo = find_label(screen, _(LV_I18N_HWTEST_POGO));
    if (!pogo || !lv_obj_is_visible(pogo) ||
        !capture((std::string(dir) + "/hardware-test-scrolled.bmp").c_str())) return false;
    horizontal_swipe(440, 100);
    if (find_label(screen, _(LV_I18N_HWTEST_TITLE)) ||
        !find_label(screen, _(LV_I18N_VERSION_FIRMWARE))) return false;
    std::puts("Hardware test entry, scroll and back passed");
    return true;
}

static bool capture_all(const char *dir)
{
    auto save=[dir](const char *name) { return capture((std::string(dir)+"/"+name+".bmp").c_str()); };
    advance(4200);
    lv_point_t corners[]={{0,0},{465,0},{0,465},{465,465}};
    lv_point_t visible[]={{233,233},{233,0},{233,465},{0,233},{465,233}};
    for(auto &point : corners) {
        if(!lv_indev_search_obj(lv_layer_sys(),&point)) {
            std::fprintf(stderr,"Round screen corner did not block input\n"); return false;
        }
    }
    for(auto &point : visible) {
        if(lv_indev_search_obj(lv_layer_sys(),&point)) {
            std::fprintf(stderr,"Round screen mask blocked a visible point\n"); return false;
        }
    }
    std::puts("Round screen input boundary passed");
    if(std::strcmp(lv_lib_pm_current(),"home")) return false;
    lv_obj_t *home_sheet=lv_obj_get_child(lv_screen_active(),-1);
    lv_lib_sheet_set_position(home_sheet,LV_LIB_SHEET_POS_HOME,false);
    advance(100);
    lv_obj_t *quick_panel=lv_lib_sheet_get_top_content(home_sheet);
    lv_obj_t *bluetooth_icon=find_label(quick_panel,UI_ICON_BLUETOOTH);
    if(!bluetooth_icon || find_label(quick_panel,UI_ICON_SETTINGS) ||
       lv_obj_is_visible(bluetooth_icon) || !save("home")) return false;
    swipe(80,400);
    if(!lv_obj_is_visible(bluetooth_icon) || !save("quick-panel")) return false;
    lv_area_t bluetooth_area;
    lv_obj_get_coords(bluetooth_icon,&bluetooth_area);
    input.point.x=(bluetooth_area.x1+bluetooth_area.x2)/2;
    input.point.y=(bluetooth_area.y1+bluetooth_area.y2)/2;
    input.state=LV_INDEV_STATE_PRESSED; advance(100);
    input.state=LV_INDEV_STATE_RELEASED; advance(700);
    if(!find_last_label(lv_screen_active(),_(LV_I18N_PAIR_BEGIN)) ||
       !save("quick-panel-pairing")) {
        std::fprintf(stderr,"Quick panel Bluetooth did not open pairing\n");
        return false;
    }
    if(!click_text(_(LV_I18N_BACK)) ||
       !find_last_label(lv_screen_active(),_(LV_I18N_SETTINGS_LANGUAGE))) {
        std::fprintf(stderr,"Pairing Back did not open Settings\n");
        return false;
    }
    std::puts("Quick panel Bluetooth and pairing Back passed");
    ui_menu_host_go_home(); advance(700);
    swipe(400,40);
    if(!ui_menu_host_active()) { std::fprintf(stderr,"Menu swipe did not activate launcher\n"); return false; }
    if(!save("menu")) return false;
    if(ui_menu_host_push(&ui_menu_settings_view)!=ESP_OK) return false;
    advance(400); if(!save("settings")) return false;
    if(!find_label(lv_screen_active(),_(LV_I18N_PAIR_TITLE))) return false;
    ui_menu_host_pop();advance(200);
    if (ui_menu_host_push(&ui_menu_settings_view)!=ESP_OK) return false;
    advance(250);
    lv_obj_t *version_label=find_label(lv_screen_active(),_(LV_I18N_SETTINGS_VERSION));
    if (!version_label) return false;
    lv_obj_send_event(lv_obj_get_parent(version_label),LV_EVENT_CLICKED,nullptr); advance(250);
    if (!find_label(lv_screen_active(),"TinyRT") || !find_label(lv_screen_active(),"SDK") ||
        !find_label(lv_screen_active(),svc_device_info_get()->firmware_version) ||
        find_label(lv_screen_active(),"ESP-IDF") || find_label(lv_screen_active(),"LVGL") || !save("version-info")) return false;
    swipe(370,190); if (!save("version-info-scrolled")) return false;
    horizontal_swipe(440,100);
    lv_obj_t *language_label=find_label(lv_screen_active(),_(LV_I18N_SETTINGS_LANGUAGE));
    if(!language_label || find_label(lv_screen_active(),_(LV_I18N_BACK))) return false;
    if (!click_text(_(LV_I18N_SETTINGS_VERSION)) || !capture_hwtest(dir)) return false;
    horizontal_swipe(440, 100);
    language_label = find_label(lv_screen_active(), _(LV_I18N_SETTINGS_LANGUAGE));
    if (!language_label) return false;
    lv_area_t language_area; lv_obj_get_coords(language_label,&language_area);
    input.point.x=(language_area.x1+language_area.x2)/2;
    input.point.y=(language_area.y1+language_area.y2)/2;
    input.state=LV_INDEV_STATE_PRESSED; advance(180);
    if(!save("settings-pressed")) return false;
    input.state=LV_INDEV_STATE_RELEASED; advance(400);
    if(!find_label(lv_screen_active(),"한국어") || !save("language")) return false;
    horizontal_swipe(440,100);
    if(!find_label(lv_screen_active(),_(LV_I18N_SETTINGS_VERSION))) return false;
    swipe(370,165);
    if(find_label(lv_screen_active(),"TODO") || !find_label(lv_screen_active(),_(LV_I18N_SETTINGS_RESET)) || !save("settings-scrolled")) return false;
    swipe(165,400);
    lv_obj_t *reset_label=find_label(lv_screen_active(),_(LV_I18N_SETTINGS_RESET));
    if(!reset_label) return false;
    lv_obj_scroll_to_view(lv_obj_get_parent(reset_label),LV_ANIM_OFF); advance(120);
    lv_area_t reset_area; lv_obj_get_coords(reset_label,&reset_area);
    input.point.x=(reset_area.x1+reset_area.x2)/2; input.point.y=(reset_area.y1+reset_area.y2)/2;
    input.state=LV_INDEV_STATE_PRESSED; advance(100);
    input.state=LV_INDEV_STATE_RELEASED; advance(400);
    if(!find_label(lv_screen_active(),_(LV_I18N_SETTINGS_RESET_TITLE)) || !save("factory-reset")) return false;
    horizontal_swipe(26,360);
    if(ui_menu_host_push(&ui_menu_language_view)!=ESP_OK) return false;
    advance(200); swipe(25,345);
    if(ui_menu_host_active()) { std::fprintf(stderr,"Language handle did not return Home\n"); return false; }
    if(!save("language-pull-home")) return false;
    swipe(400,40);
    if(!ui_menu_host_active()) return false;
    std::puts("Settings scroll, pressed state, language, horizontal Back and handle-to-Home passed");
    if(ui_menu_host_push(&ui_menu_games_view)!=ESP_OK) return false;
    advance(400); if(!save("games")) return false;
    horizontal_swipe(350,130);if(!save("games-add"))return false;
    ui_menu_host_pop(); advance(400);
    if(ui_menu_host_push(&ui_menu_transfer_view)!=ESP_OK) return false;
    advance(800); if(!ui_menu_host_busy() || !save("bluetooth-ota")) return false;
    /* Global phone confirmation also appears over the Host without a new screen. */
    if(lv_lib_pm_goto_dir("apps",LV_LIB_PM_DIR_NONE)!=ESP_OK)return false;
    advance(400);
    for(unsigned kind=1;kind<=2;kind++) {
        svc_apps_mobile_request_t request={};request.token=900+kind;
        request.kind=(svc_apps_mobile_kind_t)kind;request.state=SVC_APPS_MOBILE_WAITING;
        std::snprintf(request.title,sizeof(request.title),"Puff");
        simulator_apps_mobile_set(request);advance(120);
        if(!ui_apps_mobile_dialog_active() || !save(kind==1?"mobile-delete":"mobile-install"))return false;
        if(kind==1){request.state=SVC_APPS_MOBILE_DONE;request.result=TINYRT_IO_ERROR;simulator_apps_mobile_set(request);advance(120);if(!save("mobile-failed"))return false;}
        ui_apps_mobile_dialog_back();advance(120);
    }
    if(lv_lib_pm_goto_dir("home",LV_LIB_PM_DIR_NONE)!=ESP_OK)return false;
    advance(400);
    swipe(400,40);
    if(!ui_menu_host_active() || ui_menu_host_push(&ui_menu_transfer_view)!=ESP_OK)return false;
    advance(400);
    if(!capture_connected(dir)) return false;
    if(!capture_receive_wait(dir)) return false;
    ui_menu_host_go_home(); advance(700);
    lv_lib_pm_goto("gif"); advance(500); if(!save("gallery-gif-empty"))return false;
    if(!capture_ota_states(dir,SVC_TRANSFER_BLE) || !capture_ota_states(dir,SVC_TRANSFER_USB))return false;
    if(!capture_pairing(dir))return false;
    ui_menu_host_go_home();advance(500);
    if(ui_page_charge_enter()!=ESP_OK)return false;
    ui_page_charge_set_charging(true,false);advance(500);if(!save("charge-charging"))return false;
    ui_page_charge_set_charging(false,true);advance(400);if(!save("charge-complete"))return false;
    ui_page_charge_back(LV_LIB_PM_DIR_NONE);advance(500);
    if(lv_lib_pm_push("shutdown")!=ESP_OK)return false;
    advance(500);if(!save("shutdown"))return false;
    lv_lib_pm_pop();advance(500);
    if(lv_lib_pm_goto_dir("startup",LV_LIB_PM_DIR_NONE)!=ESP_OK)return false;
    advance(3000);if(!save("startup"))return false;
    return true;
}
int main(int argc, char **argv)
{
    std::setvbuf(stdout,nullptr,_IONBF,0);
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(crash_report);
    SetConsoleOutputCP(CP_UTF8);
    const char *capture_dir=nullptr, *language="zh", *start_page="home";
    bool capture_boot=false;
    for(int i=1;i<argc;++i) {
        if(!std::strcmp(argv[i],"--capture-dir") && i+1<argc) capture_dir=argv[++i];
        else if(!std::strcmp(argv[i],"--capture-boot")) capture_boot=true;
        else if(!std::strcmp(argv[i],"--language") && i+1<argc) language=argv[++i];
        else if(!std::strcmp(argv[i],"--page") && i+1<argc) start_page=argv[++i];
        else { std::fprintf(stderr,"Usage: simulator [--capture-dir existing-directory] [--language zh|en|ja|ko] [--page home|settings|language]\n"); return 2; }
    }
    if(std::strcmp(start_page,"home") && std::strcmp(start_page,"settings") && std::strcmp(start_page,"language")) return 2;
    if(svc_settings_language_set(language)!=ESP_OK) return 2;
    headless=capture_dir!=nullptr;
    std::puts("Initializing LVGL");
    lv_init();
    lv_display_t *display;
    HWND window=nullptr;
    if(headless) {
        std::puts("Creating offscreen display");
        lv_tick_set_cb(simulated_tick);
        display=lv_display_create(466,466);
        static uint32_t pixels[466*32];
        lv_display_set_buffers(display,pixels,nullptr,sizeof(pixels),LV_DISPLAY_RENDER_MODE_PARTIAL);
        lv_display_set_flush_cb(display,flush);
    } else {
        display=lv_windows_create_display(L"Magie · Round 466 × 466 · F12 screenshot",466,466,100,false,true);
        if(!display) return 1;
    }
    if(!display) return 1;
    lv_lock();
    if(!headless) {
        /* 创建窗口后可能立即收到关闭消息；先比较活动列表，不能解引用已删除的 display。 */
        if(!display_alive(display)) { lv_unlock(); return 1; }
        window=lv_windows_get_display_window_handle(display);
        if(!IsWindow(window) || !lv_windows_acquire_pointer_indev(display)) { lv_unlock(); return 1; }
    }
    if(headless) {
        lv_indev_t *script_pointer=lv_indev_create();
        lv_indev_set_type(script_pointer,LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(script_pointer,read_pointer);
        lv_indev_set_display(script_pointer,display);
    }
    std::puts("Initializing production UI");
    ui_init();
    if(!simulator_round_display_init(display)) { lv_unlock(); return 1; }
    lv_unlock();
    std::puts("UI initialized");
    if(headless && capture_boot) {
        for(int frame=0; frame<42; ++frame) {
            advance(100);
            char name[32];
            std::snprintf(name,sizeof(name),"/boot-%02d.bmp",frame);
            if(!capture((std::string(capture_dir)+name).c_str())) return 1;
        }
        return std::strcmp(lv_lib_pm_current(),"home") ? 1 : 0;
    }
    if(headless) return capture_all(capture_dir) ? 0 : 1;
    std::puts("Mouse: touch/swipe. Esc: KEY short; D: double; L: long; F12: screenshot.bmp. No hardware/BLE writes.");
    bool was_down[4]={};
    bool startup_reported=false;
    bool start_page_pending=std::strcmp(start_page,"home")!=0;
    bool start_menu_requested=false;
    const uint32_t startup_tick=lv_tick_get();
    const int keys[]={VK_ESCAPE,'D','L',VK_F12};
    while(IsWindow(window)) {
        lv_lock();
        if(!display_alive(display) || !IsWindow(window)) { lv_unlock(); break; }
        bool focused=GetForegroundWindow()==window;
        for(int i=0;i<4;++i) {
            bool down=focused && (GetAsyncKeyState(keys[i])&0x8000);
            if(down && !was_down[i]) {
                if(i==3) capture("screenshot.bmp");
                else ui_input_key(i==0 ? UI_NOTIFY_KEY_SHORT : i==1 ? UI_NOTIFY_KEY_DOUBLE : UI_NOTIFY_KEY_LONG);
            }
            was_down[i]=down;
        }
        /* Win32 删除 screen 与生产轮询 timer 不能穿插；Windows LVGL 锁可递归。 */
        lv_timer_handler();
        /* 让窗口消息和开机动画正常推进，再设置预览入口；不混用脚本指针与鼠标。 */
        if(start_page_pending && !start_menu_requested && lv_tick_elaps(startup_tick)>2200 &&
           !std::strcmp(lv_lib_pm_current(),"home") && !lv_display_get_screen_loading(display)) {
            /* Home 最后创建的子对象是 Sheet，壁纸位于其下层。 */
            lv_obj_t *home_sheet=lv_obj_get_child(lv_screen_active(),-1);
            lv_lib_sheet_set_position(home_sheet,LV_LIB_SHEET_POS_BOTTOM,false);
            start_menu_requested=true;
        }
        /* Sheet 通过 settle timer 报告展开完成，必须在后续帧再 push。 */
        if(start_page_pending && start_menu_requested && ui_menu_host_active()) {
            if(ui_menu_host_push(&ui_menu_settings_view)!=ESP_OK) { lv_unlock(); return 1; }
            if(!std::strcmp(start_page,"language") && ui_menu_host_push(&ui_menu_language_view)!=ESP_OK) {
                lv_unlock(); return 1;
            }
            start_page_pending=false;
        }
        if(!startup_reported && !start_page_pending && lv_tick_elaps(startup_tick)>4200) {
            RECT rect={}; GetClientRect(window,&rect);
            std::printf("Window ready: visible=%d, client=%ldx%ld, page=%s, settings=%d\n",
                IsWindowVisible(window)!=FALSE,rect.right,rect.bottom,start_page,
                find_label(lv_screen_active(),_(LV_I18N_SETTINGS_VERSION))!=nullptr);
            startup_reported=true;
        }
        lv_unlock();
        Sleep(5);
    }
    return 0;
}
