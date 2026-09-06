#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "pages/menu/views/ui_menu_apps.h"
#include "ui_notify.h"
#include "app_bridge.h"
static app_ui_command_t commands[64];
static unsigned count;
static int post_result=ESP_OK;
int app_ui_command_post(const app_ui_command_t *c) { commands[count++ % 64] = *c; return post_result; }
static lv_obj_t *find_label(lv_obj_t *p, const char *text) {
 if(lv_obj_check_type(p,&lv_label_class) && strstr(lv_label_get_text(p),text)) return p;
 for(uint32_t i=0;i<lv_obj_get_child_count(p);i++) {
  lv_obj_t *found=find_label(lv_obj_get_child(p,i),text); if(found) return found;
 }
 return NULL;
}
static lv_obj_t *find_button(lv_obj_t *p,const char *text) {
 lv_obj_t *l=find_label(p,text); assert(l);
 lv_obj_t *b=lv_obj_get_parent(l); assert(lv_obj_check_type(b,&lv_button_class)); return b;
}
static void collect_rollers(lv_obj_t *p,lv_obj_t **r,unsigned *n) {
 if(lv_obj_check_type(p,&lv_roller_class)) { assert(*n<4); r[(*n)++]=p; }
 for(uint32_t i=0;i<lv_obj_get_child_count(p);i++) collect_rollers(lv_obj_get_child(p,i),r,n);
}
static void custom_time(lv_obj_t *p,app_ui_msg_t *pm,unsigned seconds) {
 lv_obj_send_event(find_button(p,"Settings"),LV_EVENT_CLICKED,NULL);
 ui_menu_apps_state(pm); /* Already displayed, paused state is not the reply. */
 assert(lv_obj_has_state(find_button(p,"Save"),LV_STATE_DISABLED));
 pm->sequence++;
 app_ui_msg_t pending=*pm; pending.payload.pomodoro.running=1;
 pending.payload.pomodoro.phase=0; ui_menu_apps_state(&pending);
 assert(lv_obj_has_state(find_button(p,"Save"),LV_STATE_DISABLED));
 pm->sequence++; pm->payload.pomodoro.running=0;
 ui_menu_apps_state(pm);
 lv_obj_t *r[4]; unsigned n=0; collect_rollers(p,r,&n); assert(n==4);
 unsigned digits[]={seconds/600,seconds/60%10,seconds%60/10,seconds%10};
 for(unsigned j=0;j<4;j++) lv_roller_set_selected(r[j],0,LV_ANIM_OFF);
 lv_obj_send_event(r[3],LV_EVENT_VALUE_CHANGED,NULL);
 assert(lv_obj_has_state(find_button(p,"Save"),LV_STATE_DISABLED));
 for(unsigned j=0;j<4;j++) lv_roller_set_selected(r[j],digits[j],LV_ANIM_OFF);
 lv_obj_send_event(r[3],LV_EVENT_VALUE_CHANGED,NULL);
 lv_obj_t *save=find_button(p,"Save"); assert(!lv_obj_has_state(save,LV_STATE_DISABLED));
 post_result=ESP_FAIL; lv_obj_send_event(save,LV_EVENT_CLICKED,NULL);
 assert(find_label(p,"Save")); post_result=ESP_OK;
 unsigned before=count; lv_obj_send_event(save,LV_EVENT_CLICKED,NULL);
 bool found=false;
 for(unsigned j=before;j<count;j++) if(commands[j%64].type==APP_UI_CMD_POMODORO_SET_DURATION) {
  assert(commands[j%64].payload.pomodoro_duration.seconds==seconds);
  assert(commands[j%64].payload.pomodoro_duration.phase==pm->payload.pomodoro.phase); found=true;
 }
 assert(found); ui_menu_apps_state(pm);
}
void test_menu_apps(void (*capture)(const char *)) {
 lv_obj_t *p=lv_obj_create(lv_screen_active());
 lv_obj_remove_style_all(p);lv_obj_set_size(p,466,466);ui_style_screen(p);
 assert(ui_menu_host_create(p,NULL)==ESP_OK); ui_menu_host_set_active(true);
 const ui_menu_view_t *views[]={&ui_menu_weather_view,&ui_menu_pomodoro_view,&ui_menu_codex_usage_view};
 app_id_t ids[]={APP_ID_WEATHER,APP_ID_POMODORO,APP_ID_CODEX_USAGE};
 for(unsigned i=0;i<3;i++) {
  lv_i18n_init(LV_I18N_LANG_EN);
  count=0; assert(ui_menu_host_push(views[i])==ESP_OK);
  assert(commands[0].type==APP_UI_CMD_OPEN_APP && commands[0].app_id==ids[i]);
  assert(commands[1].type==APP_UI_CMD_REQUEST_STATE);
  app_ui_msg_t m=APP_UI_MSG_INITIALIZER(APP_ID_WEATHER,APP_UI_STATE_WEATHER);
  strcpy(m.payload.weather.name,"Sunny"); m.payload.weather.temperature_c=23;
  ui_menu_apps_state(&m);
  lv_obj_t *child=lv_obj_get_child(lv_obj_get_child(p,0),1);
  lv_obj_t *text=lv_obj_get_child(child,1);
  if(i==0) {
   assert(strstr(lv_label_get_text(text),"23 C"));
   m.payload.weather.status=APP_UI_WEATHER_STATUS_ERROR; ui_menu_apps_state(&m);
   assert(find_label(p,"Unavailable"));
   m.payload.weather.status=APP_UI_WEATHER_STATUS_READY; ui_menu_apps_state(&m);
  }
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
   pm.payload.pomodoro.duration_seconds=1500;
   post_result=ESP_FAIL;
   lv_obj_send_event(find_button(p,"Settings"),LV_EVENT_CLICKED,NULL);
   assert(find_label(p,"Start") && !find_label(p,"Save"));
   post_result=ESP_OK;
   custom_time(p,&pm,1); custom_time(p,&pm,5999);
   pm.payload.pomodoro.phase=2; pm.sequence=UINT32_MAX-1; ui_menu_apps_state(&pm);
   assert(find_label(p,"Long break")); custom_time(p,&pm,90);
   lv_obj_send_event(find_button(p,"Settings"),LV_EVENT_CLICKED,NULL);
   pm.sequence++;
   ui_menu_apps_state(&pm);
   const char *editor_paths[]={"build/ui_tests/pomodoro_duration_en.bmp","build/ui_tests/pomodoro_duration_zh.bmp","build/ui_tests/pomodoro_duration_ja.bmp"};
   for(unsigned lang=0;lang<3;lang++) {
    lv_i18n_init((lv_i18n_lang_t)lang); ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED,NULL);
    lv_obj_update_layout(p); capture(editor_paths[lang]);
    lv_obj_t *rollers[4]; unsigned n=0; collect_rollers(p,rollers,&n); assert(n==4);
    lv_area_t save_area; lv_obj_get_coords(find_button(p,lv_i18n_get(LV_I18N_APPS_SAVE)),&save_area);
    for(unsigned digit=0;digit<n;digit++) {
     lv_area_t roller_area; lv_obj_get_coords(rollers[digit],&roller_area);
     assert(roller_area.y2 < save_area.y1);
    }
   }
   assert(ui_menu_host_back()); ui_menu_apps_state(&pm);
   lv_i18n_init(LV_I18N_LANG_EN); ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED,NULL);
   unsigned before=count; ui_menu_host_set_active(false);
   lv_obj_send_event(find_button(p,"Start"),LV_EVENT_CLICKED,NULL);
   assert(count==before); ui_menu_host_set_active(true);
   child=lv_obj_get_child(lv_obj_get_child(p,0),1); text=lv_obj_get_child(child,1);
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
   cm.payload.codex_usage.has_today=0; cm.payload.codex_usage.status=1;
   ui_menu_apps_state(&cm);
   assert(find_label(p,"No data")); assert(find_label(p,"Partial"));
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
