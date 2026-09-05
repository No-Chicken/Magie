#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "pages/menu/views/ui_menu_apps.h"
#include "ui_notify.h"
#include "app_bridge.h"
static app_ui_command_t commands[64];
static unsigned count;
int app_ui_command_post(const app_ui_command_t *c) { commands[count++ % 64] = *c; return ESP_OK; }
void test_menu_apps(void (*capture)(const char *)) {
 lv_obj_t *p=lv_obj_create(lv_screen_active());
 lv_obj_remove_style_all(p);lv_obj_set_size(p,466,466);ui_style_screen(p);
 assert(ui_menu_host_create(p,NULL)==ESP_OK); ui_menu_host_set_active(true);
 const ui_menu_view_t *views[]={&ui_menu_weather_view,&ui_menu_pomodoro_view,&ui_menu_codex_usage_view};
 app_id_t ids[]={APP_ID_WEATHER,APP_ID_POMODORO,APP_ID_CODEX_USAGE};
 for(unsigned i=0;i<3;i++) {
  count=0; assert(ui_menu_host_push(views[i])==ESP_OK);
  assert(commands[0].type==APP_UI_CMD_OPEN_APP && commands[0].app_id==ids[i]);
  assert(commands[1].type==APP_UI_CMD_REQUEST_STATE);
  app_ui_msg_t m=APP_UI_MSG_INITIALIZER(APP_ID_WEATHER,APP_UI_STATE_WEATHER);
  strcpy(m.payload.weather.name,"Sunny"); m.payload.weather.temperature_c=23;
  ui_menu_apps_state(&m);
  lv_obj_t *child=lv_obj_get_child(lv_obj_get_child(p,0),1);
  lv_obj_t *text=lv_obj_get_child(child,1);
  if(i==0) assert(strstr(lv_label_get_text(text),"23 C"));
  else assert(!strstr(lv_label_get_text(text),"23 C"));
  if(i==1) {
   app_ui_msg_t pm=APP_UI_MSG_INITIALIZER(APP_ID_POMODORO,APP_UI_STATE_POMODORO);
   pm.payload.pomodoro.remaining_seconds=125; ui_menu_apps_state(&pm);
   assert(strstr(lv_label_get_text(text),"2:05"));
   lv_obj_send_event(lv_obj_get_child(child,2),LV_EVENT_CLICKED,NULL);
   assert(commands[count-1].type==APP_UI_CMD_POMODORO_START);
   lv_obj_send_event(lv_obj_get_child(child,3),LV_EVENT_CLICKED,NULL);
   assert(commands[count-1].type==APP_UI_CMD_POMODORO_PAUSE);
   lv_obj_send_event(lv_obj_get_child(child,4),LV_EVENT_CLICKED,NULL);
   assert(commands[count-1].type==APP_UI_CMD_POMODORO_RESET);
   lv_obj_send_event(lv_obj_get_child(child,6),LV_EVENT_CLICKED,NULL);
   assert(commands[count-1].type==APP_UI_CMD_POMODORO_SET_DURATION);
   assert(commands[count-1].payload.pomodoro_duration.seconds==1500);
  }
  if(i==2) {
   app_ui_msg_t cm=APP_UI_MSG_INITIALIZER(APP_ID_CODEX_USAGE,APP_UI_STATE_CODEX_USAGE);
   cm.payload.codex_usage.session_percent=42; ui_menu_apps_state(&cm);
   assert(strstr(lv_label_get_text(text),"42%"));
   lv_obj_send_event(lv_obj_get_child(child,3),LV_EVENT_CLICKED,NULL);
   assert(commands[count-1].type==APP_UI_CMD_CODEX_USAGE_REFRESH);
   lv_obj_send_event(lv_obj_get_child(child,4),LV_EVENT_CLICKED,NULL);
   assert(commands[count-1].type==APP_UI_CMD_CODEX_USAGE_NEXT_PAGE);
   cm.payload.codex_usage.page=1; cm.payload.codex_usage.has_today=1;
   strcpy(cm.payload.codex_usage.token_text,"123K");ui_menu_apps_state(&cm);
   assert(strstr(lv_label_get_text(text),"123K"));
  }
  lv_i18n_init(LV_I18N_LANG_JA);
  ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED,NULL);
  assert(!strstr(lv_label_get_text(text),"Loading"));
  lv_obj_update_layout(p);
  const char *paths[]={"build/ui_tests/menu_weather.bmp","build/ui_tests/menu_pomodoro.bmp","build/ui_tests/menu_codex_usage.bmp"};
  capture(paths[i]);
  assert(ui_menu_host_back());
  assert(commands[count-1].type==APP_UI_CMD_CLOSE_APP);
  ui_menu_apps_state(&m); /* queued state after destroy must be harmless */
  assert(ui_menu_host_push(views[i])==ESP_OK); assert(ui_menu_host_back());
 }
 ui_menu_host_destroy(); lv_obj_delete(p);
 puts("PASS three Menu app views: commands, typed state isolation, language, KEY back and reconstruction");
}
