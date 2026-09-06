/* 直接链接真实服务，平台替身只提供可控时钟、随机数和主机锁。 */
#include <stdio.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "svc_pomodoro.h"
#include "svc_weather.h"
#include "svc_codex_usage.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static int64_t s_now_us;
static uint32_t s_random;
int64_t esp_timer_get_time(void) { return s_now_us; }
uint32_t esp_random(void) { return s_random++; }

static svc_pomodoro_status_t status(void)
{
    svc_pomodoro_status_t out;
    CHECK(svc_pomodoro_status_get(&out) == ESP_OK);
    return out;
}

static void check_pomodoro(svc_pomodoro_phase_t phase, bool running,
                           uint32_t remaining, uint32_t duration, uint8_t ordinal)
{
    svc_pomodoro_status_t out = status();
    CHECK(out.phase == phase && out.running == running);
    CHECK(out.remaining_seconds == remaining && out.duration_seconds == duration);
    CHECK(out.focus_ordinal == ordinal);
}

static void test_clock_and_edits(void)
{
    check_pomodoro(SVC_POMODORO_FOCUS, false, 1500, 1500, 1);
    CHECK(svc_pomodoro_status_get(NULL) == ESP_ERR_INVALID_ARG);
    CHECK(svc_pomodoro_start() == ESP_OK);
    s_now_us += 400000;
    CHECK(svc_pomodoro_start() == ESP_OK); /* 重复开始不能刷新截止时间。 */
    CHECK(svc_pomodoro_pause() == ESP_OK);
    s_now_us += 10000000;
    CHECK(svc_pomodoro_pause() == ESP_OK);
    check_pomodoro(SVC_POMODORO_FOCUS, false, 1500, 1500, 1);
    CHECK(svc_pomodoro_start() == ESP_OK);
    s_now_us += 600000;
    check_pomodoro(SVC_POMODORO_FOCUS, true, 1499, 1500, 1);
    CHECK(svc_pomodoro_duration_set(SVC_POMODORO_FOCUS, 60) == ESP_ERR_INVALID_STATE);
    CHECK(svc_pomodoro_duration_set(SVC_POMODORO_FOCUS, 0) == ESP_ERR_INVALID_ARG);
    CHECK(svc_pomodoro_duration_set(SVC_POMODORO_FOCUS, 6000) == ESP_ERR_INVALID_ARG);
    CHECK(svc_pomodoro_duration_set((svc_pomodoro_phase_t)-1, 10) == ESP_ERR_INVALID_ARG);
    CHECK(svc_pomodoro_duration_set((svc_pomodoro_phase_t)3, 10) == ESP_ERR_INVALID_ARG);
    check_pomodoro(SVC_POMODORO_FOCUS, true, 1499, 1500, 1);
    CHECK(svc_pomodoro_reset() == ESP_OK);
    CHECK(svc_pomodoro_duration_set(SVC_POMODORO_FOCUS, 5999) == ESP_OK);
    check_pomodoro(SVC_POMODORO_FOCUS, false, 5999, 5999, 1);
    CHECK(svc_pomodoro_duration_set(SVC_POMODORO_FOCUS, 1) == ESP_OK);
    CHECK(svc_pomodoro_start() == ESP_OK);
    /* 页面离开期间没有任何查询；回来也只能推进一个阶段，且等待用户开始。 */
    s_now_us += INT64_C(86400000000);
    check_pomodoro(SVC_POMODORO_BREAK, false, 300, 300, 1);
    s_now_us += INT64_C(86400000000);
    check_pomodoro(SVC_POMODORO_BREAK, false, 300, 300, 1);
    CHECK(svc_pomodoro_start() == ESP_OK);
    s_now_us += 7000000;
    CHECK(svc_pomodoro_reset() == ESP_OK);
    check_pomodoro(SVC_POMODORO_BREAK, false, 300, 300, 1);
    CHECK(svc_pomodoro_duration_set(SVC_POMODORO_FOCUS, 2) == ESP_OK);
    check_pomodoro(SVC_POMODORO_BREAK, false, 300, 300, 1);
}

static void test_phase_rounds(void)
{
    CHECK(svc_pomodoro_start() == ESP_OK);
    s_now_us += 300000000;
    check_pomodoro(SVC_POMODORO_FOCUS, false, 2, 2, 2);
    for (uint8_t round = 2; round <= 4; ++round) {
        CHECK(svc_pomodoro_start() == ESP_OK);
        s_now_us += 1999999;
        check_pomodoro(SVC_POMODORO_FOCUS, true, 1, 2, round);
        s_now_us++;
        if (round < 4) {
            check_pomodoro(SVC_POMODORO_BREAK, false, 300, 300, round);
            CHECK(svc_pomodoro_start() == ESP_OK);
            s_now_us += 300000000;
            check_pomodoro(SVC_POMODORO_FOCUS, false, 2, 2, round + 1);
        } else {
            check_pomodoro(SVC_POMODORO_LONG_BREAK, false, 900, 900, 4);
            CHECK(svc_pomodoro_start() == ESP_OK);
            s_now_us += 5000000;
            CHECK(svc_pomodoro_reset() == ESP_OK);
            check_pomodoro(SVC_POMODORO_LONG_BREAK, false, 900, 900, 4);
            CHECK(svc_pomodoro_duration_set(SVC_POMODORO_LONG_BREAK, 3) == ESP_OK);
            CHECK(svc_pomodoro_start() == ESP_OK);
            s_now_us += 3000000;
            check_pomodoro(SVC_POMODORO_FOCUS, false, 2, 2, 1);
        }
    }
    /* 截止后直接按暂停，也须先结算已完成的阶段。 */
    CHECK(svc_pomodoro_start() == ESP_OK);
    s_now_us += 2000000;
    CHECK(svc_pomodoro_pause() == ESP_OK);
    check_pomodoro(SVC_POMODORO_BREAK, false, 300, 300, 1);
}

static bool same_usage(svc_codex_usage_status_t a, svc_codex_usage_status_t b)
{
    return a.session_percent == b.session_percent && a.weekly_percent == b.weekly_percent &&
           a.today_tokens == b.today_tokens && a.has_today == b.has_today &&
           a.availability == b.availability && !strcmp(a.plan, b.plan);
}

static DWORD WINAPI refresh_worker(void *arg)
{
    (void)arg;
    for (int i = 0; i < 10000; ++i) CHECK(svc_codex_usage_refresh() == ESP_OK);
    return 0;
}

static void test_demo_services(void)
{
    svc_weather_status_t weather;
    CHECK(svc_weather_sample(NULL) == ESP_ERR_INVALID_ARG);
    uint32_t conditions = 0;
    bool cold = false, hot = false, dry = false, humid = false;
    for (int i = 0; i < 10000; ++i) {
        CHECK(svc_weather_sample(&weather) == ESP_OK);
        CHECK(weather.condition <= 7);
        CHECK(weather.temperature_c >= -5 && weather.temperature_c <= 35);
        CHECK(weather.humidity_percent >= 30 && weather.humidity_percent <= 90);
        conditions |= 1u << weather.condition;
        cold |= weather.temperature_c == -5; hot |= weather.temperature_c == 35;
        dry |= weather.humidity_percent == 30; humid |= weather.humidity_percent == 90;
    }
    CHECK(conditions == 255 && cold && hot && dry && humid);
    s_random = UINT32_MAX;
    CHECK(svc_weather_sample(&weather) == ESP_OK);
    CHECK(weather.condition <= 7 && weather.temperature_c >= -5 && weather.temperature_c <= 35);
    CHECK(weather.humidity_percent >= 30 && weather.humidity_percent <= 90);

    svc_codex_usage_status_t first, current;
    CHECK(svc_codex_usage_status_get(NULL) == ESP_ERR_INVALID_ARG);
    CHECK(svc_codex_usage_status_get(&first) == ESP_OK);
    CHECK(svc_codex_usage_status_get(&current) == ESP_OK && same_usage(first, current));
    unsigned cycle = 0;
    do {
        CHECK(svc_codex_usage_refresh() == ESP_OK);
        CHECK(svc_codex_usage_status_get(&current) == ESP_OK);
        CHECK(current.session_percent <= 100 && current.weekly_percent <= 100);
        CHECK(current.plan && current.plan[0]);
        CHECK(current.availability <= SVC_CODEX_USAGE_UNAVAILABLE);
        CHECK(!current.has_today || current.today_tokens > 0);
        cycle++;
    } while (!same_usage(first, current) && cycle < 16);
    CHECK(cycle >= 2 && cycle < 16 && same_usage(first, current));
    HANDLE workers[4];
    for (int i = 0; i < 4; ++i) {
        workers[i] = CreateThread(NULL, 0, refresh_worker, NULL, 0, NULL);
        CHECK(workers[i] != NULL);
    }
    CHECK(WaitForMultipleObjects(4, workers, TRUE, INFINITE) == WAIT_OBJECT_0);
    for (int i = 0; i < 4; ++i) CloseHandle(workers[i]);
    svc_codex_usage_status_t concurrent;
    CHECK(svc_codex_usage_status_get(&concurrent) == ESP_OK);
    /* 根据已观察到的周期推导结果，避免把样本数量写死在测试中。 */
    for (unsigned i = 40000 % cycle; i < cycle; ++i) CHECK(svc_codex_usage_refresh() == ESP_OK);
    CHECK(svc_codex_usage_status_get(&current) == ESP_OK && same_usage(first, current));
    CHECK(concurrent.session_percent <= 100 && concurrent.weekly_percent <= 100);
}

int main(void)
{
    test_clock_and_edits();
    test_phase_rounds();
    test_demo_services();
    puts("PASS menu services: monotonic timing, pause/resume, phases, edits, demos and concurrent refresh");
    return 0;
}
