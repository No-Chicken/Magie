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
int64_t esp_timer_get_time(void) { return 1000; }
int main(void) {
    CHECK(!svc_power_low_power_get());
    hardware_error = ESP_FAIL;
    CHECK(svc_power_management_init() == ESP_FAIL);
    CHECK(svc_power_low_power_set(true) == ESP_ERR_INVALID_STATE);
    CHECK(svc_power_low_power_set(false) == ESP_OK);
    hardware_error = ESP_OK;
    CHECK(svc_power_management_init() == ESP_OK);
    CHECK(svc_power_low_power_set(true) == ESP_OK);
    CHECK(svc_power_low_power_get() && events == 1);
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
