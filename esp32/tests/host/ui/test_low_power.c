#include <stdio.h>
#include <stdlib.h>
#include "svc_power.h"
#include "bsp_power.h"
#include "app_bridge.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
static esp_err_t hardware_error;
static unsigned transitions, events;
static bool hardware_low;
esp_err_t bsp_power_management_init(void) { return hardware_error; }
static bool sleep_ready, touch_pending;
void bsp_power_sleep_ready_set(bool ready) { sleep_ready=ready; }
void bsp_power_wake(void) { sleep_ready=false; }
bool bsp_power_touch_wake_take(void) {
    bool pending=touch_pending; touch_pending=false; return pending;
}
esp_err_t bsp_power_low_power_set(bool low) {
    ++transitions;
    if (hardware_error == ESP_OK) hardware_low = low;
    return hardware_error;
}
esp_err_t app_event_post(app_event_id_t id, const void *data, size_t size) {
    CHECK(id == APP_EVT_POWER_MODE_CHANGED && data == NULL && size == 0);
    CHECK(svc_power_low_power_get() == hardware_low);
    ++events; return ESP_OK;
}
static bool screen_off;
void bsp_power_screen_off_set(bool off) { screen_off=off; }
int64_t esp_timer_get_time(void) { return 1000; }
int main(void) {
    CHECK(!svc_power_low_power_get());
    svc_power_sleep_ready_set(true); CHECK(!sleep_ready);
    svc_power_screen_off_set(true); CHECK(screen_off);
    svc_power_screen_off_set(false); CHECK(!screen_off);
    touch_pending=true;
    CHECK(svc_power_touch_wake_take() && !svc_power_touch_wake_take());
    hardware_error = ESP_FAIL;
    CHECK(svc_power_management_init() == ESP_FAIL);
    CHECK(svc_power_low_power_set(true) == ESP_ERR_INVALID_STATE);
    CHECK(svc_power_low_power_set(false) == ESP_OK);
    hardware_error = ESP_OK;
    CHECK(svc_power_management_init() == ESP_OK);
    CHECK(svc_power_low_power_set(true) == ESP_OK);
    CHECK(svc_power_low_power_get() && events == 1);
    svc_power_sleep_ready_set(true); CHECK(sleep_ready);
    svc_power_wake(); CHECK(!sleep_ready);
    unsigned before = transitions;
    CHECK(svc_power_low_power_set(true) == ESP_OK && transitions == before);
    hardware_error = ESP_FAIL;
    CHECK(svc_power_low_power_set(false) == ESP_FAIL);
    CHECK(svc_power_low_power_get() && events == 1);
    hardware_error = ESP_OK;
    CHECK(svc_power_low_power_set(false) == ESP_OK);
    CHECK(!svc_power_low_power_get() && events == 2);
    puts("PASS low power transitions, idempotence and failed wake state");
    return 0;
}
