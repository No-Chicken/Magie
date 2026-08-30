#!/usr/bin/env python3
"""Push a signed firmware image to EEBadge over BLE.

The device side is components/ble_ota (GATT server) plus components/svc/svc_ota.c
(flash writer). This script is the other half of that protocol -- the constants
below must match components/ble_ota/include/ble_ota.h byte for byte, or the
symptom is "connects fine, but START fails".

Transfer model: firmware goes out as 32 KB blocks. Within a block the packets
are write commands (no response) sent back to back; at the end of each block a
VERIFY on the control characteristic carries the block's length and CRC32, and
the device only commits the block to flash once both match. A mismatch means a
packet was dropped -- the device keeps its state untouched and the block is
simply sent again. See the "流控" section of ble_ota.h for why it is built this
way rather than acknowledging every packet.

Requires the `bleak` package (pip install bleak) and a BLE adapter on the PC.
Windows 10+ / Linux (BlueZ) / macOS all work; on Windows the adapter must be
paired-capable but this protocol does NOT pair -- see the security note below.

Usage:
    # the device must be sitting on the OTA page (Settings -> Firmware Update),
    # which is what opens the BLE channel
    python tools/ota_push.py build/eebadge.bin

    # a specific device, when more than one badge is in range
    python tools/ota_push.py build/eebadge.bin --address AA:BB:CC:DD:EE:FF

    # just look: scan and print what is advertising the OTA service
    python tools/ota_push.py --scan

Security note: there is no pairing and no link encryption, so anyone in radio
range can connect and write to these characteristics. That is deliberate --
the boundary is CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT on the device, which
rejects any image not signed with secure_boot_signing_key.pem. Pushing an
unsigned build therefore fails at FINISH (esp_ota_end), not silently.
"""
import argparse
import asyncio
import os
import struct
import sys
import time
import zlib

try:
    from bleak import BleakClient, BleakScanner
except ImportError:
    sys.exit("bleak not installed. Run: pip install bleak")

# --- 必须与 components/ble_ota/include/ble_ota.h 逐字节一致 ---
#
# 头文件里是 C 的字节数组字面量（小端在空口上的排列），这里是标准的 UUID 字符串
# 形式。两者的字节顺序是反的：BLE_OTA_SVC_UUID128 的第一个字节 0x6f 是这个字符串
# 的最后两位。改头文件里的 UUID 一定要同步改这里。
SVC_UUID  = "5377e411-0c9d-42a7-194b-5e8c71d23a6f"
CTRL_UUID = "5377e412-0c9d-42a7-194b-5e8c71d23a6f"
DATA_UUID = "5377e413-0c9d-42a7-194b-5e8c71d23a6f"

OP_START  = 0x01
OP_FINISH = 0x02
OP_ABORT  = 0x03
OP_VERIFY = 0x04

OP_NAMES = {OP_START: "START", OP_FINISH: "FINISH", OP_ABORT: "ABORT",
            OP_VERIFY: "VERIFY"}

# ble_ota_ack_t：<opcode:u8, ok:u8, err:u16, received:u32>，packed 小端 8 字节。
# received 是「已校验并落 flash 的字节数」，也就是重传时该回退到的位置。
ACK_FORMAT = "<BBHI"
ACK_SIZE = struct.calcsize(ACK_FORMAT)

# 必须和 ble_ota.h 的 BLE_OTA_CHUNK_SIZE 一致 —— 设备的块缓冲就这么大，灌超了它会
# 在 VERIFY 时回 ESP_ERR_INVALID_SIZE，表现是「每块都失败」。
CHUNK_SIZE = 32 * 1024

# 一块最多重传几次。连着这么多次都对不上就不是偶发丢包了（多半是 MTU/分片大小
# 有问题，或者环境干扰太强），继续重试只是白费时间。
MAX_CHUNK_RETRIES = 5

# 一个分片写多少字节。
#
# 上限是协商到的 MTU 减 3（ATT 的 opcode + handle 开销）。给 480 这个默认值而不是
# 514（MTU 517 的理论上限）：Windows 的 WinRT 后端在有些适配器上会把 MTU 报得比
# 实际能发的大，超出时 write_gatt_char 直接抛异常。480 有余量而吞吐几乎不变。
#
# 这个值现在只影响「一块要拆成几次 write command」，不再影响流控 —— 流控的单位是
# 块（CHUNK_SIZE），见 ble_ota.h「流控」一节。
DEFAULT_CHUNK = 480

# 等一条 ACK 的超时。FINISH 那条要等 esp_ota_end() 验完签名，RSA-3072 在 240 MHz
# 上大约几百毫秒，加上镜像摘要的时间；30 s 是给足余量，不是预期耗时。
ACK_TIMEOUT_S = 30.0

# 扫描时长。5 s 足够：设备在 OTA 页上是持续广播的，不是省电的间歇广播。
SCAN_TIMEOUT_S = 5.0


class AckWaiter:
    """收集 control 上的 notify，让发送方能按 opcode 等对应的那一条。

    不能简单地「发完就读下一条 notify」：设备在传输失败时会主动推一条
    ABORT 的 ACK，它可能在我们等 VERIFY 或 FINISH 的 ACK 时先到。按 opcode 匹配
    才不会把这两者搞混。
    """

    def __init__(self):
        self._queue = asyncio.Queue()

    def handle(self, _sender, data: bytearray):
        if len(data) != ACK_SIZE:
            print(f"  ! ACK 长度异常 ({len(data)} != {ACK_SIZE})，忽略")
            return
        opcode, ok, err, received = struct.unpack(ACK_FORMAT, bytes(data))
        self._queue.put_nowait((opcode, bool(ok), err, received))

    async def wait_for(self, opcode: int, timeout: float = ACK_TIMEOUT_S):
        """等 `opcode` 的 ACK。中途收到的别的 ACK 打印出来但不返回。"""
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"等 {OP_NAMES.get(opcode, opcode)} 的 ACK 超时")
            ack_op, ok, err, received = await asyncio.wait_for(
                self._queue.get(), timeout=remaining)
            if ack_op == opcode:
                return ok, err, received
            # 不是在等的那条。设备主动 ABORT 时会走到这里，那是致命的，得说出来。
            name = OP_NAMES.get(ack_op, f"0x{ack_op:02x}")
            print(f"  ! 收到意外的 {name} ACK: ok={ok} err=0x{err:04x} "
                  f"received={received}")
            if ack_op == OP_ABORT:
                raise RuntimeError(
                    f"设备作废了这次传输 (err=0x{err:04x}，已收 {received} 字节)")


async def scan(timeout: float = SCAN_TIMEOUT_S):
    """返回所有在广播 OTA service 的设备。

    按 service UUID 过滤而不是按名字：名字会重（"EEBadge" 谁都能广播），
    UUID 是这个协议自己的。
    """
    print(f"扫描 {timeout:.0f}s ...")
    devices = await BleakScanner.discover(timeout=timeout, return_adv=True)
    found = []
    for device, adv in devices.values():
        uuids = [u.lower() for u in (adv.service_uuids or [])]
        if SVC_UUID.lower() in uuids:
            found.append((device, adv))
    return found


async def push(path: str, address: str | None, chunk_size: int):
    with open(path, "rb") as f:
        image = f.read()
    total = len(image)
    print(f"镜像 {path}: {total} 字节 ({total / 1024 / 1024:.2f} MB)")

    if address is None:
        found = await scan()
        if not found:
            sys.exit("没找到设备。确认板子停在 OTA 页（设置 -> 固件升级）上。")
        if len(found) > 1:
            print("找到多个，用 --address 指定一个：")
            for device, _ in found:
                print(f"  {device.address}  {device.name}")
            sys.exit(1)
        device, _ = found[0]
        address = device.address
        print(f"找到 {device.name} @ {address}")

    waiter = AckWaiter()

    async with BleakClient(address) as client:
        print(f"已连接，MTU = {client.mtu_size}")

        # 按协商到的 MTU 收紧分片：MTU 退回到 23（默认最小值）时还按 480 发会
        # 直接失败。这也是传得慢时第一个要看的地方 —— 设备端 BLE_GAP_EVENT_MTU
        # 的日志和这里应该对得上。
        usable = max(client.mtu_size - 3, 20)
        if chunk_size > usable:
            print(f"  分片按 MTU 收到 {usable} 字节（原 {chunk_size}）")
            chunk_size = usable

        await client.start_notify(CTRL_UUID, waiter.handle)

        # START + u32 小端总长度。声明长度让设备能算百分比，也让它按实际大小
        # 擦 flash 而不是走 OTA_WITH_SEQUENTIAL_WRITES。
        await client.write_gatt_char(
            CTRL_UUID, struct.pack("<BI", OP_START, total), response=True)
        ok, err, _ = await waiter.wait_for(OP_START)
        if not ok:
            sys.exit(f"START 被拒: err=0x{err:04x}")
        print("START 已确认，开始传输")

        sent = 0
        started = time.monotonic()
        total_retries = 0
        while sent < total:
            block = image[sent:sent + CHUNK_SIZE]
            # 设备用 esp_rom_crc32_le(0, ...)，那是标准的 CRC-32/ISO-HDLC，和
            # zlib.crc32 同一个多项式和同一个初值处理，所以两边直接可比。
            want_crc = zlib.crc32(block) & 0xFFFFFFFF

            for attempt in range(MAX_CHUNK_RETRIES + 1):
                # 连续灌，不等任何响应。这是提速的全部来源：每个包省掉一次
                # 76 ms 的往返（那 74 ms 是 PC 端 BLE 栈的固有延迟，见 ble_ota.h）。
                for off in range(0, len(block), chunk_size):
                    await client.write_gatt_char(
                        DATA_UUID, block[off:off + chunk_size], response=False)

                # 对账。设备只有在长度和 CRC 都对上之后才把这块落 flash，失败时它
                # 不动任何状态 —— 所以重传就是原样再灌一遍，不需要额外的复位命令。
                await client.write_gatt_char(
                    CTRL_UUID,
                    struct.pack("<BII", OP_VERIFY, len(block), want_crc),
                    response=True)
                ok, err, received = await waiter.wait_for(OP_VERIFY)
                if ok:
                    break

                total_retries += 1
                # 0x0104 = ESP_ERR_INVALID_SIZE（丢包，长度不符）
                # 0x010c = ESP_ERR_INVALID_CRC（内容/顺序不符，罕见）
                if attempt == MAX_CHUNK_RETRIES:
                    sys.exit(f"\n第 {sent // CHUNK_SIZE} 块重传 {MAX_CHUNK_RETRIES}"
                             f" 次仍失败 (err=0x{err:04x})。"
                             f"\n  试试 --chunk 244 减小分片，或缩短设备距离。")
                print(f"\n  第 {sent // CHUNK_SIZE} 块校验失败 "
                      f"(err=0x{err:04x}，设备已收 {received})，重传 "
                      f"{attempt + 1}/{MAX_CHUNK_RETRIES}")

            sent += len(block)

            elapsed = time.monotonic() - started
            rate = sent / elapsed / 1024 if elapsed > 0 else 0
            pct = sent * 100 / total
            eta = (total - sent) / (sent / elapsed) if sent and elapsed else 0
            print(f"\r  {pct:5.1f}%  {sent}/{total}  "
                  f"{rate:.1f} KB/s  剩余 {eta:.0f}s  重传 {total_retries}   ",
                  end="", flush=True)
        print()

        elapsed = time.monotonic() - started
        print(f"传输完成，用时 {elapsed:.1f}s "
              f"（平均 {total / elapsed / 1024:.1f} KB/s，重传 {total_retries} 块）")

        # FINISH：设备在这里校验镜像头和签名，然后切启动分区。这一步才是「刷成没刷成」
        # 的判据 —— 前面传完只说明字节到了 flash。
        print("等设备校验签名 ...")
        await client.write_gatt_char(
            CTRL_UUID, struct.pack("<B", OP_FINISH), response=True)
        ok, err, received = await waiter.wait_for(OP_FINISH)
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
        print("在设备上点「立即重启」，或者直接断电重启。")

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
    await push(args.image, args.address, args.chunk)


def main():
    parser = argparse.ArgumentParser(
        description="通过 BLE 给 EEBadge 推送固件",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__.split("Usage:")[1] if "Usage:" in __doc__ else None)
    parser.add_argument("image", nargs="?",
                        help="签名后的镜像，通常是 build/eebadge.bin")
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
        # 半个镜像不会被启用。
        print("\n已中断。设备会自己作废这次传输。")
        sys.exit(130)


if __name__ == "__main__":
    main()
