#!/usr/bin/env python3
"""一条命令增量构建并通过 BLE 升级；不调用串口烧录或素材擦除。

python tools/ble_update.py
python tools/ble_update.py --skip-build --address AA:BB:CC:DD:EE:FF
python tools/ble_update.py --scan
"""
import argparse
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent


def main(argv=None):
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--skip-build', action='store_true', help='仅推送已有签名产物')
    parser.add_argument('--address', help='设备 BLE 地址；省略时要求扫描结果唯一')
    parser.add_argument('--scan', action='store_true', help='只扫描，不构建、不写设备')
    args = parser.parse_args(argv)
    push = [sys.executable, '-X', 'utf8', str(ROOT / 'tools/ota_push.py')]
    try:
        if args.scan:
            subprocess.run(push + ['--scan'], cwd=ROOT, check=True)
            return 0
        if not args.skip_build:
            wrapper = ROOT / 'build_utf8.bat'
            if not wrapper.is_file():
                raise FileNotFoundError(f'缺少本机构建入口：{wrapper}')
            subprocess.run(['cmd', '/c', str(wrapper), 'build'], cwd=ROOT, check=True)
        image = ROOT / 'build/eebadge.bin'
        if not image.is_file():
            raise FileNotFoundError(f'签名固件不存在：{image}')
        print('请保持设备在「升级与传图」页。仅更新非运行固件槽及启动选择，不修改素材分区。', flush=True)
        command = push + [str(image)]
        if args.address:
            command += ['--address', args.address]
        subprocess.run(command, cwd=ROOT, check=True)
        return 0
    except subprocess.CalledProcessError as exc:
        print(f'操作失败（退出码 {exc.returncode}），已停止，不自动重试。', file=sys.stderr)
        return exc.returncode
    except (OSError, KeyboardInterrupt) as exc:
        print(f'已停止：{exc}', file=sys.stderr)
        return 130 if isinstance(exc, KeyboardInterrupt) else 1


if __name__ == '__main__':
    raise SystemExit(main())
