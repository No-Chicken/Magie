#include "bsp_haptic.h"
#include "boards/board_select.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include <sys/lock.h>
#include <string.h>
#if BOARD_HAS_HAPTIC
static _lock_t s_lock;
static esp_timer_handle_t s_timer;
static int64_t s_deadline;
static uint16_t s_steps[32];
static uint32_t s_next,s_count;
static esp_err_t duty_set(uint32_t duty)
{
    /* All duty updates are serialized by s_lock; no fade service is needed. */
    esp_err_t err = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    return err == ESP_OK ? ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0) : err;
}
static esp_err_t stop_locked(void)
{
    (void)esp_timer_stop(s_timer);
    s_count=0;
    s_deadline=0;
    return duty_set(0);
}

static esp_err_t start_step(uint8_t strength,uint32_t ms)
{
    uint64_t delay=(uint64_t)ms*1000;
    s_deadline=esp_timer_get_time()+(int64_t)delay;
    esp_err_t err=esp_timer_start_once(s_timer,delay);
    if (err==ESP_OK) err=duty_set((uint32_t)strength*1023/100);
    if (err!=ESP_OK) (void)stop_locked();
    return err;
}
static void pulse_done(void *arg)
{
    (void)arg;
    _lock_acquire(&s_lock);
    /* 已排队的旧回调不能提前关闭替换后的脉冲。 */
    if (s_deadline && esp_timer_get_time() >= s_deadline) {
        if (s_next<s_count) {
            uint32_t step=s_next++;
            (void)start_step((step&1u)?0:60,s_steps[step]);
        } else {
            (void)stop_locked();
        }
    }
    _lock_release(&s_lock);
}
#endif
esp_err_t bsp_haptic_init(void)
{
#if BOARD_HAS_HAPTIC
    _lock_acquire(&s_lock);
    esp_err_t err = ESP_OK;
    if (s_timer) goto done;
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE, .timer_num = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_10_BIT, .freq_hz = 20000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    err = ledc_timer_config(&timer);
    if (err != ESP_OK) goto done;
    const ledc_channel_config_t channel = {
        .gpio_num = BOARD_HAPTIC_GPIO, .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0, .duty = 0,
    };
    err = ledc_channel_config(&channel);
    if (err != ESP_OK) goto done;
    const esp_timer_create_args_t args = {.callback = pulse_done, .name = "haptic_stop"};
    err = esp_timer_create(&args, &s_timer);
done:
    _lock_release(&s_lock);
    return err;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
esp_err_t bsp_haptic_pulse(uint8_t strength, uint32_t duration_ms)
{
    if (!strength || strength > 100 || !duration_ms || duration_ms > 2000)
        return ESP_ERR_INVALID_ARG;
#if BOARD_HAS_HAPTIC
    _lock_acquire(&s_lock);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!s_timer) goto done;
    (void)esp_timer_stop(s_timer);
    s_count=0;
    err=start_step(strength,duration_ms);
done:
    _lock_release(&s_lock);
    return err;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
esp_err_t bsp_haptic_pattern(const uint16_t *steps,uint32_t n)
{
    if (!steps || !n || n>32) return ESP_ERR_INVALID_ARG;
    uint16_t copy[32];
    memcpy(copy,steps,n*sizeof(copy[0]));
    uint32_t total=0;
    for (uint32_t i=0;i<n;++i) {
        if (!copy[i] || copy[i]>2000) return ESP_ERR_INVALID_ARG;
        total+=copy[i];
    }
    if (total>10000) return ESP_ERR_INVALID_ARG;
#if BOARD_HAS_HAPTIC
    _lock_acquire(&s_lock);
    esp_err_t err=ESP_ERR_INVALID_STATE;
    if (s_timer) {
        (void)esp_timer_stop(s_timer);
        memcpy(s_steps,copy,n*sizeof(copy[0]));
        s_next=1;
        s_count=n;
        err=start_step(60,s_steps[0]);
    }
    _lock_release(&s_lock);
    return err;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
esp_err_t bsp_haptic_stop(void)
{
#if BOARD_HAS_HAPTIC
    _lock_acquire(&s_lock);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (s_timer) {
        err=stop_locked();
    }
    _lock_release(&s_lock);
    return err;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
