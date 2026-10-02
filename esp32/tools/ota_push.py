#!/usr/bin/env python3
"""Push a signed firmware image to EEBadge over BLE.

The device side is components/ble_ota (GATT server) plus components/svc/svc_ota.c
(flash writer). The protocol half of this script lives in ble_ota_proto.py, which
tools/assets_push.py shares -- both push over the same channel and differ only in
the payload and the target byte. Constants live there, once, because they must
match components/ble_ota/include/ble_ota.h byte for byte.

Transfer model: firmware goes out as 32 KB blocks. Within a block the packets
are write commands (no response) sent back to back; at the end of each block a
VERIFY on the control characteristic carries the block's length and CRC32, and
the device only commits the block to flash once both match. A mismatch means a
packet was dropped -- the device keeps its state untouched and the block is
simply sent again. See the "流控" section of ble_ota.h for why it is built this
way rather than acknowledging every packet.

Requires the `bleak` package (pip install bleak) and a BLE adapter on the PC.
Current firmware requires the same authenticated OS bond as application installs.
Add --pair once to enter the badge's six-digit code; later transfers reuse the
bond. See the security note in ble_ota_proto.py.

Usage:
    # the device must be sitting on Menu -> Transfer (or quick-panel Bluetooth),
    # which is what opens the BLE channel
    python tools/ota_push.py build/eebadge.bin

    # first connection on current firmware: pair, then transfer
    python tools/ota_push.py build/eebadge.bin --pair

    # a specific device, when more than one badge is in range
    python tools/ota_push.py build/eebadge.bin --address AA:BB:CC:DD:EE:FF

    # just look: scan and print what is advertising the OTA service
    python tools/ota_push.py --scan
"""
import argparse
import asyncio
import os
import sys

from bleak import BleakClient

from ble_ota_proto import (CTRL_UUID, DEFAULT_CHUNK, TARGET_APP, AckWaiter,
                           fit_chunk, pair_for_transfer, resolve_address, scan, transfer)


async def push(path: str, address: str | None, chunk_size: int, *, pair: bool = False):
    with open(path, "rb") as f:
        image = f.read()
    total = len(image)
    print(f"镜像 {path}: {total} 字节 ({total / 1024 / 1024:.2f} MB)")

    address = await resolve_address(address)
    if pair:
        await pair_for_transfer(address)
    waiter = AckWaiter()

    async with BleakClient(address) as client:
        print(f"已连接，MTU = {client.mtu_size}")
        chunk_size = fit_chunk(client, chunk_size)
        await client.start_notify(CTRL_UUID, waiter.handle)

        # FINISH 那一步设备才校验镜像头和签名，然后切启动分区 —— 那是「刷成没刷成」
        # 的判据，前面传完只说明字节到了 flash。所以提示打在 transfer 之前。
        print("传完后设备会校验签名，稍等 ...")
        ok, err, received = await transfer(client, waiter, image, chunk_size,
                                          target=TARGET_APP)
        if not ok:
            # 0x1500-0x15ff 是 esp_ota 的错误码段（ESP_ERR_OTA_BASE = 0x1500）。
            # 0x1502 = ESP_ERR_OTA_VALIDATE_FAILED，最常见的原因是传了个没签名的
            # 镜像（build/eebadge-unsigned.bin 而不是 build/eebadge.bin）。
            hint = ""
            if err == 0x1502:
                hint = ("\n  提示: ESP_ERR_OTA_VALIDATE_FAILED —— 大概传的是"
                        " eebadge-unsigned.bin，要传签名后的 eebadge.bin")
            sys.exit(f"设备拒绝了镜像: err=0x{err:04x} (已收 {received} 字节){hint}")

        print(f"镜像已通过校验，{received} 字节，启动分区已切换。")
        print("新接收页会显示「重启(5s)」并自动重启，也可点击立即重启。")
        print("若设备运行的是旧版接收页，请手动重启以启用新固件。")

        await client.stop_notify(CTRL_UUID)


async def main_async(args):
    if args.scan:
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
    parser = argparse.ArgumentParser(
        description="通过 BLE 给 EEBadge 推送固件",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__.split("Usage:")[1] if "Usage:" in __doc__ else None)
    parser.add_argument("image", nargs="?",
                        help="签名后的镜像，通常是 build/eebadge.bin")
    parser.add_argument("--address",
                        help="设备 BLE 地址，多块板子在场时用")
    parser.add_argument("--pair", action="store_true",
                        help="首次连接先输入设备六位验证码配对；已配对电脑可省略")
    parser.add_argument("--chunk", type=int, default=DEFAULT_CHUNK,
                        help=f"每个 write command 多少字节（默认 {DEFAULT_CHUNK}，"
                             f"会按 MTU 收紧）。丢包严重时减小它")
    parser.add_argument("--scan", action="store_true",
                        help="只扫描并列出设备，不传输")
    args = parser.parse_args()

    try:
        asyncio.run(main_async(args))
    except KeyboardInterrupt:
        # 直接退出即可：连接一断，设备端的 GAP disconnect 回调会 xfer_abort()，
        # 半个镜像不会被启用。
        print("\n已中断。设备会自己作废这次传输。")
        sys.exit(130)


if __name__ == "__main__":
    main()
