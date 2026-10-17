#!/usr/bin/env python3
"""素材（自定义图片 / GIF）：编码、USB/BLE 推送、打包分区镜像、串口烧录。

    # 最常用：直接推图片或 GIF（自动编码成 EEGF bank 再推）；设备先打开“图片传输”
    python tools/cli/assets.py push photo.png --name sunset
    python tools/cli/assets.py push cat.gif --name cat --transport usb --port COM12

    python tools/cli/assets.py encode photo.png build/photo.bank     # 只编码
    python tools/cli/assets.py push build/photo.bank --name sunset    # 推已编码的 bank
    python tools/cli/assets.py pack --out build/assets.bin --image a.png --anim b.gif
    python tools/cli/assets.py flash --chip esp32s31 --port COM11 build/assets.bin
    python tools/cli/assets.py flash --chip esp32s31 --port COM11 --erase   # 清空素材目录

push 同名不会覆盖而是追加；--erase 会先清空设备上全部素材。编码需要 Pillow 与
NumPy，当前 Python 没有时自动改用 ESP-IDF 的 Python。
"""
from pathlib import Path
import subprocess
import sys

import _common

IMAGE_SUFFIXES = {'.png', '.jpg', '.jpeg', '.bmp', '.gif', '.webp'}
COMMANDS = ('encode', 'push', 'pack', 'flash')


def encode(argv):
    try:
        import bank_from_file
    except ImportError:
        python = _common.tool_python()
        return subprocess.call([python, '-X', 'utf8', str(_common.INTERNAL / 'bank_from_file.py'), *argv])
    return _common.run_module_main(bank_from_file, argv, 'assets.py encode')


def split_item(item):
    """Return (path, suffix) for "path", "path:name" or "path:name:kind" (Windows drives allowed)."""
    if Path(item).exists():
        return item, ''
    for count in (1, 2):
        parts = item.rsplit(':', count)
        if len(parts) == count + 1 and Path(parts[0]).exists():
            return parts[0], ':' + ':'.join(parts[1:])
    return item, ''


def push(argv):
    """Encode raw images first, then hand banks to the BLE pusher."""
    converted = []
    out_dir = _common.ESP32 / 'build' / 'assets'
    for item in argv:
        path, suffix = (item, '') if item.startswith('-') else split_item(item)
        source = Path(path)
        if not item.startswith('-') and source.suffix.lower() in IMAGE_SUFFIXES and source.is_file():
            out_dir.mkdir(parents=True, exist_ok=True)
            bank = out_dir / (source.stem + '.bank')
            print(f'编码 {source} -> {bank}', flush=True)
            if encode([str(source), str(bank)]):
                raise SystemExit('编码失败，未推送。')
            if not suffix and '--kind' not in argv and source.suffix.lower() == '.gif':
                if '--name' in argv:
                    converted += ['--kind', 'anim']  # 单个 bank 配 --name 时用 --kind 指定
                else:
                    suffix = '::anim'
            item = str(bank) + suffix
        converted.append(item)
    import assets_push
    return _common.run_module_main(assets_push, converted, 'assets.py push')


def pack(argv):
    import pack_assets
    return _common.run_module_main(pack_assets, argv, 'assets.py pack')


def flash(argv):
    import flash_assets
    if '--python' not in argv:
        argv = ['--python', _common.tool_python(), *argv]
    return flash_assets.main(argv) or 0


def main(argv=None):
    _common.utf8_console()
    argv = list(sys.argv[1:] if argv is None else argv)
    if not argv or argv[0] in ('-h', '--help') or argv[0] not in COMMANDS:
        print(__doc__)
        return 0 if argv and argv[0] in ('-h', '--help') else 2
    return {'encode': encode, 'push': push, 'pack': pack, 'flash': flash}[argv[0]](argv[1:])


if __name__ == '__main__':
    sys.exit(main())
