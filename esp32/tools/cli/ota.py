#!/usr/bin/env python3
"""固件 OTA：可选先构建，再通过 BLE、USB 或 Wi-Fi 推送签名固件。

设备先打开“固件升级”；USB 与蓝牙同时待命。给出镜像路径时不构建。

    python tools/cli/ota.py                          # 增量构建 S31，自动选择 USB/BLE
    python tools/cli/ota.py --transport ble --info --pair  # 在设置配对页完成首次配对
    python tools/cli/ota.py --transport usb --port COM11
    python tools/cli/ota.py --transport wifi --port COM9  # USB 获取凭据，镜像经局域网推送
    python tools/cli/ota.py build/magie.bin --address AA:BB:CC:DD:EE:FF
    python tools/cli/ota.py --scan                   # 只扫描
    python tools/cli/ota.py --info [--transport usb --port COM11]   # 查询版本
    python tools/cli/ota.py --dev                    # 开发固件（EEDB 调试桥，build-s31-dev/）

推送前核对镜像版本：不带 --dev 拒绝 -dev 镜像，带 --dev 拒绝发布镜像。
"""
import argparse
import sys

import _common


def main(argv=None):
    _common.utf8_console()
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('image', nargs='?', help='签名固件 .bin；省略时使用 --target 的构建产物')
    _common.add_target(ap)
    _common.add_dev(ap)
    ap.add_argument('--skip-build', action='store_true', help='不构建，直接推送已有 magie.bin')
    ap.add_argument('--transport', choices=('auto', 'ble', 'usb', 'wifi'), default='auto', help='传输通道（默认 auto）')
    ap.add_argument('--host', help='已通过 wifi.py --offer 获取的设备 IPv4 地址')
    ap.add_argument('--port', help='USB 串口；默认按 VID/PID 查找')
    ap.add_argument('--address', help='BLE 地址，多台设备时指定')
    ap.add_argument('--pair', action='store_true', help='首次连接先配对')
    ap.add_argument('--chunk', type=int, help='BLE 分片字节数')
    ap.add_argument('--scan', action='store_true', help='只扫描 BLE 设备')
    ap.add_argument('--info', action='store_true', help='查询设备版本，不升级')
    args = ap.parse_args(argv)

    if args.transport == 'wifi':
        if bool(args.host) == bool(args.port) or args.address or args.chunk is not None or args.scan or args.info or args.pair:
            ap.error('Wi-Fi 固件升级需要 --port，已有独立 USB 凭据时可用 --host')
        from ipaddress import IPv4Address, AddressValueError
        try:
            if args.host: IPv4Address(args.host)
        except AddressValueError:
            ap.error('--host 需要设备 IPv4 地址')
    elif args.host:
        ap.error('--host 需要 --transport wifi')
    image = args.image
    if not image and not (args.scan or args.info):
        directory = _common.build_dir(args.target, args.dev) if args.skip_build else _common.build_firmware(args.target, args.dev)
        image = str(directory / 'magie.bin')
    if image:
        _common.check_profile(_common.image_version(image), args.dev, image)
    forwarded = [image] if image else []
    forwarded += ['--transport', args.transport]
    for flag, value in (('--port', args.port), ('--address', args.address), ('--chunk', args.chunk), ('--host', args.host)):
        if value is not None:
            forwarded += [flag, str(value)]
    forwarded += [flag for flag, on in (('--pair', args.pair), ('--scan', args.scan), ('--info', args.info)) if on]
    import ota_push
    return _common.run_module_main(ota_push, forwarded, 'ota.py')


if __name__ == '__main__':
    sys.exit(main())
