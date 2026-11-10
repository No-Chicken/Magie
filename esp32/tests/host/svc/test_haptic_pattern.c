#include "bsp_haptic.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include <assert.h>

static int64_t now;
static uint64_t delay;
static uint32_t duty;
static int fail_start;
static void (*fire)(void *);
esp_err_t ledc_set_duty(int mode,int channel,uint32_t value) {
    (void)mode;(void)channel;duty=value;return ESP_OK;
}
esp_err_t ledc_update_duty(int mode,int channel) {(void)mode;(void)channel;return ESP_OK;}
esp_err_t ledc_timer_config(const ledc_timer_config_t *config) {(void)config;return ESP_OK;}
esp_err_t ledc_channel_config(const ledc_channel_config_t *config) {(void)config;return ESP_OK;}
int64_t esp_timer_get_time(void) {return now;}
esp_err_t esp_timer_create(const esp_timer_create_args_t *args,esp_timer_handle_t *out) {
    fire=args->callback;*out=&duty;return ESP_OK;
}
esp_err_t esp_timer_start_once(esp_timer_handle_t timer,uint64_t us) {
    assert(timer);delay=us;return fail_start?ESP_FAIL:ESP_OK;
}
esp_err_t esp_timer_stop(esp_timer_handle_t timer) {assert(timer);delay=0;return ESP_OK;}
int main(void) {
    uint16_t pattern[]={50,30,80};
    assert(bsp_haptic_init()==ESP_OK);
    assert(bsp_haptic_pattern(pattern,3)==ESP_OK && duty>0 && delay==50000);
    pattern[1]=900;
    now=50000;fire(0);assert(!duty && delay==30000);
    now=80000;fire(0);assert(duty>0 && delay==80000);
    assert(bsp_haptic_stop()==ESP_OK && !duty && !delay);
    now=160000;fire(0);assert(!duty && !delay);
    assert(bsp_haptic_pattern(pattern,3)==ESP_OK);
    assert(bsp_haptic_pulse(25,100)==ESP_OK);
    now+=50000;fire(0);assert(duty==255 && delay==100000);
    now+=50000;fire(0);assert(!duty && !delay);
    assert(bsp_haptic_pattern(pattern,3)==ESP_OK);
    fail_start=1;now+=50000;fire(0);assert(!duty && !delay);
    assert(bsp_haptic_pattern(pattern,33)==ESP_ERR_INVALID_ARG);
    return 0;
}
