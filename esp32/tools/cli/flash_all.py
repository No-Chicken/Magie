#!/usr/bin/env python3
"""全烧录（测试板）：可选先构建，再写 bootloader + 分区表 + otadata + 固件，可选素材。

文件、偏移和芯片全部来自构建目录的 flasher_args.json，S31（build-s31-v2/）与
S3（build/）共用一个入口。只写构建列出的区域：应用包库、应用存档、系统 NVS
（配对）和素材分区保持不变，除非给了 --assets 或 --erase-all。写 flash 是有意的
设备操作。

    python tools/cli/flash_all.py --port COM11                 # 增量构建后全烧录 S31
    python tools/cli/flash_all.py --port COM11 --skip-build    # 直接烧已有产物
    python tools/cli/flash_all.py --target s3 --port COM12
    python tools/cli/flash_all.py --port COM11 --assets build/assets.bin
    python tools/cli/flash_all.py --port COM11 --before no-reset   # S31 先按住 BOOT 上电
    python tools/cli/flash_all.py --port COM11 --dev           # 开发固件（EEDB 调试桥，build-s31-dev/）

不带 --dev 时拒绝烧录 -dev 镜像，带 --dev 时拒绝发布镜像。
"""
import argparse
import json
from pathlib import Path
import subprocess
import sys

import _common


def main(argv=None):
    _common.utf8_console()
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    _common.add_target(ap)
    _common.add_dev(ap)
    ap.add_argument('--port', required=True, help='串口，例如 COM11')
    ap.add_argument('--skip-build', action='store_true', help='不构建，直接烧录已有产物')
    ap.add_argument('--build-dir', help='覆盖构建目录（默认按 --target）')
    ap.add_argument('--baud', help='默认 S31 为 115200（板级说明），其它 921600')
    ap.add_argument('--before', help='esptool 复位方式；默认取 flasher_args.json')
    ap.add_argument('--assets', help='pack 生成的 EEAS 素材镜像，固件之后写入（magic 最后落地）')
    ap.add_argument('--erase-all', action='store_true', help='先整片擦除：清空应用、配对、设置和素材')
    ap.add_argument('--python', help='带 esptool 的 Python；默认 ESP-IDF venv')
    ap.add_argument('--dry-run', action='store_true', help='只打印命令')
    args = ap.parse_args(argv)

    if args.build_dir:
        build = Path(args.build_dir).resolve()
    elif args.skip_build or args.dry_run:
        build = _common.build_dir(args.target, args.dev)
    else:
        build = _common.build_firmware(args.target, args.dev)
    _common.check_profile(_common.build_profile(build), args.dev, build.name)
    meta_path = build / 'flasher_args.json'
    if not meta_path.is_file():
        raise SystemExit(f'{build}: 没有 flasher_args.json，请先构建')
    meta = json.loads(meta_path.read_text(encoding='utf-8'))
    extra = meta.get('extra_esptool_args', {})
    chip = extra.get('chip')
    if not chip:
        raise SystemExit('flasher_args.json 缺少 chip')
    files = sorted(meta['flash_files'].items(), key=lambda item: int(item[0], 0))
    for offset, rel in files:
        if not (build / rel).is_file():
            raise SystemExit(f'缺少 {rel}（{offset}），请重新构建')

    python = _common.tool_python(args.python)
    baud = args.baud or ('115200' if chip == 'esp32s31' else '921600')
    base = [python, '-m', 'esptool', '--chip', chip, '--port', args.port, '--baud', baud,
            '--before', (args.before or extra.get('before', 'default-reset')).replace('_', '-')]
    if extra.get('stub') is False:
        base.append('--no-stub')
    steps = []
    if args.erase_all:
        steps.append(base + ['--after', 'no-reset', 'erase-flash'])
    write = base + ['--after', extra.get('after', 'hard-reset').replace('_', '-'), 'write-flash',
                    *meta.get('write_flash_args', [])]
    for offset, rel in files:
        write += [offset, str(build / rel)]
    steps.append(write)

    print(f'构建目录: {build}\n芯片: {chip}\n串口: {args.port}')
    for offset, rel in files:
        print(f'  {offset:>9}  {rel}')
    for cmd in steps:
        print('+ ' + ' '.join(cmd), flush=True)
        if not args.dry_run and subprocess.call(cmd):
            return 1

    if args.assets:
        import flash_assets
        table = meta.get('partition-table', {}).get('file')
        assets_args = ['--chip', chip, '--port', args.port, '--baud', baud, '--python', python]
        if table:
            assets_args += ['--partition-table', str(build / table)]
        assets_args.append(args.assets)
        print('+ flash_assets ' + ' '.join(assets_args), flush=True)
        if not args.dry_run:
            return flash_assets.main(assets_args) or 0
    return 0


if __name__ == '__main__':
    sys.exit(main())
