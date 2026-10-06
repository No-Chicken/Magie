#include "bsp_haptic.h"
#include "boards/board_select.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include <sys/lock.h>
#if BOARD_HAS_HAPTIC
static _lock_t s_lock;
static esp_timer_handle_t s_timer;
static int64_t s_deadline;
static esp_err_t duty_set(uint32_t duty)
{
    /* All duty updates are serialized by s_lock; no fade service is needed. */
    esp_err_t err = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    return err == ESP_OK ? ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0) : err;
}
static void pulse_done(void *arg)
{
    (void)arg;
    _lock_acquire(&s_lock);
    /* 已排队的旧回调不能提前关闭替换后的脉冲。 */
    if (s_deadline && esp_timer_get_time() >= s_deadline) {
        (void)duty_set(0);
        s_deadline = 0;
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
    s_deadline = esp_timer_get_time() + (int64_t)duration_ms * 1000;
    err = esp_timer_start_once(s_timer, (uint64_t)duration_ms * 1000);
    if (err == ESP_OK) err = duty_set((uint32_t)strength * 1023 / 100);
    if (err != ESP_OK) {
        (void)esp_timer_stop(s_timer);
        (void)duty_set(0);
        s_deadline = 0;
    }
done:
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
        (void)esp_timer_stop(s_timer);
        s_deadline = 0;
        err = duty_set(0);
    }
    _lock_release(&s_lock);
    return err;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
