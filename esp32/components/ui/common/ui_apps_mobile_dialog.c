#include "ui_apps_mobile_dialog.h"
#include "ui_helpers.h"
#include "ui_modal.h"
#include "ui_language.h"
#include "ui_app_title.h"
#include "lv_lib_pm.h"
#include "svc_apps.h"
#include <stdint.h>
#include <string.h>

static lv_obj_t *s_panel, *s_heading, *s_title, *s_hint, *s_cancel, *s_allow;
static uint32_t s_token, s_seen_token;
static svc_apps_mobile_kind_t s_kind;
static lv_i18n_lang_t s_title_language;
static bool s_responding, s_terminal_failed;

static void close_dialog(void)
{
    if(s_panel)lv_obj_delete_async(s_panel);
    s_panel=s_heading=s_title=s_hint=s_cancel=s_allow=NULL;
    s_token=0;s_responding=s_terminal_failed=false;
}
static void render(void)
{
    if(!s_panel)return;
    bool deleting=s_kind==SVC_APPS_MOBILE_DELETE;
    ui_i18n_tag(s_heading,deleting?LV_I18N_APPS_REMOTE_DELETE:LV_I18N_APPS_REMOTE_INSTALL,
        UI_FONT_ROLE_MENU_ITEM);
    ui_i18n_tag(s_hint,s_terminal_failed ?
        (s_kind==SVC_APPS_MOBILE_DELETE?LV_I18N_APPS_DELETE_FAILED:LV_I18N_APPS_INSTALL_FAILED) :
        s_responding ? (s_kind==SVC_APPS_MOBILE_DELETE?LV_I18N_APPS_DELETING:LV_I18N_APPS_VERIFYING) :
        s_kind==SVC_APPS_MOBILE_DELETE?LV_I18N_APPS_DELETE_DATA:LV_I18N_APPS_REMOTE_INSTALL_HINT,UI_FONT_ROLE_CAPTION);
    ui_font_role_t button_role=UI_FONT_ROLE_BODY;
    ui_i18n_tag(lv_obj_get_child(s_cancel,0),LV_I18N_TRANSFER_CANCEL,button_role);
    ui_i18n_tag(lv_obj_get_child(s_allow,0),deleting?LV_I18N_ASSET_DELETE:LV_I18N_MENU_CONFIRM,button_role);
    ui_retranslate(s_panel);
    if(s_responding)lv_obj_add_state(s_cancel,LV_STATE_DISABLED);
    else lv_obj_remove_state(s_cancel,LV_STATE_DISABLED);
    if(s_responding||s_terminal_failed)lv_obj_add_state(s_allow,LV_STATE_DISABLED);
    else lv_obj_remove_state(s_allow,LV_STATE_DISABLED);
    lv_obj_set_style_opa(s_cancel,s_responding?LV_OPA_40:LV_OPA_COVER,0);
    lv_obj_set_style_opa(s_allow,(s_responding||s_terminal_failed)?LV_OPA_40:LV_OPA_COVER,0);
}
static bool waiting_token(uint32_t token)
{
    svc_apps_mobile_request_t state;
    return token && svc_apps_mobile_request_get(&state)==ESP_OK && state.token==token &&
        state.state==SVC_APPS_MOBILE_WAITING;
}
void ui_apps_mobile_dialog_back(void)
{
    if(!s_panel || s_responding)return;
    if(waiting_token(s_token) && svc_apps_mobile_respond(s_token,false)!=ESP_OK)return;
    close_dialog();
}
static void cancelled(lv_event_t *event)
{
    if((uint32_t)(uintptr_t)lv_event_get_user_data(event)==s_token)ui_apps_mobile_dialog_back();
}
static void allowed(lv_event_t *event)
{
    uint32_t token=(uint32_t)(uintptr_t)lv_event_get_user_data(event);
    if(token!=s_token || s_responding || s_terminal_failed)return;
    /* UI captures one immutable request token; it never approves its successor. */
    if(!waiting_token(token)){close_dialog();return;}
    if(svc_apps_mobile_respond(token,true)!=ESP_OK){s_terminal_failed=true;render();return;}
    s_responding=true;render();
}
static void display_title(const svc_apps_mobile_request_t *state)
{
    const char *title = ui_language_app_title(state->title, state->localized_titles);
    /* A first install only has the sender's app ID until the package arrives. */
    bool known = state->kind == SVC_APPS_MOBILE_DELETE || title != state->title ||
                 strcmp(state->title, state->app.app_id) != 0;
    ui_app_title_set(s_title, known ? &state->app : NULL, title, state->title, NULL, UI_FONT_ROLE_MENU_ITEM);
    s_title_language = lv_i18n_get_lang();
}

static void show(const svc_apps_mobile_request_t *state)
{
    s_token=state->token;s_seen_token=s_token;s_kind=state->kind;s_responding=s_terminal_failed=false;
    bool deleting=s_kind==SVC_APPS_MOBILE_DELETE;
    ui_modal_t widgets=ui_modal_settings_confirm_create(lv_layer_top(),
        deleting?LV_I18N_APPS_REMOTE_DELETE:LV_I18N_APPS_REMOTE_INSTALL,
        state->title,deleting?LV_I18N_APPS_DELETE_DATA:LV_I18N_APPS_REMOTE_INSTALL_HINT,
        deleting?LV_I18N_ASSET_DELETE:LV_I18N_MENU_CONFIRM,
        allowed,cancelled,(void *)(uintptr_t)s_token);
    if(!deleting)lv_obj_set_style_bg_color(widgets.primary,lv_color_hex(UI_MODAL_PRIMARY_COLOR),0);
    s_panel=widgets.root;s_heading=widgets.title;s_title=widgets.name;s_hint=widgets.detail;
    s_cancel=widgets.cancel;s_allow=widgets.primary;
    display_title(state);
    lv_display_trigger_activity(NULL);render();lv_obj_update_layout(s_panel);
}
bool ui_apps_mobile_dialog_active(void){return s_panel!=NULL;}
void ui_apps_mobile_dialog_poll(void)
{
    svc_apps_mobile_request_t state;
    if(svc_apps_mobile_request_get(&state)!=ESP_OK)return;
    if(s_panel){
        if(state.token!=s_token || state.state==SVC_APPS_MOBILE_NONE ||
           state.state==SVC_APPS_MOBILE_CANCELLED || state.state==SVC_APPS_MOBILE_TIMED_OUT){close_dialog();}
        else if(state.state==SVC_APPS_MOBILE_DONE && !s_terminal_failed){
            if(state.result==TINYRT_OK){
                bool install=s_kind==SVC_APPS_MOBILE_INSTALL && s_responding;
                close_dialog();
                const char *current=lv_lib_pm_current();
                if(install && (!current || strcmp(current,"app_install")))
                    (void)lv_lib_pm_push("app_install");
            }else{s_responding=false;s_terminal_failed=true;render();}
        }else {
            if (lv_i18n_get_lang() != s_title_language) display_title(&state);
            render();
        }
    }
    const char *page=lv_lib_pm_current();
    if(!s_panel && state.state==SVC_APPS_MOBILE_WAITING && state.token && state.token!=s_seen_token &&
       page && strcmp(page,"startup") && strcmp(page,"shutdown") && !lv_display_get_screen_loading(NULL)) show(&state);
}
