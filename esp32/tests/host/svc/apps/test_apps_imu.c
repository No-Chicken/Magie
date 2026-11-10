#include "svc_apps_imu.h"
#include "app_bridge.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>

static app_motion_t motion;
static int64_t now;
int64_t esp_timer_get_time(void) { return now; }
esp_err_t app_snapshot_motion_get(app_motion_t *out) { *out = motion; return ESP_OK; }

static int gesture(int32_t t,int32_t x,int32_t y,int32_t z,int32_t gx) {
    int32_t sample[7] = {x,y,z,gx,0,0,t};
    return svc_apps_imu_gesture(sample);
}

int main(void) {
    assert(svc_apps_imu_config(120,7) == 0 && svc_apps_imu_rate() == 120);
    assert(svc_apps_imu_config(90,7) < 0 && svc_apps_imu_config(120,8) < 0);
    int32_t sample[7];
    motion.accel_x = 0.125f;
    motion.gyro_z = -1.5f;
    motion.timestamp_ms = 19;
    now = 20000;
    assert(svc_apps_imu_read(sample) == 0);
    assert(sample[0] == 125 && sample[5] == -15 && sample[6] == 19);
    now += 101000;
    assert(svc_apps_imu_read(sample) < 0);
    now = 20000;
    motion.gyro_x = NAN;
    assert(svc_apps_imu_read(sample) < 0);
    assert(gesture(10,0,0,1000,0) == 0);
    assert(gesture(20,0,0,-1000,0) == 4);
    assert(gesture(30,0,900,200,600) == 5);
    assert(gesture(40,0,2000,0,0) == 0);
    assert(gesture(100,0,900,0,0) == 0);
    assert(gesture(140,0,2000,0,0) == 3);
    assert(gesture(240,0,900,0,0) == 0);
    assert(gesture(310,0,2000,0,0) == 0);
    assert(gesture(620,0,900,0,0) == 2);
    svc_apps_imu_shake();
    assert(gesture(630,0,900,0,0) == 1);
    svc_apps_imu_reset();
    assert(!svc_apps_imu_rate() && !gesture(640,0,900,0,0));
    return 0;
}
