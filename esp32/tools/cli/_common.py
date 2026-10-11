"""Shared helpers for the four user-facing scripts in tools/cli/.

Implementation modules live in tools/internal/ (protocols, encoders, installers);
this file only locates them, picks build directories and runs the ESP-IDF build.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys

TOOLS = Path(__file__).resolve().parents[1]
ESP32 = TOOLS.parent
INTERNAL = TOOLS / 'internal'
SDK = ESP32 / 'tinyrt-sdk'
if str(INTERNAL) not in sys.path:
    sys.path.insert(0, str(INTERNAL))

# 目标板 -> 独立构建目录。首次配置（含 S31 的 AOT 信任参数）见 docs/boards/s31-v2.md。
TARGETS = {'s31': ('esp32s31', 'build-s31-v2'), 's3': ('esp32s3', 'build')}
IDF_PYTHON = Path('C:/Espressif/tools/python/v6.1/venv/Scripts/python.exe')


def utf8_console():
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, 'reconfigure'):
            stream.reconfigure(encoding='utf-8')


def add_target(parser):
    parser.add_argument('--target', choices=sorted(TARGETS), default='s31',
                        help='目标板（默认 s31）；决定构建目录 build-s31-v2/ 或 build/')


def build_dir(target):
    return ESP32 / TARGETS[target][1]


def build_firmware(target):
    """Incremental build of an already configured build directory."""
    directory = build_dir(target)
    if not (directory / 'CMakeCache.txt').is_file():
        raise SystemExit(f'{directory.name}/ 尚未配置。首次构建参数见 README“构建 / 烧录”和 docs/boards/s31-v2.md。')
    helper = ESP32 / 'build_utf8.bat'
    if os.name != 'nt' or not helper.is_file():
        raise SystemExit('一键构建需要 Windows 和 esp32/build_utf8.bat；可先自行构建再加 --skip-build。')
    command = ['cmd', '/c', str(helper), '-B', directory.name, 'build']
    print('+ ' + ' '.join(command), flush=True)
    if subprocess.call(command, cwd=ESP32):
        raise SystemExit('构建失败，未写入设备。')
    return directory


def tool_python(explicit=None):
    """Python used for esptool / image encoding: explicit, then ESP-IDF venv, then current."""
    if explicit:
        return explicit
    return str(IDF_PYTHON) if IDF_PYTHON.is_file() else sys.executable


def run_module_main(module, argv, prog):
    """Call a legacy argparse main() that reads sys.argv."""
    saved = sys.argv
    sys.argv = [prog, *argv]
    try:
        return module.main() or 0
    finally:
        sys.argv = saved


def which(name, env):
    return os.environ.get(env) or shutil.which(name)
