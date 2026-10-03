"""Run the BSP status reader against XPowersLib's real register callback API.

Requires a host C++ compiler (CXX, or MSVC on Windows). No board is accessed.
"""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from contextlib import nullcontext

ESP32 = Path(__file__).resolve().parents[2]


def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


class PmicStatusTest(unittest.TestCase):
    def test_vindpm_and_failed_reads_do_not_generate_usb_edges(self):
        source = (ESP32 / "components/bsp_eebadge/bsp_pmic.cpp").read_text(encoding="utf-8")
        build_dir = os.environ.get("PMIC_TEST_BUILD_DIR")
        with nullcontext(build_dir) if build_dir else tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            folder.mkdir(parents=True, exist_ok=True)
            (folder / "esp_err.h").write_text(
                "typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n"
                "#define ESP_ERR_INVALID_ARG 1\n#define ESP_ERR_INVALID_STATE 2\n",
                encoding="utf-8")
            harness = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#define ESP_IDF_VERSION_VAL(a,b,c) 0
#define __attribute__(x)
#include "XPowersAXP2101.hpp"
#include "bsp_pmic.h"
// The upstream interface declares these without definitions; MSVC emits its base vtable.
void XPowersLibInterface::setProtectedChannel(uint8_t) {}
void XPowersLibInterface::setUnprotectChannel(uint8_t) {}
bool XPowersLibInterface::getProtectedChannel(uint8_t) { return false; }
bool XPowersLibInterface::isChannelAvailable(uint8_t) { return false; }
uint16_t XPowersLibInterface::getVbusVoltage() { return 0; }
#define ESP_RETURN_ON_FALSE(condition, error, ...) do { if (!(condition)) return error; } while (0)
#define ESP_LOGI(...)
static uint8_t registers[256];
static int fail_reg = -1;
static int read_reg(uint8_t, uint8_t reg, uint8_t *data, uint8_t len) {
    if (fail_reg >= reg && fail_reg < reg + len) return -1;
    memcpy(data, registers + reg, len);
    return 0;
}
static int write_reg(uint8_t, uint8_t, uint8_t *, uint8_t) { return 0; }
static XPowersAXP2101 s_pmu(0x34, read_reg, write_reg);
static bool s_ready = true;
'''
            harness += function(source, "static bsp_pmic_charge_state_t translate_charge_state(")
            harness += "\n" + function(source, 'extern "C" esp_err_t bsp_pmic_get_status(')
            harness += r'''
int main() {
    int failures = 0;
    auto check = [&](bool ok, const char *name) {
        printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
        failures += !ok;
    };
    registers[0] = 0x28; // VBUS good and battery present
    registers[1] = 0x23; // charging, constant voltage
    registers[0xA4] = 100;
    bsp_pmic_status_t status = {};
    check(bsp_pmic_get_status(&status) == ESP_OK && status.vbus_present && status.charging,
          "USB connected while charging");
    registers[1] = 0x2B; // same charging state with VINDPM active
    check(bsp_pmic_get_status(&status) == ESP_OK && status.vbus_present && status.charging,
          "VINDPM must not masquerade as unplug");
    registers[1] = 0x04; // full, standby
    check(bsp_pmic_get_status(&status) == ESP_OK && status.vbus_present && !status.charging
          && status.charge_state == BSP_PMIC_CHARGE_DONE, "full remains plugged in");
    registers[0] = 0x08;
    registers[1] = 0x40;
    check(bsp_pmic_get_status(&status) == ESP_OK && !status.vbus_present && !status.charging,
          "physical VBUS removal still propagates");
    for (int reg = 0; reg <= 1; ++reg) {
        fail_reg = reg;
        bsp_pmic_status_t before = status;
        check(bsp_pmic_get_status(&status) != ESP_OK && memcmp(&status, &before, sizeof(status)) == 0,
              reg == 0 ? "status00 failure preserves snapshot" : "status01 failure preserves snapshot");
    }
    return failures ? 1 : 0;
}
'''
            cpp = folder / "test.cpp"
            cpp.write_text(harness, encoding="utf-8")
            includes = [folder, ESP32 / "managed_components/cube32esp__xpowerslib/src",
                        ESP32 / "components/bsp_eebadge/include"]
            exe = folder / "test.exe"
            compiler = os.environ.get("CXX") or shutil.which("g++")
            if compiler:
                command = [compiler, "-std=c++17", str(cpp), "-o", str(exe)]
                command += ["-I" + str(path) for path in includes]
            else:
                vswhere = Path(os.environ.get("ProgramFiles(x86)", "C:/Program Files (x86)")) / "Microsoft Visual Studio/Installer/vswhere.exe"
                vs = subprocess.check_output([str(vswhere), "-latest", "-products", "*", "-requires",
                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"], text=True).strip()
                build = folder / "build.cmd"
                build.write_text('@call "' + vs + '\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
                    + 'cl /nologo /EHsc /std:c++17 /utf-8 ' + ' '.join('/I"' + str(p) + '"' for p in includes)
                    + ' "' + str(cpp) + '" /Fe:"' + str(exe) + '"\n', encoding="utf-8")
                command = ["cmd", "/c", str(build)]
            result = subprocess.run(command, cwd=folder, capture_output=True, text=True, errors="replace")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
