/*
 * IMU 任务：轮询 QMI8658A，发布运动快照，检测摇一摇。
 *
 * 轮询式，因为这块板子没把芯片的 INT1/INT2 接出来（见 board.h）——这是对着原理图
 * 确认的，不是猜的。芯片确实有 wake-on-motion 模式，驱动也暴露了，但它只通过那两个
 * 没接出来的 INT 脚上报，而且开启它会失去陀螺仪并被迫锁到 2 g / 21 Hz。所以这里所有
 * 运动功能都是在采样流上用软件做的。
 *
 * 出去两条通道，因为两个消费者想要的东西相反：靠倾斜控制的游戏想要它画帧那一刻的最新
 * 采样（快照），摇一摇想要的是一个离散事件（APP_EVT_SHAKE）。这里不碰 LVGL。
 */
#include "task_imu.h"

#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_bridge.h"
#include "bsp_imu.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "svc_power.h"
#include "svc_apps_imu.h"

static const char *TAG = "task_imu";

static void power_changed(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)base; (void)id; (void)data;
    xTaskNotifyGive((TaskHandle_t)arg);
}

/*
 * 采样率。只有一个旋钮，因为轮询间隔和芯片的输出速率必须一致：轮询快于芯片转换会把
 * 同一个采样读两遍，慢于它则会丢采样。所以芯片速率在这里选，轮询间隔由它推导，而不是
 * 另外单独写一个。
 *
 * IMU_RATE_MARGIN_PCT 让轮询间隔比标称采样周期稍长。芯片的振荡器和 FreeRTOS 的 tick
 * 互不锁相，按恰好等于采样周期去轮询，迟早会漂移到把同一次转换读两遍。
 *
 * BSP_IMU_RATE_NORMAL 约 62 Hz，对应约 17 ms 的轮询——远高于倾斜控制要「跟手」所需的
 * 约 30 Hz，又低到能让共享的 I2C 总线（触摸控制器也在上面）基本空闲。如果只要摇一摇，
 * 降到 BSP_IMU_RATE_LOW：摇动是约 5 Hz 的手势，31 Hz 足够，采样开销大致减半。
 */
#define IMU_RATE               BSP_IMU_RATE_NORMAL
#define IMU_RATE_MARGIN_PCT    (10)

/*
 * 摇一摇检测。
 *
 * 判据是 |a| - 1 g，也就是加速度模长离「只有重力」有多远。用模长而不是任何单一轴向，
 * 使它与姿态无关——胸牌挂在挂绳上，被摇的时候是什么姿态就是什么姿态。
 *
 * 单次越过阈值是不够的：把胸牌重重放下，或者磕到桌子，都恰好产生一次。摇动的定义就是
 * 来回，所以要求的是短窗口内数次符号交替的越阈。这样就能把它和一次磕碰区分开，而不需要
 * 知道胸牌朝哪边。
 */
#define SHAKE_THRESHOLD_G      (0.6f)  /* 偏离 1 g 多少才算一次越阈         */
#define SHAKE_MIN_REVERSALS    (3)     /* 需要几次符号交替的越阈             */
#define SHAKE_WINDOW_MS        (600)   /* 它们必须都落在这个窗口内           */
#define SHAKE_REFRACTORY_MS    (1000)  /* 命中后静默一段，一次摇动只报一次   */

/* 周期性采样日志间隔，单位 ms；0 表示关闭。 */
#define IMU_LOG_PERIOD_MS      (0)

static inline uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* 采样流刚刚构成一次完整的摇动手势时返回 true。 */
static bool shake_detect(const bsp_imu_data_t *s, uint32_t t_ms)
{
    /* 上一次被计数的越阈方向：+1 高于 1 g，-1 低于，0 = 还没有过。 */
    static int      last_sign      = 0;
    static int      reversals      = 0;
    static uint32_t window_start   = 0;
    static uint32_t refractory_end = 0;

    if (!s) {
        last_sign = reversals = 0;
        window_start = refractory_end = 0;
        return false;
    }

    if (t_ms < refractory_end) {
        return false;
    }

    const float mag = sqrtf(s->accel_x * s->accel_x +
                            s->accel_y * s->accel_y +
                            s->accel_z * s->accel_z);
    const float dev = mag - 1.0f;

    if (fabsf(dev) < SHAKE_THRESHOLD_G) {
        /* 安静的采样。只有窗口过期才清计数，这一条本身不清——一次摇动的各次交替之间
           本来就夹着安静采样。 */
        if (reversals > 0 && (t_ms - window_start) > SHAKE_WINDOW_MS) {
            reversals = 0;
            last_sign = 0;
        }
        return false;
    }

    const int sign = (dev > 0.0f) ? 1 : -1;
    if (sign == last_sign) {
        /* 还是同一下挥动，不是新的一次交替。 */
        return false;
    }

    if (reversals == 0 || (t_ms - window_start) > SHAKE_WINDOW_MS) {
        /* 第一次越阈，或者上一轮尝试已经过期：以这一次为起点重开一个窗口。 */
        window_start = t_ms;
        reversals    = 1;
    } else {
        reversals++;
    }
    last_sign = sign;

    if (reversals >= SHAKE_MIN_REVERSALS) {
        reversals      = 0;
        last_sign      = 0;
        refractory_end = t_ms + SHAKE_REFRACTORY_MS;
        return true;
    }
    return false;
}

static void imu_task(void *arg)
{
    (void)arg;

    if (bsp_imu_init(IMU_RATE) != ESP_OK) {
        /* 要么板子上没有 IMU，要么这颗芯片没应答。两种都不值得在循环里重试：器件是
           焊死的，这里失败了不会自己好。打一次日志，把栈还回去。bsp_imu_init() 已经
           打过具体原因了。 */
        ESP_LOGE(TAG, "IMU unavailable, motion features disabled");
        vTaskDelete(NULL);
        return;
    }

    /* 由配置的速率推导，不写死，这样改 IMU_RATE 时芯片和这个循环会一起动。 */
    const int hz = bsp_imu_rate_to_hz(IMU_RATE);
    const uint32_t poll_ms = (uint32_t)((1000 * (100 + IMU_RATE_MARGIN_PCT)) /
                                        (hz * 100));
    /* pdMS_TO_TICKS 会截断，而这个循环里 0 tick 的延时等于完全不延时地对着总线空转。 */
    TickType_t poll_ticks = pdMS_TO_TICKS(poll_ms);
    if (poll_ticks == 0) {
        poll_ticks = 1;
    }
    ESP_LOGI(TAG, "polling at %u ms (chip at %d Hz)", (unsigned)poll_ms, hz);

    uint32_t last_log = 0;
    TickType_t next   = xTaskGetTickCount();
    bool enabled = true;
    (void)app_event_handler_register(APP_EVT_POWER_MODE_CHANGED, power_changed,
                                     xTaskGetCurrentTaskHandle());

    bsp_imu_rate_t current_rate = IMU_RATE;
    unsigned tick_remainder = 0, previous_hz = 0;
    const TickType_t default_ticks = poll_ticks;
    while (true) {
        const unsigned requested = svc_apps_imu_rate();
        bsp_imu_rate_t target = requested == 120 ? BSP_IMU_RATE_HIGH : IMU_RATE;
        if (target != current_rate && bsp_imu_set_rate(target) == ESP_OK) {
            current_rate = target;
            next = xTaskGetTickCount();
        }
        unsigned poll_hz = current_rate == BSP_IMU_RATE_HIGH ? 120 : requested == 60 ? 60 : 0;
        if (poll_hz != previous_hz) tick_remainder = 0;
        previous_hz = poll_hz;
        poll_ticks = default_ticks;
        if (poll_hz) {
            tick_remainder += configTICK_RATE_HZ;
            poll_ticks = tick_remainder / poll_hz;
            tick_remainder %= poll_hz;
        }
        if (!poll_ticks) poll_ticks = 1;
        bool wanted = !svc_power_low_power_get();
        if (wanted != enabled) {
            int64_t started = esp_timer_get_time();
            if (bsp_imu_enable(wanted) != ESP_OK) {
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
                continue;
            }
            enabled = wanted;
            next = xTaskGetTickCount();
            (void)shake_detect(NULL, 0);
            ESP_LOGI(TAG, "power mode sensors=%s transition=%lld us",
                     enabled ? "on" : "off", (long long)(esp_timer_get_time() - started));
        }
        if (!enabled) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
            continue;
        }
        /* 绝对延时：即使某次读耗时偏长也能保持节奏，这样消费者从 timestamp_ms 推出来的
           采样间隔才是诚实的。 */
        xTaskDelayUntil(&next, poll_ticks);

        bsp_imu_data_t s;
        esp_err_t err = bsp_imu_read(&s);
        if (err != ESP_OK) {
            /* 单次读失败是总线打了个嗝，不是停下来的理由——屏幕的触摸控制器共用这条
               总线。跳过这个采样。 */
            ESP_LOGW(TAG, "read failed: %s", esp_err_to_name(err));
            continue;
        }

        const uint32_t t = now_ms();

        /* 最新值快照：给此刻正在画的人用。 */
        const app_motion_t m = {
            .accel_x = s.accel_x, .accel_y = s.accel_y, .accel_z = s.accel_z,
            .gyro_x  = s.gyro_x,  .gyro_y  = s.gyro_y,  .gyro_z  = s.gyro_z,
            .timestamp_ms = t,
        };
        app_snapshot_motion_publish(&m);

        /* 事件总线：离散的摇动手势。 */
        if (shake_detect(&s, t)) {
            ESP_LOGI(TAG, "shake");
            svc_apps_imu_shake();
            app_event_post(APP_EVT_SHAKE, NULL, 0);
        }

#if IMU_LOG_PERIOD_MS
        if (t - last_log >= IMU_LOG_PERIOD_MS) {
            last_log = t;
            ESP_LOGI(TAG, "accel %+.2f %+.2f %+.2f g  |a|=%.2f  gyro %+.1f %+.1f %+.1f dps  %.1fC",
                     s.accel_x, s.accel_y, s.accel_z,
                     sqrtf(s.accel_x * s.accel_x + s.accel_y * s.accel_y + s.accel_z * s.accel_z),
                     s.gyro_x, s.gyro_y, s.gyro_z, s.temperature);
        }
#else
        (void)last_log;
#endif
    }
}

void task_imu_start(void)
{
    /* 循环里有浮点和 sqrtf，所以栈不能给最小值。优先级 4，和其他业务任务一致：
       高于 idle，低于 LVGL adapter。 */
    xTaskCreate(imu_task, "imu", 3072, NULL, 4, NULL);
}
