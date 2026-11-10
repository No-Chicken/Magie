#include "ui_page_apps.h"
#include "menu/views/ui_menu_views.h"
#include "svc_apps.h"
#include "ui_helpers.h"
#include "ui_apps_permissions.h"
#include "ui_icons.h"
#include "ui_notify.h"
#include "ui_transfer_layout.h"
#include <string.h>

static lv_obj_t *s_root, *s_icon, *s_title, *s_detail, *s_value, *s_bar, *s_action, *s_repair;
static lv_timer_t *s_timer;
static lv_timer_t *s_motion;
static int32_t s_angle;
static bool s_spinning, s_searching;
static uint32_t s_last_activity, s_success_at;
static svc_apps_receive_status_t s_previous;
static bool s_timed_out, s_closing, s_open_failed, s_close_failed;
static bool s_repair_pending;
static void poll(lv_timer_t *timer);
static void rotate_icon(lv_timer_t *timer)
{
    (void)timer;
    if (!s_root) return;
    if (s_searching) {
        s_angle=(s_angle+12)%360;
        lv_obj_align(s_icon,LV_ALIGN_TOP_MID,
            lv_trigo_cos(s_angle)*10/32767,86+lv_trigo_sin(s_angle)*10/32767);
        return;
    }
    if (!s_spinning) return;
    s_angle=(s_angle+50)%3600;
    lv_obj_set_style_transform_rotation(s_icon,s_angle,0);
}

bool ui_page_apps_busy(void) { return s_root != NULL; }
static bool leave(void)
{
    if (!s_root || s_closing) return false;
    s_closing = true;
    if (svc_apps_receive_close() != ESP_OK) {
        s_closing = false;
        s_close_failed = true;
        lv_label_set_text(s_detail, _(LV_I18N_APPS_CLOSE_FAILED));
        return false;
    }
    /* Pairing/transfer may outlast the idle threshold without touch input.
     * Give the returned hall its normal browsing interval. */
    lv_display_trigger_activity(NULL);
    lv_lib_pm_goto("apps");
    return true;
}
static void leave_deferred(void *unused) { (void)unused; leave(); }
static void action(lv_event_t *event)
{
    (void)event;
    if (s_repair_pending) return;
    lv_async_call(leave_deferred, NULL);
}

static bool repair_available(void)
{
    svc_apps_receive_status_t status;
    svc_apps_connection_t connection;
    return !s_open_failed && !s_timed_out &&
        svc_apps_receive_status_get(&status)==ESP_OK &&
        svc_apps_connection_get(&connection)==ESP_OK && status.listening &&
        status.state!=SVC_APPS_RECEIVE_DATA && status.state!=SVC_APPS_RECEIVE_VERIFYING &&
        status.state!=SVC_APPS_RECEIVE_SUCCESS;
}
static void repair_deferred(void *unused)
{
    (void)unused;s_repair_pending=false;
    if(!s_root || !repair_available()) return;
    if(svc_apps_receive_close_idle()!=ESP_OK) {s_close_failed=true;poll(NULL);return;}
    lv_lib_pm_goto("pairing");
}
static void repair_action(lv_event_t *event)
{
    (void)event;
    if(!s_repair_pending && repair_available())
        s_repair_pending=lv_async_call(repair_deferred,NULL)==LV_RESULT_OK;
}
static void poll(lv_timer_t *timer)
{
    (void)timer;
    if (!s_root || s_closing) return;
    svc_apps_receive_status_t status;
    svc_apps_connection_t connection;
    if (svc_apps_receive_status_get(&status) != ESP_OK || svc_apps_connection_get(&connection) != ESP_OK) return;
    uint32_t now = lv_tick_get();
    if (status.state != s_previous.state || status.received != s_previous.received)
        s_last_activity = now;
    s_previous = status;
    bool success = !s_open_failed && status.state == SVC_APPS_RECEIVE_SUCCESS;
    bool receiving = !s_open_failed && (status.state == SVC_APPS_RECEIVE_DATA || status.state == SVC_APPS_RECEIVE_VERIFYING);
    bool can_repair=repair_available();
    bool failed = s_open_failed || s_timed_out || status.state == SVC_APPS_RECEIVE_FAILED || status.state == SVC_APPS_RECEIVE_INTERRUPTED;
    /* No DATA arrives while USB START erases its staging extent. Allow the
     * bounded preparation RPC to finish; keep the original data-stall budget. */
    uint32_t idle_limit=status.transport==SVC_TRANSFER_USB && status.state==SVC_APPS_RECEIVE_DATA && !status.received?120000u:45000u;
    if (receiving && !failed && (uint32_t)(now - s_last_activity) >= idle_limit) {
        s_timed_out = true;
        if (svc_apps_receive_close() != ESP_OK) {
            s_close_failed = true;
            lv_label_set_text(s_detail, _(LV_I18N_APPS_CLOSE_FAILED));
            return;
        }
        failed = true;
    }
    bool pairing=connection.passkey_visible && !failed && !success && !receiving;
    bool searching=!success && !failed && !receiving && !pairing && !connection.authenticated;
    bool spinning=receiving;
    if (searching!=s_searching || spinning!=s_spinning) {
        s_angle=0;
        lv_obj_set_style_transform_rotation(s_icon,0,0);
        lv_obj_align(s_icon,LV_ALIGN_TOP_MID,0,86);
    }
    s_searching=searching; s_spinning=spinning;
    const char *icon=success ? UI_ICON_SUCCESS : failed ? UI_ICON_FAILURE : receiving ? UI_ICON_APP_INSTALL : UI_ICON_SEARCH;
    lv_label_set_text(s_icon,icon);
    lv_obj_set_style_text_color(s_icon,lv_color_hex(success ? 0x00a870 : failed ? 0xcd4746 : receiving ? 0x389bff : 0xffffff),0);
    ui_transfer_pairing_layout(s_title,s_value,s_detail,pairing);
    lv_i18n_key_t title = LV_I18N_WAIT_APPS, detail = connection.authenticated?LV_I18N_RECEIVE_CONNECTED:connection.bonded?LV_I18N_RECEIVE_BOUND:LV_I18N_RECEIVE_UNBOUND;
    if (success) { title=LV_I18N_APPS_INSTALLED; detail=LV_I18N_APPS_RETURN_HINT; }
    else if (s_open_failed) { title=LV_I18N_APPS_UNAVAILABLE; detail=LV_I18N_APPS_RETRY_HINT; }
    else if (s_timed_out) { title=LV_I18N_APPS_TIMEOUT; detail=LV_I18N_APPS_RETRY_HINT; }
    else if (status.state == SVC_APPS_RECEIVE_INTERRUPTED) { title=LV_I18N_APPS_INTERRUPTED; detail=LV_I18N_APPS_RETRY_HINT; }
    else if (failed) {
        title=LV_I18N_APPS_INSTALL_FAILED;
        switch(status.error) {
        case TINYRT_NO_SPACE: detail=LV_I18N_APPS_STORAGE_FULL; break;
        case TINYRT_ERR_API_LEVEL: detail=LV_I18N_APPS_UPDATE_FIRMWARE; break;
        case TINYRT_ERR_AOT_TARGET:
        case TINYRT_ERR_AOT_MISSING: detail=LV_I18N_APPS_WRONG_TARGET; break;
        case TINYRT_ERR_AOT_COMPAT: detail=LV_I18N_APPS_REBUILD; break;
        default: detail=LV_I18N_APPS_RETRY_HINT; break;
        }
    } else if (status.state == SVC_APPS_RECEIVE_VERIFYING) { title=LV_I18N_APPS_VERIFYING; detail=LV_I18N_APPS_KEEP_OPEN; }
    else if (receiving) { title=LV_I18N_APPS_RECEIVING; detail=LV_I18N_APPS_KEEP_OPEN; }
    else if (connection.passkey_visible) { title=LV_I18N_APPS_PAIR_CODE; detail=LV_I18N_APPS_CODE_HINT; }

    lv_label_set_text(s_title, _(title));
    lv_label_set_text(s_detail, _(detail));
    if ((receiving || success) && !failed) ui_apps_permissions(s_detail,status.permissions_known,status.permissions);
    if (s_close_failed) lv_label_set_text(s_detail, _(LV_I18N_APPS_CLOSE_FAILED));
    if (can_repair && !pairing) lv_obj_remove_flag(s_repair,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_repair,LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *repair_label=lv_obj_get_child(s_repair,0);
    lv_obj_set_user_data(repair_label,NULL);
    lv_label_set_text(repair_label,_(connection.bonded ? LV_I18N_PAIR_AGAIN : LV_I18N_PAIR_TITLE));
    lv_obj_t *label=lv_obj_get_child(s_action,0);
    lv_obj_set_user_data(label,NULL);
    lv_label_set_text(label, _(success || failed ? LV_I18N_APPS_BACK_HALL : LV_I18N_TRANSFER_CANCEL));
    lv_obj_set_style_bg_color(s_action, lv_color_hex(success ? 0x389bff : 0x70362c), 0);
    bool progress = !s_open_failed && !failed && (receiving || success);
    if (progress) {
        lv_obj_align(s_title,LV_ALIGN_TOP_MID,0,186);
        lv_obj_align(s_bar,LV_ALIGN_TOP_MID,0,233);
        lv_obj_align(s_value,LV_ALIGN_TOP_MID,0,252);
        lv_obj_remove_flag(s_bar,LV_OBJ_FLAG_HIDDEN);
        unsigned percent=status.total ? (unsigned)((uint64_t)status.received*100/status.total) : 0;
        if (percent > 100) percent=100;
        lv_bar_set_value(s_bar,success?100:percent,LV_ANIM_OFF);
        lv_label_set_text_fmt(s_value,"%u%%",success?100:percent);
    } else {
        lv_obj_add_flag(s_bar,LV_OBJ_FLAG_HIDDEN);
        if (connection.passkey_visible && !failed)
            lv_label_set_text_fmt(s_value,"%06lu",(unsigned long)connection.passkey);
        else lv_label_set_text(s_value,"");
    }
    lv_obj_align(s_detail,LV_ALIGN_TOP_MID,0,pairing ? 306 : can_repair ? 282 : (receiving || success) ? 286 : 322);
    bool two_buttons = can_repair && !pairing;
    lv_obj_set_size(s_action,140,56);
    lv_obj_align(s_action,LV_ALIGN_BOTTOM_MID,two_buttons ? -78 : 0,-64);
    lv_obj_set_size(s_repair,140,56);
    lv_obj_align(s_repair,LV_ALIGN_BOTTOM_MID,78,-64);
    if (success) {
        ui_menu_apps_focus(status.app.app_id);
        if (!s_success_at) s_success_at=now;
        /* FINISH 回复丢失时，客户端需要断连后重查。尚未查询结果则保留
         * 最多两分钟的恢复窗口；匹配身份已查询才允许正常自动返回。 */
        uint32_t elapsed=(uint32_t)(now-s_success_at);
        bool confirmed=status.transport==SVC_TRANSFER_USB?status.acknowledged:status.queried;
        if ((status.transport==SVC_TRANSFER_USB || !connection.connected) && elapsed>=2500 && (confirmed || elapsed>=120000)) leave();
    }
}
static void build(lv_obj_t *screen)
{
    ui_style_screen(screen); s_root=screen;
    s_timed_out=s_closing=s_open_failed=s_close_failed=false; s_success_at=0;
    s_repair_pending=false;
    memset(&s_previous,0,sizeof(s_previous)); s_last_activity=lv_tick_get();
    ui_transfer_widgets_t w=ui_transfer_layout_create(screen,action);
    lv_obj_set_width(w.detail,360);
    s_icon=w.icon;s_title=w.state;s_value=w.value;s_bar=w.bar;s_detail=w.detail;s_action=w.action;

    s_angle=0;s_spinning=s_searching=false;
    lv_obj_set_style_transform_pivot_x(s_icon,LV_PCT(50),0);
    lv_obj_set_style_transform_pivot_y(s_icon,LV_PCT(50),0);
    lv_obj_set_style_bg_color(s_bar,lv_color_hex(0x33373d),LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_bar,lv_color_hex(0x389bff),LV_PART_INDICATOR);
    lv_obj_set_style_text_color(s_detail,lv_color_hex(0xaab0b5),0);
    s_repair=ui_button(screen,LV_I18N_APPS_REPAIR,repair_action,NULL);
    lv_obj_set_style_bg_color(s_repair,lv_color_hex(0x389bff),0);
    s_open_failed=svc_apps_receive_open()!=ESP_OK;
    s_timer=lv_timer_create(poll,150,NULL);
    s_motion=lv_timer_create(rotate_icon,40,NULL);
    if (!s_timer || !s_motion) { svc_apps_receive_close(); s_open_failed=true; }
    poll(NULL);
}
static void destroy(void)
{
    lv_async_call_cancel(leave_deferred,NULL);
    lv_async_call_cancel(repair_deferred,NULL);
    if (s_timer) lv_timer_delete(s_timer);
    if (s_motion) lv_timer_delete(s_motion);
    s_timer=s_motion=NULL;s_spinning=s_searching=false;s_angle=0;
    s_root=s_icon=s_title=s_detail=s_value=s_bar=s_action=s_repair=NULL;
    /* 正常退出已关闭；异常全局导航也不能留下接收窗口。 */
    svc_apps_receive_close();
}
static void notify(int id,const void *data)
{
    (void)data;
    if (!s_root) return;
    if (id==UI_NOTIFY_KEY_SHORT) action(NULL);
    else if (id==UI_NOTIFY_LANG_CHANGED) {
        ui_retranslate(s_root);
        ui_apply_font(s_title,UI_FONT_ROLE_BODY);ui_apply_font(s_value,UI_FONT_ROLE_TITLE);
        ui_apply_font(s_detail,UI_FONT_ROLE_CAPTION);poll(NULL);
    }
}
const lv_lib_pm_page_t ui_page_app_install={.name="app_install",.build=build,.destroy=destroy,.on_notify=notify};
