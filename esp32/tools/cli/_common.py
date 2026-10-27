"""Shared helpers for the four user-facing scripts in tools/cli/.

Implementation modules live in tools/internal/ (protocols, encoders, installers);
this file only locates them, picks build directories and runs the ESP-IDF build.
"""
import json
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


def add_dev(parser):
    parser.add_argument('--dev', action='store_true',
                        help='开发固件：带 EEDB 调试桥，构建在 build-s31-dev/，版本号带 -dev；只给测试板')


# 开发固件只在独立目录构建（-DEEBADGE_DEV=ON 叠加 sdkconfig.dev），发布目录永远不打开调试桥。
DEV_DIRS = {'s31': 'build-s31-dev'}
# 首次配置开发目录时从同目标的发布目录沿用的信任与 AOT 参数。
TRUST_CACHE_KEYS = ('TINYRT_ALLOW_DEVELOPMENT_KEY', 'TINYRT_TRUST_MANIFEST', 'TINYRT_TRUSTED_PUBLIC_KEY',
                    'TINYRT_TRUSTED_KEY_ID', 'TINYRT_TRUSTED_APP_PREFIX', 'TINYRT_AOT_PROVENANCE',
                    'TINYRT_AOT_RELEASE_PROFILE')


def build_dir(target, dev=False):
    if not dev:
        return ESP32 / TARGETS[target][1]
    if target not in DEV_DIRS:
        raise SystemExit('开发固件（EEDB）只支持 S31。')
    return ESP32 / DEV_DIRS[target]


def idf(args):
    helper = TOOLS / 'dev' / 'idf.cmd'
    if os.name != 'nt':
        raise SystemExit('一键构建需要 Windows（tools/dev/idf.cmd）；可先自行构建再加 --skip-build。')
    command = ['cmd', '/c', str(helper), *args]
    print('+ ' + ' '.join(command), flush=True)
    return subprocess.call(command, cwd=ESP32)


def configure_dev(target):
    """首次配置开发目录：沿用发布目录的信任参数，再加 -DEEBADGE_DEV=ON。"""
    release_cache = build_dir(target) / 'CMakeCache.txt'
    if not release_cache.is_file():
        raise SystemExit(f'先配置发布目录 {TARGETS[target][1]}/，开发目录沿用它的信任参数。')
    defines = []
    for line in release_cache.read_text(encoding='utf-8', errors='replace').splitlines():
        key, sep, value = line.partition('=')
        name = key.split(':', 1)[0]
        if sep and name in TRUST_CACHE_KEYS and value:
            defines.append(f'-D{name}={value}')
    directory = build_dir(target, True).name
    if idf(['-B', directory, f'-DIDF_TARGET={TARGETS[target][0]}', f'-DSDKCONFIG={directory}/sdkconfig',
            '-DEEBADGE_DEV=ON', *defines, 'reconfigure']):
        raise SystemExit('开发目录配置失败。')


def check_profile(version, dev, source):
    """开发与发布镜像不能混推：版本号以 -dev 结尾才是开发固件。"""
    if dev != version.endswith('-dev'):
        want = '开发固件（-dev）' if dev else '发布固件'
        raise SystemExit(f'{source} 的版本 {version!r} 不是{want}；开发固件请用 --dev，发布固件不要加。')


def build_profile(directory):
    path = directory / 'project_description.json'
    if not path.is_file():
        raise SystemExit(f'{directory.name}/ 没有 project_description.json，请先构建')
    return json.loads(path.read_text(encoding='utf-8')).get('project_version', '')


def image_version(path):
    """esp_app_desc_t 紧跟第一个段头：镜像偏移 0x20 处是魔数，版本字符串在 0x30。"""
    data = Path(path).read_bytes()[:0x50]
    if len(data) < 0x50 or data[0x20:0x24] != bytes.fromhex('3254cdab'):
        raise SystemExit(f'{path}: 不是 ESP-IDF 应用镜像')
    return data[0x30:0x50].split(b'\0', 1)[0].decode('ascii', 'replace')


def build_firmware(target, dev=False):
    """Incremental build of a configured build directory; the dev directory configures itself once."""
    directory = build_dir(target, dev)
    if not (directory / 'CMakeCache.txt').is_file():
        if not dev:
            raise SystemExit(f'{directory.name}/ 尚未配置。首次构建参数见 esp32/README.md“构建与烧录”和 docs/boards/s31-v2.md。')
        configure_dev(target)
    if idf(['-B', directory.name, 'build']):
        raise SystemExit('构建失败，未写入设备。')
    check_profile(build_profile(directory), dev, directory.name)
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
