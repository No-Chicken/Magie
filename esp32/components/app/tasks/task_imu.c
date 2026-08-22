/*
 * IMU task: polls the QMI8658A and feeds two very different consumers.
 *
 * Polled, because the board leaves the part's INT1/INT2 pins unconnected (see
 * board.h) -- verified against the schematic, not assumed. The chip does have a
 * wake-on-motion mode, and the driver exposes it, but it reports exclusively
 * through those unrouted INT pins, and turning it on costs the gyro and forces
 * 2 g / 21 Hz. So every motion feature here is software over a sample stream.
 *
 * The two consumers want opposite things, which is why there are two channels:
 *
 *  - Games (tilt-controlled ball, ...) want the newest sample at the instant
 *    they draw a frame, and do not care about the ones they missed. They read
 *    app_snapshot_motion_get() from their own LVGL timer. Pushing samples at them
 *    through the UI queue would overrun it -- 16 slots, drained at 20 Hz, fed at
 *    50 Hz -- and make them animate a backlog.
 *
 *  - Shake-to-trigger wants one discrete event, no stream at all. That is a
 *    broadcast: APP_EVT_SHAKE.
 *
 * Nothing here touches LVGL, so no display lock is involved.
 */
#include "task_imu.h"

#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_bridge.h"
#include "bsp_eebadge.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "task_imu";

/*
 * Sample rate. One knob, because the poll interval and the chip's output rate
 * have to agree: poll faster than the chip converts and the same sample is read
 * twice, poll slower and samples are thrown away. So the chip rate is chosen
 * here and the poll interval is derived from it rather than written out
 * separately.
 *
 * IMU_RATE_MARGIN_PCT makes the poll interval slightly longer than the nominal
 * sample period. The chip's oscillator and the FreeRTOS tick are not locked to
 * each other, so polling at exactly the sample period would sooner or later
 * drift into reading the same conversion twice.
 *
 * BSP_IMU_RATE_NORMAL is ~62 Hz, giving a ~17 ms poll -- well above the ~30 Hz a
 * tilt control needs to feel attached to the hand, and low enough to leave the
 * shared I2C bus (the touch controller is on it too) mostly idle. Drop to
 * BSP_IMU_RATE_LOW if only shake detection is wanted: a shake is a ~5 Hz gesture,
 * so 31 Hz is ample and roughly halves the sampling cost.
 */
#define IMU_RATE               BSP_IMU_RATE_NORMAL
#define IMU_RATE_MARGIN_PCT    (10)

/*
 * Shake detection.
 *
 * Works on |a| - 1 g, i.e. how far the acceleration magnitude is from what
 * gravity alone would produce. Using the magnitude rather than any single axis
 * makes it orientation-independent -- the badge hangs off a lanyard and will be
 * shaken in whatever attitude it happens to be in.
 *
 * A single threshold crossing is not enough: setting the badge down hard, or a
 * knock against a table, produces exactly one. A shake is by definition
 * back-and-forth, so what is required is several crossings of ALTERNATING sign
 * inside a short window. That distinguishes it from a bump without needing to
 * know which way the badge is facing.
 */
#define SHAKE_THRESHOLD_G      (0.6f)  /* deviation from 1 g that counts       */
#define SHAKE_MIN_REVERSALS    (3)     /* alternating crossings required       */
#define SHAKE_WINDOW_MS        (600)   /* they must all fall inside this       */
#define SHAKE_REFRACTORY_MS    (1000)  /* silence after a hit, so one shake
                                          reports once instead of repeatedly   */

/*
 * Periodic sample log. 0 = off, which is where it belongs now that the IMU is
 * confirmed working on hardware (2026-08-20: 0.98 g at rest, axes respond to
 * tilting). Set it back to 1000 to re-check axes or tune the shake threshold
 * against a serial monitor.
 */
#define IMU_LOG_PERIOD_MS      (0)

static inline uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* Returns true when the sample stream just completed a shake gesture. */
static bool shake_detect(const bsp_imu_data_t *s, uint32_t t_ms)
{
    /* Sign of the last counted crossing: +1 above 1 g, -1 below, 0 = none yet. */
    static int      last_sign      = 0;
    static int      reversals      = 0;
    static uint32_t window_start   = 0;
    static uint32_t refractory_end = 0;

    if (t_ms < refractory_end) {
        return false;
    }

    const float mag = sqrtf(s->accel_x * s->accel_x +
                            s->accel_y * s->accel_y +
                            s->accel_z * s->accel_z);
    const float dev = mag - 1.0f;

    if (fabsf(dev) < SHAKE_THRESHOLD_G) {
        /* Quiet sample. Only the window expiring resets the count, not this --
           a shake has quiet samples between its reversals. */
        if (reversals > 0 && (t_ms - window_start) > SHAKE_WINDOW_MS) {
            reversals = 0;
            last_sign = 0;
        }
        return false;
    }

    const int sign = (dev > 0.0f) ? 1 : -1;
    if (sign == last_sign) {
        /* Still the same swing, not a new reversal. */
        return false;
    }

    if (reversals == 0 || (t_ms - window_start) > SHAKE_WINDOW_MS) {
        /* First crossing, or the previous attempt aged out: start over with
           this one as the beginning of a fresh window. */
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
        /* Either the board has no IMU or the part did not answer. Neither is
           worth retrying in a loop: the parts are soldered down, so a failure
           here will not fix itself. Log once and give the stack back.
           bsp_imu_init() has already logged the specific reason. */
        ESP_LOGE(TAG, "IMU unavailable, motion features disabled");
        vTaskDelete(NULL);
        return;
    }

    /* Derived from the configured rate, not hardcoded, so changing IMU_RATE moves
       both the chip and this loop together. */
    const int hz = bsp_imu_rate_to_hz(IMU_RATE);
    const uint32_t poll_ms = (uint32_t)((1000 * (100 + IMU_RATE_MARGIN_PCT)) /
                                        (hz * 100));
    /* pdMS_TO_TICKS truncates, and a 0-tick delay in this loop would spin the
       task against the bus with no delay at all. */
    TickType_t poll_ticks = pdMS_TO_TICKS(poll_ms);
    if (poll_ticks == 0) {
        poll_ticks = 1;
    }
    ESP_LOGI(TAG, "polling at %u ms (chip at %d Hz)", (unsigned)poll_ms, hz);

    uint32_t last_log = 0;
    TickType_t next   = xTaskGetTickCount();

    while (true) {
        /* Absolute delay: keeps the cadence even when a read runs long, so the
           sample interval a consumer infers from timestamp_ms stays honest. */
        xTaskDelayUntil(&next, poll_ticks);

        bsp_imu_data_t s;
        esp_err_t err = bsp_imu_read(&s);
        if (err != ESP_OK) {
            /* A single failed read is a bus hiccup, not a reason to stop -- the
               display's touch controller shares this bus. Skip the sample. */
            ESP_LOGW(TAG, "read failed: %s", esp_err_to_name(err));
            continue;
        }

        const uint32_t t = now_ms();

        /* Channel 3: newest-wins snapshot for whoever is drawing right now. */
        const app_motion_t m = {
            .accel_x = s.accel_x, .accel_y = s.accel_y, .accel_z = s.accel_z,
            .gyro_x  = s.gyro_x,  .gyro_y  = s.gyro_y,  .gyro_z  = s.gyro_z,
            .timestamp_ms = t,
        };
        app_snapshot_motion_publish(&m);

        /* Channel 2: the discrete gesture. */
        if (shake_detect(&s, t)) {
            ESP_LOGI(TAG, "shake");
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
    /* Floats and a sqrtf in the loop, so not a minimum stack. Priority 4 matches
       the other business tasks: above idle, below the LVGL adapter. */
    xTaskCreate(imu_task, "imu", 3072, NULL, 4, NULL);
}
