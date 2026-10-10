"""Exercise the production sensor reader with deterministic raw samples."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ImuOrientationTests(unittest.TestCase):
    def test_xy_rotation_preserves_z_units_and_error_handling(self):
        cc = os.environ.get("TINYRT_CC")
        if not cc:
            self.skipTest("set TINYRT_CC to a C compiler")
        source = (ROOT / "components/bsp_eebadge/bsp_imu.c").read_text(encoding="utf-8")
        start = source.index("esp_err_t bsp_imu_read(bsp_imu_data_t *out)")
        end = source.index("\n#else", start)
        harness = r'''
#include <assert.h>
#include <stdbool.h>
#include <math.h>
#include <stddef.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG -1
#define ESP_ERR_INVALID_STATE -2
#define ESP_RETURN_ON_FALSE(c,e,...) do {if(!(c))return e;}while(0)
#define ESP_RETURN_ON_ERROR(c,...) do {int e=(c);if(e)return e;}while(0)
typedef struct {float accelX,accelY,accelZ,gyroX,gyroY,gyroZ,temperature;} qmi8658_data_t;
typedef struct {float accel_x,accel_y,accel_z,gyro_x,gyro_y,gyro_z,temperature;} bsp_imu_data_t;
static bool s_ready=true,s_enabled=true;
static int s_dev,failed;
static int xy_sign=1;
#define BOARD_IMU_XY_SIGN xy_sign
static int qmi8658_read_sensor_data(int *dev,qmi8658_data_t *p){
    (void)dev;if(failed)return -3;
    *p=(qmi8658_data_t){700,-300,1000,12,-24,36,28};return 0;
}
'''
        harness += source[start:end] + r'''
int main(void){
    bsp_imu_data_t s;
    for(int sign=1;sign>=-1;sign-=2){
        xy_sign=sign;assert(bsp_imu_read(&s)==0);
        assert(fabsf(s.accel_x-.7f*sign)<.0001f);
        assert(fabsf(s.accel_y+.3f*sign)<.0001f);
        assert(s.accel_z==1&&s.gyro_x==12*sign&&s.gyro_y==-24*sign);
        assert(s.gyro_z==36&&s.temperature==28);
    }
    assert(bsp_imu_read(NULL)==ESP_ERR_INVALID_ARG);
    s_ready=false;assert(bsp_imu_read(&s)==ESP_ERR_INVALID_STATE);s_ready=true;
    s_enabled=false;assert(bsp_imu_read(&s)==ESP_ERR_INVALID_STATE);s_enabled=true;
    failed=1;assert(bsp_imu_read(&s)==-3);
    return 0;
}
'''
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            folder = Path(folder)
            c = folder / "test.c"; exe = folder / "test.exe"
            c.write_text(harness, encoding="utf-8")
            command = [cc] + (["cc"] if Path(cc).stem == "zig" else [])
            subprocess.run(command + ["-std=c11", "-O2", "-UNDEBUG", str(c), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
