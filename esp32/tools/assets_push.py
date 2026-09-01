#!/usr/bin/env python3
"""Push one asset (wallpaper or animation) to the storage partition over BLE.

This is the test harness for what a phone will eventually do: the device only
ever receives an already-encoded EEGF bank, because encoding a 466^2 frame needs
PIL-class tooling and the badge has none. Producing the bank is a separate step
on purpose -- see bank_from_file.py -- and that split mirrors the product: phone
encodes, device stores.

The channel is the same one firmware uses. There is no second BLE module: START
carries a target byte (1 = asset) and components/ble_ota hands the bytes to a
different sink. Chunking, CRC32, retransmission and progress are therefore
inherited unchanged; see ble_ota_proto.py.

On the wire this sends a 64-byte envelope ahead of the bank, because START has
nowhere to put a name or a kind. The envelope's layout must match the EENV block
in components/svc/svc_assets.c byte for byte.

Requires the `bleak` package. On this machine that is C:/Python314/python.exe --
the Espressif venv has PIL and esptool but no bleak, so encoding and pushing are
necessarily two commands run by two interpreters.

Usage:
    # 1. encode on the PC (Espressif python -- it has PIL)
    python tools/bank_from_file.py assets/demopic1.png build/one.bank

    # 2. push it (Python314 -- it has bleak). Device must sit on the OTA page.
    python tools/assets_push.py build/one.bank --name sunset --kind image

    # what is already on the device, and how much room is left: read the boot
    # log -- asset_store prints the slot table at startup.

Security note: assets are NOT signed. Firmware is (secure boot rejects an
unsigned image at FINISH), but a signature only means something for bytes that
execute, and the device cannot validate a bank it does not decode. On an
unpaired channel that means anyone in radio range can replace a wallpaper. The
blast radius is bounded to the storage partition -- a malformed bank makes
gif_bank_open() draw a placeholder, not a brick.
"""
import argparse
import asyncio
import os
import struct
import sys

from bleak import BleakClient

from ble_ota_proto import (CTRL_UUID, DEFAULT_CHUNK, TARGET_ASSET, AckWaiter,
                           fit_chunk, resolve_address, scan, transfer)

# --- 必须与 components/svc/svc_assets.c 的 EENV 块逐字节一致 ---
#
#   offset  0   magic   u32 = "EENV"
#           4   kind    u8    1 = 静态图, 2 = 动画
#           5   pad     u8[3]
#           8   name    char[48]  UTF-8，补零
#          56   pad     u8[8]
#
# 固定 64 字节而不是紧凑排布：后面 bank 的起点因此仍落在 64 的倍数上，和
# asset_store 里 bank 之间的对齐粒度一致。
ENVELOPE_MAGIC = b"EENV"
ENVELOPE_SIZE = 64
ENV_OFF_KIND = 4
ENV_OFF_NAME = 8

# asset_kind_t，见 components/asset_store/include/asset_store.h
KIND_IMAGE = 1
KIND_ANIM = 2

KINDS = {"image": KIND_IMAGE, "anim": KIND_ANIM}

# asset_store.h：slot 里的 name 是 char[48]，末字节留给结尾的 NUL。
NAME_LEN = 48

# EEGF bank 的 magic。传之前查一下，纯粹是为了把「传错了文件」挡在 70 秒传输
# 之前 —— 设备那边不校验 bank 内容（理由见 svc_assets.h），所以传一个 PNG 上去
# 会成功落盘，然后在播放页画一个占位图，而失败原因离现场很远。
BANK_MAGIC = b"EEGF"


def build_envelope(kind: int, name: str) -> bytes:
    env = bytearray(ENVELOPE_SIZE)
    env[0:4] = ENVELOPE_MAGIC
    env[ENV_OFF_KIND] = kind
    nb = name.encode("utf-8")[:NAME_LEN - 1]
    env[ENV_OFF_NAME:ENV_OFF_NAME + len(nb)] = nb
    return bytes(env)


async def push(path: str, name: str, kind: int, address: str | None,
               chunk_size: int):
    with open(path, "rb") as f:
        bank = f.read()

    if bank[:4] != BANK_MAGIC:
        sys.exit(f"{path} 不是 EEGF bank（开头是 {bank[:4]!r}，应该是 "
                 f"{BANK_MAGIC!r}）。\n"
                 f"  先编码：python tools/bank_from_file.py <图片或GIF> {path}")

    payload = build_envelope(kind, name) + bank
    kind_name = "静态图" if kind == KIND_IMAGE else "动画"
    print(f"素材 {path}: bank {len(bank)} 字节 "
          f"({len(bank) / 1024:.1f} KiB)，{kind_name}，名字 '{name}'")
    print(f"  连信封共 {len(payload)} 字节")

    address = await resolve_address(address)
    waiter = AckWaiter()

    async with BleakClient(address) as client:
        print(f"已连接，MTU = {client.mtu_size}")
        chunk_size = fit_chunk(client, chunk_size)
        await client.start_notify(CTRL_UUID, waiter.handle)

        ok, err, received = await transfer(client, waiter, payload, chunk_size,
                                          target=TARGET_ASSET)
        if not ok:
            sys.exit(f"设备拒绝了素材: err=0x{err:04x} "
                     f"(已收 {received} 字节){finish_hint(err)}")

        print(f"已提交，{received} 字节。设备上的素材目录已更新，不用重启。")
        print("  首页左右滑动能看到新壁纸（或在 GIF 页看到新动画）。")

        await client.stop_notify(CTRL_UUID)


def finish_hint(err: int) -> str:
    """把 svc_assets / asset_store 能返回的几个码翻成人话。

    只覆盖真会从这条路上回来的：START 的容量检查（NO_MEM / NOT_FINISHED）、
    信封校验（INVALID_ARG）、FINISH 的状态检查（INVALID_STATE）。别的码不猜。
    """
    hints = {
        0x0101: "ESP_ERR_NO_MEM —— storage 分区放不下了。用 svc_assets_erase_all() "
                "清空，或传小一点的素材",
        0x0102: "ESP_ERR_INVALID_ARG —— 信封没通过校验（magic 或 kind 不对）。"
                "本脚本的 EENV 常量和 svc_assets.c 对不上了？",
        0x0103: "ESP_ERR_INVALID_STATE —— 设备侧状态不对，多半是信封没收满就 FINISH 了",
        0x0104: "ESP_ERR_INVALID_SIZE —— 声明长度和实际写入不符",
        0x0105: "ESP_ERR_NOT_FOUND —— 设备上找不到 storage 分区",
        0x010c: "ESP_ERR_NOT_FINISHED —— slot 表满了（16 个上限），空间可能还富裕。"
                "这是格式限制，见 components/asset_store/README.md",
    }
    hint = hints.get(err)
    return f"\n  提示: {hint}" if hint else ""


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

    if not args.bank:
        sys.exit("要传的 bank 路径没给。用 --scan 只扫描。")
    if not os.path.isfile(args.bank):
        sys.exit(f"文件不存在: {args.bank}")

    # 名字默认取文件名，和 pack_assets.py 的规则一致。
    name = args.name or os.path.splitext(os.path.basename(args.bank))[0]
    await push(args.bank, name, KINDS[args.kind], args.address, args.chunk)


def main():
    parser = argparse.ArgumentParser(
        description="通过 BLE 给 EEBadge 推送一个素材 bank",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__.split("Usage:")[1] if "Usage:" in __doc__ else None)
    parser.add_argument("bank", nargs="?",
                        help="EEGF bank，由 tools/bank_from_file.py 产生")
    parser.add_argument("--name",
                        help=f"素材名，最多 {NAME_LEN - 1} 字节 UTF-8"
                             f"（默认取文件名）")
    parser.add_argument("--kind", choices=tuple(KINDS), default="image",
                        help="image = 静态壁纸，anim = 动画（默认 image）")
    parser.add_argument("--address",
                        help="设备 BLE 地址，多块板子在场时用")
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
        # 它转成 sink 的 abort，而目录表根本还没提交 —— flash 上只留下一段
        # 没人引用的字节，下次传输会覆盖。
        print("\n已中断。设备会自己作废这次传输，旧素材不受影响。")
        sys.exit(130)


if __name__ == "__main__":
    main()
