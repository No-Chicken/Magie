#include "svc_pomodoro.h"

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

#define US_PER_SECOND INT64_C(1000000)

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_durations[] = {25 * 60, 5 * 60, 15 * 60};
static svc_pomodoro_phase_t s_phase = SVC_POMODORO_FOCUS;
static uint8_t s_focus_ordinal = 1;
static bool s_running;
static int64_t s_remaining_us = 25 * 60 * US_PER_SECOND;
static int64_t s_started_us;

/* 调用者持锁。仅结算正在运行的一段，不补跑离页期间尚未开始的阶段。 */
static void update_locked(void)
{
    if (!s_running) return;
    const int64_t now = esp_timer_get_time();
    const int64_t elapsed = now - s_started_us;
    s_started_us = now;
    if (elapsed < s_remaining_us) {
        s_remaining_us -= elapsed;
        return;
    }

    s_running = false;
    if (s_phase == SVC_POMODORO_FOCUS) {
        s_phase = s_focus_ordinal == 4 ? SVC_POMODORO_LONG_BREAK : SVC_POMODORO_BREAK;
    } else {
        s_focus_ordinal = s_phase == SVC_POMODORO_LONG_BREAK ? 1 : s_focus_ordinal + 1;
        s_phase = SVC_POMODORO_FOCUS;
    }
    s_remaining_us = s_durations[s_phase] * US_PER_SECOND;
}

esp_err_t svc_pomodoro_status_get(svc_pomodoro_status_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&s_lock);
    update_locked();
    *out = (svc_pomodoro_status_t) {
        .phase = s_phase,
        .running = s_running,
        /* 显示向上取整，但内部保留微秒，暂停/继续不会丢掉不足一秒的时间。 */
        .remaining_seconds = (uint32_t)((s_remaining_us + US_PER_SECOND - 1) / US_PER_SECOND),
        .duration_seconds = s_durations[s_phase],
        .focus_ordinal = s_focus_ordinal,
    };
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

esp_err_t svc_pomodoro_start(void)
{
    portENTER_CRITICAL(&s_lock);
    update_locked();
    if (!s_running) {
        s_started_us = esp_timer_get_time();
        s_running = true;
    }
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

esp_err_t svc_pomodoro_pause(void)
{
    portENTER_CRITICAL(&s_lock);
    update_locked();
    s_running = false;
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

esp_err_t svc_pomodoro_reset(void)
{
    portENTER_CRITICAL(&s_lock);
    update_locked();
    s_running = false;
    s_remaining_us = s_durations[s_phase] * US_PER_SECOND;
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

esp_err_t svc_pomodoro_duration_set(svc_pomodoro_phase_t phase, uint32_t seconds)
{
    if (phase < SVC_POMODORO_FOCUS || phase > SVC_POMODORO_LONG_BREAK ||
        seconds < 1 || seconds > 5999) return ESP_ERR_INVALID_ARG;

    portENTER_CRITICAL(&s_lock);
    update_locked();
    if (s_running && phase == s_phase) {
        portEXIT_CRITICAL(&s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    s_durations[phase] = seconds;
    if (phase == s_phase) s_remaining_us = seconds * US_PER_SECOND;
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}
