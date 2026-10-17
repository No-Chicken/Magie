#!/usr/bin/env python3
"""应用：构建打包、USB/BLE 安装、蓝牙查询与卸载。设备先在“应用大厅”点末尾“添加”卡。

    # 安装现成的签名包（蓝牙首次使用先在 设置 → 蓝牙配对 完成配对）
    python tools/cli/app.py path/to/app.trpkg
    python tools/cli/app.py path/to/app.trpkg --address AA:BB:CC:DD:EE:FF
    python tools/cli/app.py --scan

    # 从源码构建 + 打包 AOT 开发包，加 --install 直接安装
    python tools/cli/app.py build tinyrt-sdk/examples/flappy --install
    python tools/cli/app.py build tinyrt-sdk/examples/wave_sim --target s3 --install

    # 管理（转交 SDK 安装器）：list / storage / runtime / info / query / uninstall / quarantine
    python tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF list
    python tools/cli/app.py manage --address AA:BB:CC:DD:EE:FF uninstall --app-id demo.wave-sim

build 需要 zig（PATH 或环境变量 ZIG）与该目标固定版本的 wamrc（SDK 默认缓存，或环境变量
TINYRT_WAMRC_S31 / TINYRT_WAMRC_S3）。--define NAME=VALUE 只作用于本次构建副本，不改 app.json。
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

import _common

AOT_TARGET = {'s31': 'esp32s31', 's3': 'esp32s3'}


def build(argv):
    ap = argparse.ArgumentParser(prog='app.py build', description='构建并打包 AOT 开发包（公开开发钥，仅测试设备）')
    ap.add_argument('app', type=Path, help='应用目录（含 app.json）')
    _common.add_target(ap)
    ap.add_argument('--define', action='append', default=[], metavar='NAME=VALUE', help='追加到 app.json defines，可重复')
    ap.add_argument('--install', action='store_true', help='打包后立即安装（默认自动识别 USB，否则 BLE）')
    ap.add_argument('--address', help='安装时的 BLE 地址')
    ap.add_argument('--transport', choices=('auto','ble','usb'), default='auto')
    ap.add_argument('--port', help='安装时的 USB 串口')
    args = ap.parse_args(argv)

    source = args.app.resolve()
    manifest = json.loads((source / 'app.json').read_text(encoding='utf-8'))
    zig = _common.which('zig', 'ZIG')
    if not zig:
        raise SystemExit('找不到 zig：加入 PATH 或设置环境变量 ZIG')
    for item in args.define:
        name, sep, value = item.partition('=')
        if not sep or not name:
            raise SystemExit(f'--define 需要 NAME=VALUE：{item}')
        manifest.setdefault('defines', {})[name] = int(value) if value.lstrip('-').isdigit() else value
    # 在 SDK build/ 下的副本中构建，正式 app.json 不变。
    out = _common.SDK / 'build' / f'{source.name}-{args.target}'
    out.mkdir(parents=True, exist_ok=True)
    names = {*manifest['sources'], *(p.name for p in source.glob('*.h')),
             *(n for n in (manifest.get('cover'), manifest.get('assets')) if n)}
    for name in names:
        shutil.copy2(source / name, out / name)
    (out / 'app.json').write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')

    tinyrt = [sys.executable, '-X', 'utf8', 'tools/tinyrt.py']
    steps = [tinyrt + ['build', str(out), '--cc', zig],
             tinyrt + ['pack', str(out), '--aot', '--development-key', '--target', AOT_TARGET[args.target]]]
    wamrc = os.environ.get(f'TINYRT_WAMRC_{args.target.upper()}')
    if wamrc:
        steps[1] += ['--wamrc', wamrc]
    package = out / 'build' / (manifest['app_id'] + '.trpkg')
    steps.append(tinyrt + ['validate', str(package), '--development-key'])
    for cmd in steps:
        print('+ ' + ' '.join(cmd), flush=True)
        if subprocess.call(cmd, cwd=_common.SDK):
            raise SystemExit('构建/打包失败。')
    print(f'\n应用包：{package}（v{manifest["version"]}，{AOT_TARGET[args.target]}）')
    if args.install:
        input('请在吧唧“应用大厅”点末尾“添加”卡，停在等待页后按回车继续…')
        return install([str(package), '--transport', args.transport] +
                       (['--address', args.address] if args.address else []) +
                       (['--port', args.port] if args.port else []))
    return 0


def install(argv):
    import apps_push
    return apps_push.main(argv)


def manage(argv):
    import tinyrt_push
    return _common.run_module_main(tinyrt_push, argv, 'app.py manage')


def main(argv=None):
    _common.utf8_console()
    argv = list(sys.argv[1:] if argv is None else argv)
    if not argv or argv[0] in ('-h', '--help'):
        print(__doc__)
        return 0 if argv else 2
    if argv[0] == 'build':
        return build(argv[1:])
    if argv[0] == 'manage':
        return manage(argv[1:])
    if argv[0] == 'install':
        argv = argv[1:]
    return install(argv)


if __name__ == '__main__':
    sys.exit(main())
