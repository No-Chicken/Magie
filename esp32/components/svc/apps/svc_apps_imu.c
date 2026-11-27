#include "svc_apps_imu.h"
#include "app_bridge.h"
#include "esp_timer.h"
#include <math.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdlib.h>

static atomic_uint requested_hz, shake_count;
static uint32_t configured_mask;
static uint32_t observed_shakes, tap_start;
static bool tapping, waiting_second, raised;
static int face;

void svc_apps_imu_reset(void) {
    configured_mask = 0;
    atomic_store(&requested_hz, 0);
    observed_shakes = atomic_load(&shake_count);
    tapping = waiting_second = raised = false;
    face = 0;
}

int32_t svc_apps_imu_config(uint32_t rate, uint32_t mask) {
    if ((rate != 15 && rate != 30 && rate != 60 && rate != 120) || (mask & ~7u)) return -1;
    svc_apps_imu_reset();
    configured_mask = mask;
    atomic_store(&requested_hz, rate);
    return 0;
}

uint32_t svc_apps_imu_mask(void) { return configured_mask; }

uint32_t svc_apps_imu_rate(void) { return atomic_load(&requested_hz); }

void svc_apps_imu_shake(void) { atomic_fetch_add(&shake_count, 1); }

int32_t svc_apps_imu_read(int32_t dst[7]) {
    app_motion_t s;
    if (!dst || app_snapshot_motion_get(&s) != ESP_OK ||
        (uint32_t)((uint32_t)(esp_timer_get_time()/1000) - s.timestamp_ms) > 100) return -1;
    const float axes[] = {s.accel_x, s.accel_y, s.accel_z, s.gyro_x, s.gyro_y, s.gyro_z};
    for (unsigned i = 0; i < 6; i++) {
        if (!isfinite(axes[i]) || fabsf(axes[i]) > (i < 3 ? 16.0f : 2048.0f)) return -1;
    }
    for (unsigned i = 0; i < 6; i++) dst[i] = (int32_t)lroundf(axes[i] * (i < 3 ? 1000.0f : 10.0f));
    dst[6] = (int32_t)s.timestamp_ms;
    return 0;
}

int32_t svc_apps_imu_gesture(const int32_t sample[7]) {
    uint32_t shakes = atomic_load(&shake_count);
    if (observed_shakes != shakes) {
        observed_shakes = shakes;
        waiting_second = false;
        return 1;
    }
    const uint32_t now = (uint32_t)sample[6];
    int32_t x = sample[0], y = sample[1], z = sample[2];
    int64_t energy = (int64_t)x*x + (int64_t)y*y + (int64_t)z*z;
    bool impulse = energy >= 1800*1800;
    bool onset = impulse && !tapping;
    if (impulse) tapping = true;
    if (energy < 1400*1400) tapping = false;
    if (waiting_second && now-tap_start > 300) {
        waiting_second = onset;
        tap_start = now;
        return 2;
    }
    if (onset) {
        if (waiting_second && now-tap_start >= 60) {
            waiting_second = false;
            return 3;
        }
        if (!waiting_second) tap_start = now;
        waiting_second = true;
    }

    int side = z > 700 ? 1 : z < -700 ? -1 : 0;
    if (side) {
        bool flipped = face && side != face;
        face = side;
        if (flipped) return 4;
    }
    if (abs(y) < 400) raised = false;
    if (!raised && abs(y) > 700 && abs(sample[3]) > 450) {
        raised = true;
        return 5;
    }
    return 0;
}
