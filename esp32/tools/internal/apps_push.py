#!/usr/bin/env python3
"""Send an application package after opening App Hall > + on the badge."""
import argparse
import asyncio
from pathlib import Path
import re
import sys

import tinyrt_push as client


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', nargs='?', help='signed .trpkg / .pkg file')
    parser.add_argument('--address', help='badge Bluetooth address; optional if exactly one is found')
    parser.add_argument('--scan', action='store_true', help='list nearby badges without installing')
    pairing = parser.add_mutually_exclusive_group()
    pairing.add_argument('--pair', dest='pair', action='store_true', help='pair before transfer (default)')
    pairing.add_argument('--no-pair', dest='pair', action='store_false', help='use an existing system pairing')
    parser.set_defaults(pair=True, command='install')
    parser.add_argument('--pin', help='six-digit display PIN; normally entered interactively when requested')
    parser.add_argument('--timeout', type=float, default=30)
    parser.add_argument('--fragment', type=int, default=20, help='BLE write size; 20 supports MTU 23')
    parser.add_argument('--transport',choices=('auto','ble','usb'),default='auto')
    parser.add_argument('--port',help='USB 串口')
    args = parser.parse_args(argv)
    if not args.scan and not args.package:
        parser.error('package is required unless --scan is used')
    if args.pin is not None and not re.fullmatch(r'[0-9]{6}', args.pin):
        parser.error('--pin must contain six digits')
    if args.timeout <= 0 or args.fragment < 1:
        parser.error('--timeout and --fragment must be positive')
    return args


def choose_address(devices):
    if not devices:
        raise RuntimeError('未发现吧唧，请在设备“应用大厅”点击＋，保持在等待传输页面。')
    if len(devices) != 1:
        choices = ', '.join(f"{d.get('name') or 'Badge'} ({d['address']})" for d in devices)
        raise RuntimeError(f'发现多个设备，请用 --address 指定目标：{choices}')
    return devices[0]['address']


async def select_address(address):
    if address:
        return address
    from bleak import BleakScanner
    found = await BleakScanner.discover(timeout=5, return_adv=True)
    return choose_address([
        {'address':device.address, 'name':device.name}
        for device, advert in found.values()
        if client.protocol.SVC in [value.lower() for value in (advert.service_uuids or [])]
    ])


async def send(args):
    from ota_transport import resolve_transport, USBApplicationLink
    if not args.scan:
        data=Path(args.package).read_bytes()
        client.protocol.package_info(data)
    args.transport,args.port=await asyncio.to_thread(resolve_transport,args.transport,args.port,args.address,scan=args.scan)
    if args.transport=='usb' and not args.scan:
        result=await client.protocol.install(lambda:USBApplicationLink(args.port),data,
            lambda count,total:print(f'已传 {count}/{total} 字节',flush=True))
        print('设备已确认安装：'+result)
        return
    if not args.scan:
        # Fail locally before scanning or pairing. The badge independently checks
        # the signature, authorization and package contents before committing.
        args.address = await select_address(args.address)
        print(f'发送至 {args.address}；请保持吧唧接收页面打开。', flush=True)
    await client.run(args)


def main(argv=None):
    try:
        asyncio.run(send(parse_args(argv)))
        return 0
    except (Exception, KeyboardInterrupt) as error:
        print(f'安装未完成：{error}', file=sys.stderr)
        return 130 if isinstance(error, KeyboardInterrupt) else 1


if __name__ == '__main__':
    raise SystemExit(main())
