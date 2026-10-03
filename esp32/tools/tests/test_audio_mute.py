"""Exercise the production BSP volume function with a codec substitute."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class AudioMuteTests(unittest.TestCase):
    def test_zero_mutes_and_positive_volume_restores_output(self):
        cc = os.environ.get("TINYRT_CC")
        if not cc:
            self.skipTest("set TINYRT_CC to a C compiler")
        source = (ROOT / "components/bsp_eebadge/bsp_audio.c").read_text(encoding="utf-8")
        start = source.index("esp_err_t bsp_audio_set_volume(int volume_percent)")
        end = source.index("\nesp_err_t bsp_audio_set_mic_gain", start)
        harness = r'''
#include <assert.h>
#include <stdbool.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG -2
#define ESP_ERR_INVALID_STATE -3
#define ESP_CODEC_DEV_OK 0
#define ESP_RETURN_ON_FALSE(c,e,...) do { if(!(c)) return e; } while(0)
static void *s_dev=(void*)1;
static int volume, muted, calls, fail_mute, fail_volume;
static int esp_codec_dev_set_out_vol(void *dev,int v) {
    assert(dev); calls++; if(fail_volume) return -1; volume=v; return 0;
}
static int esp_codec_dev_set_out_mute(void *dev,bool m) {
    assert(dev); calls++; if(fail_mute) return -1; muted=m; return 0;
}
'''
        harness += source[start:end] + r'''
int main(void) {
    assert(bsp_audio_set_volume(0)==ESP_OK && muted);
    assert(bsp_audio_set_volume(37)==ESP_OK && !muted && volume==37);
    assert(bsp_audio_set_volume(0)==ESP_OK && muted);
    fail_mute=1; assert(bsp_audio_set_volume(37)==ESP_FAIL && muted);
    fail_mute=0; fail_volume=1;
    assert(bsp_audio_set_volume(37)==ESP_FAIL && muted);
    fail_volume=0; int before=calls;
    assert(bsp_audio_set_volume(-1)==ESP_ERR_INVALID_ARG);
    assert(bsp_audio_set_volume(101)==ESP_ERR_INVALID_ARG && calls==before);
    s_dev=0; assert(bsp_audio_set_volume(0)==ESP_ERR_INVALID_STATE);
    return 0;
}
'''
        output = ROOT.parent / "tmp/audio-mute-tests"
        output.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=output) as folder:
            path = Path(folder)
            (path / "test.c").write_text(harness, encoding="utf-8")
            command = [cc] + (["cc"] if Path(cc).stem == "zig" else [])
            subprocess.run(command + ["-std=c11", str(path / "test.c"), "-o", str(path / "test.exe")], check=True)
            subprocess.run([str(path / "test.exe")], check=True)


if __name__ == "__main__":
    unittest.main()
