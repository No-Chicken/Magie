#!/usr/bin/env python3
"""Push a signed firmware image to Magie over BLE, USB or Wi-Fi.

The device side is components/ble_ota (GATT server) plus components/svc/svc_ota.c
(flash writer). The protocol half of this script lives in ble_ota_proto.py, which
tools/internal/assets_push.py shares -- both push over the same channel and differ only in
the payload and the target byte. Constants live there, once, because they must
match components/ble_ota/include/ble_ota.h byte for byte.

Transfer model: firmware goes out as 32 KB blocks. Within a block the packets
are write commands (no response) sent back to back; at the end of each block a
VERIFY on the control characteristic carries the block's length and CRC32, and
the device only commits the block to flash once both match. A mismatch means a
packet was dropped -- the device keeps its state untouched and the block is
simply sent again. See the "流控" section of ble_ota.h for why it is built this
way rather than acknowledging every packet.

BLE requires `bleak`; USB requires `pyserial`.
Current firmware requires the same authenticated OS bond as application installs.
Add --pair once to enter the badge's six-digit code; later transfers reuse the
bond. See the security note in ble_ota_proto.py.

Usage:
    # the device must be sitting on Menu -> Firmware Upgrade,
    # which is what opens the BLE channel
    python tools/cli/ota.py build/magie.bin

    # first connection: open Settings -> Bluetooth pairing, pair, then return
    python tools/cli/ota.py --transport ble --info --pair

    # a specific device, when more than one badge is in range
    python tools/cli/ota.py build/magie.bin --address AA:BB:CC:DD:EE:FF

    # just look: scan and print what is advertising the OTA service
    python tools/cli/ota.py --scan

    # open Firmware Upgrade; USB and BLE wait together
    python tools/cli/ota.py build/magie.bin --transport usb --port COM12
"""
import argparse
import asyncio
import os
import sys
import json
from pathlib import Path

DEFAULT_CHUNK = 480

# 保留配对回归使用的 patch 点，依赖仅在实际选择 BLE 时加载。
def BleakClient(*args, **kwargs):
    from bleak import BleakClient as client
    return client(*args, **kwargs)

async def pair_for_transfer(*args, **kwargs):
    from ble_ota_proto import pair_for_transfer as pair
    return await pair(*args, **kwargs)

async def transfer(*args, **kwargs):
    from ble_ota_proto import transfer as send
    return await send(*args, **kwargs)


async def push(path: str, address: str | None, chunk_size: int, *, pair: bool = False):
    from ble_ota_proto import CTRL_UUID, TARGET_APP, AckWaiter, fit_chunk, resolve_address
    with open(path, "rb") as f:
        image = f.read()
    total = len(image)
    print(f"镜像 {path}: {total} 字节 ({total / 1024 / 1024:.2f} MB)")

    address = await resolve_address(address)
    if pair:
        await pair_for_transfer(address)
    waiter = AckWaiter()

    async with BleakClient(address) as client:
        chunk_size = await fit_chunk(client, chunk_size)
        print(f"已连接，MTU = {client.mtu_size}")
        await client.start_notify(CTRL_UUID, waiter.handle)

        # FINISH 那一步设备才校验镜像头和签名，然后切启动分区 —— 那是「刷成没刷成」
        # 的判据，前面传完只说明字节到了 flash。所以提示打在 transfer 之前。
        print("传完后设备会校验签名，稍等 ...")
        ok, err, received = await transfer(client, waiter, image, chunk_size,
                                          target=TARGET_APP)
        if not ok:
            # ESP-IDF 6.1 的 esp_ota_ops.h。
            hint = {
                0x1502: "\n  ESP_ERR_OTA_SELECT_INFO_INVALID：OTA 启动选择信息无效。",
                0x1503: (
                    "\n  ESP_ERR_OTA_VALIDATE_FAILED：检查镜像是否完整，"
                    "并确认使用设备当前固件所信任的密钥签名。请发送签名后的 magie.bin。"
                ),
            }.get(err, "")
            sys.exit(f"设备拒绝了镜像: err=0x{err:04x} (已收 {received} 字节){hint}")

        print(f"镜像已通过校验，{received} 字节，启动分区已切换。")
        print("新接收页会显示「重启(5s)」并自动重启，也可点击立即重启。")
        print("若设备运行的是旧版接收页，请手动重启以启用新固件。")

        await client.stop_notify(CTRL_UUID)


async def main_async(args):
    if args.transport == 'wifi':
        from getpass import getpass
        from ota_wifi import push_wifi, usb_offer
        if bool(args.port) == bool(args.host) or args.scan or args.info or args.address or args.pair:
            raise ValueError('Wi-Fi 固件升级需要 --port，已有独立 USB 凭据时可用 --host')
        if not args.image or Path(args.image).suffix.lower() != '.bin':
            raise ValueError('需要签名固件 .bin')
        image = Path(args.image).read_bytes()
        if args.port:
            host, key = await asyncio.to_thread(usb_offer, args.port)
        else:
            host, key = args.host, bytes.fromhex(getpass('请输入 USB 返回的十六进制密钥：'))
        print(f'向 {host} 发送签名固件')
        received = await asyncio.to_thread(push_wifi, host, image, key,
            lambda n, total: print(f'\r已发送 {n}/{total} 字节 ({100*n//total}%)', end='', flush=True))
        print(f'\n设备已确认签名校验通过，{received} 字节，启动分区已切换。')
        return
    from ota_transport import resolve_transport
    args.transport,args.port=await asyncio.to_thread(resolve_transport,args.transport,args.port,args.address,scan=args.scan)
    if args.transport == 'usb':
        from ota_transport import USBTransport, usb_ports, transfer_image
        if args.pair or args.address:
            raise ValueError('--pair/--address 仅用于 BLE')
        if args.scan:
            for port in usb_ports(): print(port)
            return
        if not getattr(args, 'info', False) and (not args.image or not os.path.isfile(args.image) or not args.image.lower().endswith('.bin')):
            raise ValueError('需要存在的签名固件 .bin')
        connection = USBTransport(args.port)
        try:
            if getattr(args, 'info', False):
                print(json.dumps(await asyncio.to_thread(connection.device_info), ensure_ascii=False));return
            with open(args.image, 'rb') as f: image = f.read()
            received = await asyncio.to_thread(transfer_image, connection.request, image,
                lambda count, total: print(f'\r已传 {count}/{total} 字节 ({100 * count // total}%)', end='', flush=True))
            print(f'\n镜像已通过设备校验，{received} 字节，启动分区已切换。')
        finally: connection.close()
        return
    if getattr(args, 'info', False):
        from ble_ota_proto import resolve_address
        sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'tinyrt-sdk'/'protocol'))
        import client as protocol
        address=await resolve_address(args.address)
        if args.pair: await pair_for_transfer(address)
        async with BleakClient(address) as device:
            link=protocol.Link(device)
            await link.start()
            print(json.dumps(await protocol.device_info(link),ensure_ascii=False))
        return
    if args.scan:
        from ble_ota_proto import scan
        found = await scan()
        if not found:
            print("没有设备在广播 OTA service。")
            return
        for device, adv in found:
            rssi = adv.rssi if adv.rssi is not None else "?"
            print(f"{device.address}  {device.name}  RSSI {rssi}")
        return

    if not args.image:
        sys.exit("要传的镜像路径没给。用 --scan 只扫描。")
    if not os.path.isfile(args.image):
        sys.exit(f"文件不存在: {args.image}")
    await push(args.image, args.address, args.chunk, pair=args.pair)


def main():
    if hasattr(sys.stdout, 'reconfigure'): sys.stdout.reconfigure(encoding='utf-8')
    if hasattr(sys.stderr, 'reconfigure'): sys.stderr.reconfigure(encoding='utf-8')
    parser = argparse.ArgumentParser(
        description="通过 BLE / USB / Wi-Fi 给 Magie 推送签名固件",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__.split("Usage:")[1] if "Usage:" in __doc__ else None)
    parser.add_argument("image", nargs="?",
                        help="签名后的镜像，通常是 build/magie.bin")
    parser.add_argument("--address",
                        help="设备 BLE 地址，多块板子在场时用")
    parser.add_argument("--pair", action="store_true",
                        help="首次连接先输入设备六位验证码配对；已配对电脑可省略")
    parser.add_argument("--chunk", type=int, default=DEFAULT_CHUNK,
                        help=f"每个 write command 多少字节（默认 {DEFAULT_CHUNK}，"
                             f"会按 MTU 收紧）。丢包严重时减小它")
    parser.add_argument("--scan", action="store_true",
                        help="只扫描并列出设备，不传输")
    parser.add_argument('--transport', choices=('auto', 'ble', 'usb', 'wifi'), default='auto',
                        help='默认 auto：识别 USB 设备，否则使用 BLE')
    parser.add_argument('--port', help='USB 串口；默认枚举 VID303A/PID1001')
    parser.add_argument('--host', help='已获取 USB 凭据的设备 IPv4 地址')
    parser.add_argument('--info', action='store_true', help='查询设备各模块版本，不升级')
    args = parser.parse_args()

    try:
        asyncio.run(main_async(args))
    except (ImportError, OSError, RuntimeError, ValueError) as exc:
        print(f'升级失败: {exc}', file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        # 直接退出即可：连接一断，设备端的 GAP disconnect 回调会 xfer_abort()，
        # 半个镜像不会被启用。
        print("\n已中断。设备会自己作废这次传输。")
        sys.exit(130)


if __name__ == "__main__":
    main()
