/*
 * svc_time 实现。见 include/svc_time.h 说明为什么这一层存在。
 */
#include "svc_time.h"

#include <stdio.h>
#include <stdlib.h>          /* setenv() */
#include <string.h>

#include "esp_log.h"

#include "bsp_rtc.h"

static const char *TAG = "svc_time";

/*
 * 时区。写死成东八区，不做成设置项：挂坠是自用物件，不会跨时区带着走，
 * 而做成可配置项就要连带解决「NVS 存什么、UI 怎么选、tzset 什么时候重来」
 * 这一串问题。真需要时改这一行，或者把它接进 svc_settings。
 *
 * 格式是 POSIX TZ 的偏移**取反**约定：CST-8 表示 UTC+8。这不是笔误，POSIX
 * 规定这个字段是「本地时间加多少等于 UTC」。写成 CST+8 会得到 UTC-8。
 */
#define SVC_TIME_TZ  "CST-8"

/*
 * RTC 掉过电时用编译时间播种。理由是空时钟对使用者毫无信息量（1970 年），
 * 而编译时间至少把误差限制在「烧写到现在」这个区间里，日期是对的。
 *
 * __DATE__ 是 "Aug 22 2026" 这种格式，__TIME__ 是 "14:03:27"。月份是英文
 * 缩写，得查表转成数字。
 */
#define SVC_TIME_SEED_FROM_BUILD  (1)

/* 时间是否可信。RTC 的 VL 位是权威来源，但它每次读都要走 I2C，而页面可能
   每秒问一次，所以在这里缓存：svc_init() 时读一次，svc_time_set() 之后置真。 */
static bool s_valid = false;

#if SVC_TIME_SEED_FROM_BUILD
/* 把 __DATE__ / __TIME__ 解析成 struct tm（本地时间）。
   失败返回 false —— 不该发生，但解析编译器给的字符串失败也不值得让开机挂掉。 */
static bool build_time_to_tm(struct tm *out)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";

    char month_name[4] = {0};
    int day = 0, year = 0, hour = 0, min = 0, sec = 0;

    if (sscanf(__DATE__, "%3s %d %d", month_name, &day, &year) != 3) {
        return false;
    }
    if (sscanf(__TIME__, "%d:%d:%d", &hour, &min, &sec) != 3) {
        return false;
    }
    const char *p = strstr(months, month_name);
    if (!p) {
        return false;
    }

    memset(out, 0, sizeof(*out));
    out->tm_year  = year - 1900;
    out->tm_mon   = (int)(p - months) / 3;
    out->tm_mday  = day;
    out->tm_hour  = hour;
    out->tm_min   = min;
    out->tm_sec   = sec;
    out->tm_isdst = -1;          /* 让 mktime 自己判断 */
    return true;
}
#endif

esp_err_t svc_time_init(void)
{
    /* 时区要先设，后面 localtime_r() / mktime() 都依赖它。放在 RTC 之前是因为
       bsp_rtc_init() 成功后会打印一条时间日志，那时时区已经对了。 */
    setenv("TZ", SVC_TIME_TZ, 1);
    tzset();

    esp_err_t err = bsp_rtc_init();
    if (err == ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGI(TAG, "no RTC on this board, system clock only");
        return ESP_OK;                  /* 没这颗芯片是合法板型，不是故障 */
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "rtc init failed: %s", esp_err_to_name(err));
        return err;
    }

    /* bsp_rtc_init() 在时间可信时已经把 RTC 灌进系统时钟了，这里只是问结论。 */
    if (bsp_rtc_is_valid(&s_valid) != ESP_OK) {
        s_valid = false;
    }

    if (s_valid) {
        struct tm now;
        if (svc_time_get(&now) == ESP_OK) {
            ESP_LOGI(TAG, "local time %04d-%02d-%02d %02d:%02d:%02d (%s)",
                     now.tm_year + 1900, now.tm_mon + 1, now.tm_mday,
                     now.tm_hour, now.tm_min, now.tm_sec, SVC_TIME_TZ);
        }
        return ESP_OK;
    }

#if SVC_TIME_SEED_FROM_BUILD
    struct tm seed;
    if (build_time_to_tm(&seed) && svc_time_set(&seed) == ESP_OK) {
        /* 播种的时间不是用户设的，所以刻意把 valid 拨回 false：页面据此仍然
           知道该提示「请设置时间」。RTC 里的 VL 位已经被 set 清掉了，这是
           芯片行为，改不了，所以可信标记只能靠这里的缓存表达。 */
        s_valid = false;
        ESP_LOGW(TAG, "RTC was unset, seeded from build time "
                      "%04d-%02d-%02d %02d:%02d:%02d; set the clock to make it real",
                 seed.tm_year + 1900, seed.tm_mon + 1, seed.tm_mday,
                 seed.tm_hour, seed.tm_min, seed.tm_sec);
    } else {
        ESP_LOGW(TAG, "RTC was unset and seeding failed; clock starts at epoch");
    }
#else
    ESP_LOGW(TAG, "RTC was unset; clock starts at epoch");
#endif
    return ESP_OK;
}

esp_err_t svc_time_get(struct tm *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    /* 读系统时钟而不是走 I2C 读 RTC：两者在 init 时已经对齐，而系统时钟由
       芯片自己的定时器推进，精度够显示用，且没有总线开销。 */
    const time_t now = time(NULL);
    localtime_r(&now, out);
    return ESP_OK;
}

esp_err_t svc_time_set(const struct tm *in)
{
    if (!in) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 入参是本地时间，mktime() 按当前 TZ 转成 epoch。副本是因为 mktime()
       会就地归一化它的参数（填 tm_wday / tm_yday），而入参是 const。 */
    struct tm local = *in;
    const time_t epoch = mktime(&local);
    if (epoch == (time_t)-1) {
        return ESP_ERR_INVALID_ARG;
    }

    /* BSP 收 UTC。 */
    struct tm utc;
    gmtime_r(&epoch, &utc);

    esp_err_t err = bsp_rtc_set_time(&utc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "rtc write failed: %s", esp_err_to_name(err));
        return err;
    }
    /* bsp_rtc_set_time() 里已经 settimeofday() 了，系统时钟不用再动。 */

    s_valid = true;
    ESP_LOGI(TAG, "time set to %04d-%02d-%02d %02d:%02d:%02d local",
             local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
             local.tm_hour, local.tm_min, local.tm_sec);
    return ESP_OK;
}

/* 由当前 TZ（SVC_TIME_TZ）换算 UTC 偏移，改时区时无需同步修改这里。 */
int svc_time_utc_offset_minutes(void)
{
    time_t now = time(NULL);
    struct tm local, utc;
    localtime_r(&now, &local);
    gmtime_r(&now, &utc);
    int minutes = (local.tm_hour - utc.tm_hour) * 60 + (local.tm_min - utc.tm_min);
    int days = local.tm_yday - utc.tm_yday;
    if (days > 1) days = -1;       /* 跨年时 tm_yday 在 0 和 364/365 之间跳变 */
    else if (days < -1) days = 1;
    return minutes + days * 24 * 60;
}

bool svc_time_is_valid(void)
{
    return s_valid;
}
