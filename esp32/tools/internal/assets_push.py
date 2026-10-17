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
    python tools/cli/assets.py encode assets/demopic1.png build/pic1.bank

    # 2. push it (Python314 -- it has bleak). Device must sit on the OTA page.
    python tools/cli/assets.py push build/pic1.bank --name sunset --kind image

    # wipe first, then send a whole set in one connection. The directory only
    # ever appends, so re-sending a name yields a second slot with that name --
    # --erase is how you actually replace a set.
    python tools/cli/assets.py push --erase \
        build/pic1.bank:demopic1 build/pic2.bank:demopic2 \
        build/anim.bank:anim:anim

    # erase and send nothing (back to the factory-empty state)
    python tools/cli/assets.py push --erase

    # what is already on the device, and how much room is left: read the boot
    # log -- asset_store prints the slot table at startup.

Security note: assets are NOT signed. Firmware is (secure boot rejects an
unsigned image at FINISH). Current firmware requires an authenticated OS bond
for both firmware and asset writes. Add --pair once while the badge's upgrade
page is open, and enter its six-digit code. Existing application-install bonds
are shared; no further pairing is needed for that computer.
"""
import argparse
import asyncio
import os
import struct
import sys

from bleak import BleakClient

from ble_ota_proto import (CTRL_UUID, DEFAULT_CHUNK, TARGET_ASSET, AckWaiter,
                           erase, fit_chunk, pair_for_transfer, resolve_address, scan, transfer)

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


def parse_spec(spec: str, default_kind: str) -> tuple[str, str, int]:
    """`路径[:名字[:kind]]` -> (路径, 名字, kind 数值)。

    Windows 路径里有盘符冒号（C:\\...），所以从右边切且限制次数 —— 从左边切会把
    盘符当成名字。
    """
    parts = spec.rsplit(":", 2)
    # 盘符：'C' 后面跟的那一段是路径的一部分，不是名字。
    if len(parts) > 1 and len(parts[-2]) == 1 and parts[-2].isalpha():
        parts = [spec]
    path = parts[0]
    name = parts[1] if len(parts) > 1 and parts[1] else \
        os.path.splitext(os.path.basename(path))[0]
    kind_name = parts[2] if len(parts) > 2 and parts[2] else default_kind
    if kind_name not in KINDS:
        sys.exit(f"'{spec}' 里的 kind '{kind_name}' 无效，只能是 "
                 f"{'/'.join(KINDS)}")
    return path, name, KINDS[kind_name]


def load_bank(path: str) -> bytes:
    with open(path, "rb") as f:
        bank = f.read()
    if bank[:4] != BANK_MAGIC:
        sys.exit(f"{path} 不是 EEGF bank（开头是 {bank[:4]!r}，应该是 "
                 f"{BANK_MAGIC!r}）。\n"
                 f"  先编码：python tools/cli/assets.py encode <图片或GIF> {path}")
    return bank


async def push(specs: list[str], default_kind: str, address: str | None,
               chunk_size: int, do_erase: bool, *, pair: bool = False, transport="ble", port=None):
    """一次连接里做完：可选的清空，然后按顺序推每个 bank。

    合成一次连接不只是图快 —— 「先清空再传一批」本来就是一个操作。分成几次连接的话，
    中间断掉会留下一台既没有旧素材也没有新素材的设备，而那个状态是脚本造成的，不是
    用户要的。
    """
    # 全部先读完再连：一个文件路径打错，应该在连接之前就报出来。
    items = []
    for spec in specs:
        path, name, kind = parse_spec(spec, default_kind)
        if not os.path.isfile(path):
            sys.exit(f"文件不存在: {path}")
        bank = load_bank(path)
        items.append((path, name, kind, bank))

    if do_erase:
        print("将先清空设备上的全部素材，然后传入下面这些：")
    for path, name, kind, bank in items:
        kind_name = "静态图" if kind == KIND_IMAGE else "动画"
        print(f"  {name:<12} {kind_name}  {len(bank) / 1024:7.1f} KiB  {path}")

    if transport == 'usb':
        from ota_transport import USBTransport, ERASE, transfer_image
        connection=USBTransport(port)
        try:
            if do_erase:
                error, *_ = await asyncio.to_thread(connection.request,ERASE,bytes([TARGET_ASSET]))
                if error: raise RuntimeError(f'清空失败: err=0x{error:04x}')
            for path,name,kind,bank in items:
                payload=build_envelope(kind,name)+bank
                await asyncio.to_thread(transfer_image,connection.request,payload,target=TARGET_ASSET)
                print(f'{name}: 已提交 {len(payload)} 字节')
        finally: connection.close()
        return
    address = await resolve_address(address)
    if pair:
        await pair_for_transfer(address)
    waiter = AckWaiter()

    async with BleakClient(address) as client:
        chunk_size = await fit_chunk(client, chunk_size)
        print(f"已连接，MTU = {client.mtu_size}")
        await client.start_notify(CTRL_UUID, waiter.handle)

        if do_erase:
            ok, err, _ = await erase(client, waiter, TARGET_ASSET)
            if not ok:
                sys.exit(f"清空失败: err=0x{err:04x}{finish_hint(err)}")
            print("已清空，目录归零")

        for idx, (path, name, kind, bank) in enumerate(items, 1):
            payload = build_envelope(kind, name) + bank
            print(f"\n[{idx}/{len(items)}] {name}  "
                  f"连信封 {len(payload)} 字节")
            ok, err, received = await transfer(client, waiter, payload,
                                               chunk_size,
                                               target=TARGET_ASSET)
            if not ok:
                sys.exit(f"设备拒绝了 {name}: err=0x{err:04x} "
                         f"(已收 {received} 字节){finish_hint(err)}")
            print(f"  已提交 {received} 字节")

        print(f"\n{len(items)} 个素材全部提交，目录已更新，不用重启。")
        print("  首页左右滑动能看到新壁纸（或在 GIF 页看到新动画）。")

        await client.stop_notify(CTRL_UUID)


def finish_hint(err: int) -> str:
    """把 svc_assets / asset_store 能返回的几个码翻成人话。

    只覆盖真会从这条路上回来的：START 的容量检查（NO_MEM / NOT_FINISHED）、
    信封校验（INVALID_ARG）、FINISH 的状态检查（INVALID_STATE）。别的码不猜。
    """
    hints = {
        0x0101: "ESP_ERR_NO_MEM —— storage 分区放不下了。用 --erase 清空，"
                "或传小一点的素材",
        0x0102: "ESP_ERR_INVALID_ARG —— 信封没通过校验（magic 或 kind 不对）。"
                "本脚本的 EENV 常量和 svc_assets.c 对不上了？",
        0x0103: "ESP_ERR_INVALID_STATE —— 设备侧状态不对：信封没收满就 FINISH，"
                "或者 ERASE 撞上了一次没收完的传输（先 ABORT 或重连）",
        0x0104: "ESP_ERR_INVALID_SIZE —— 声明长度和实际写入不符",
        0x0105: "ESP_ERR_NOT_FOUND —— 设备上找不到 storage 分区",
        0x0106: "ESP_ERR_NOT_SUPPORTED —— 设备固件比脚本旧（没有 ERASE 命令，"
                "或没有素材 sink）",
        0x010c: "ESP_ERR_NOT_FINISHED —— slot 表满了（16 个上限），空间可能还富裕。"
                "这是格式限制，见 components/asset_store/README.md",
    }
    hint = hints.get(err)
    return f"\n  提示: {hint}" if hint else ""


async def main_async(args):
    from ota_transport import resolve_transport
    args.transport,args.port=await asyncio.to_thread(resolve_transport,args.transport,args.port,args.address,scan=args.scan)
    if args.scan:
        found = await scan()
        if not found:
            print("没有设备在广播 OTA service。")
            return
        for device, adv in found:
            rssi = adv.rssi if adv.rssi is not None else "?"
            print(f"{device.address}  {device.name}  RSSI {rssi}")
        return

    if not args.bank and not args.erase:
        sys.exit("要传的 bank 路径没给。用 --erase 只清空，--scan 只扫描。")

    await push(args.bank, args.kind, args.address, args.chunk, args.erase, pair=args.pair, transport=args.transport, port=args.port)


def main():
    parser = argparse.ArgumentParser(
        description="通过 BLE 给 EEBadge 推送素材 bank（可先清空）",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__.split("Usage:")[1] if "Usage:" in __doc__ else None)
    parser.add_argument("bank", nargs="*",
                        help="EEGF bank，由 tools/internal/bank_from_file.py 产生。"
                             "可以给多个，也可以写 路径:名字:kind 覆盖单个的属性")
    parser.add_argument("--name",
                        help=f"素材名，最多 {NAME_LEN - 1} 字节 UTF-8"
                             f"（只对单个 bank 有效，多个时用 路径:名字 语法）")
    parser.add_argument("--kind", choices=tuple(KINDS), default="image",
                        help="默认 kind：image = 静态壁纸，anim = 动画。"
                             "单个 bank 可用 路径::anim 覆盖")
    parser.add_argument("--erase", action="store_true",
                        help="传之前先清空设备上的全部素材（同一次连接里做完）")
    parser.add_argument("--address",
                        help="设备 BLE 地址，多块板子在场时用")
    parser.add_argument("--pair", action="store_true",
                        help="首次连接先输入设备六位验证码配对；已配对电脑可省略")
    parser.add_argument("--chunk", type=int, default=DEFAULT_CHUNK,
                        help=f"每个 write command 多少字节（默认 {DEFAULT_CHUNK}，"
                             f"会按 MTU 收紧）。丢包严重时减小它")
    parser.add_argument("--scan", action="store_true",
                        help="只扫描并列出设备，不传输")
    parser.add_argument('--transport',choices=('auto','ble','usb'),default='auto')
    parser.add_argument('--port',help='USB 串口')
    args = parser.parse_args()

    # --name 只在单个 bank 时说得通：多个 bank 共用一个名字会得到几个同名 slot，
    # 而目录不去重（只追加），结果是列表里几行一样的东西。
    if args.name:
        if len(args.bank) != 1:
            sys.exit("--name 只能配一个 bank 用。多个的话写成 路径:名字")
        args.bank = [f"{args.bank[0]}:{args.name}"]

    try:
        asyncio.run(main_async(args))
    except KeyboardInterrupt:
        # 直接退出即可：连接一断，设备端的 GAP disconnect 回调会 xfer_abort()，
        # 它转成 sink 的 abort，而目录表根本还没提交 —— flash 上只留下一段
        # 没人引用的字节，下次传输会覆盖。
        # 注意：如果 --erase 已经执行过，清空是已经落地的，不会因为中断而回滚。
        print("\n已中断。设备会自己作废这次传输，已提交的素材不受影响。")
        sys.exit(130)


if __name__ == "__main__":
    main()
