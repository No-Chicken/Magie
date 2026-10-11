#include "fake_ui_events.h"
#include "lv_lib_pm.h"
#include <stdlib.h>
static esp_event_handler_t handler;
static void *handler_arg;
void fake_ui_events_reset(void) {handler=NULL;handler_arg=NULL;}
esp_err_t app_event_handler_register(app_event_id_t id,esp_event_handler_t callback,void *arg) {
    if(id!=ESP_EVENT_ANY_ID || !callback) abort();
    handler=callback;handler_arg=arg;return ESP_OK;
}
void fake_event_post(app_event_id_t id,void *data) {
    if(!handler) abort();
    handler(handler_arg,NULL,id,data);
}
/* 事件回归不用启动动画和 GIF 解码，页面交互另有真实 LVGL 测试。 */
const lv_lib_pm_page_t ui_page_startup={.name="startup"};
const lv_lib_pm_page_t ui_page_gif={.name="gif"};
